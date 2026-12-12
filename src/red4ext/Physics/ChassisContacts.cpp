#include "Utils/FlightModule.hpp"
#include "RigidBodyStep.hpp"
#include "Flight/Component.hpp"
#include "Flight/DeveloperSettings.hpp"
#include <RED4ext/Scripting/Natives/vehiclePhysicsData.hpp>
#include <RED4ext/Scripting/Natives/vehicleChassisComponent.hpp>
#include <RED4ext/Scripting/Natives/physicsProxyHelper.hpp>
#include <RED4ext/Scripting/Natives/Generated/WorldTransform.hpp>
#include <RED4ext/Scripting/Natives/Generated/Quaternion.hpp>
#include <cmath>
#include <spdlog/spdlog.h>

// Chassis contact handling for flying vehicles.
//
// Vehicles integrate their own rigid body (vehicle::RigidBody) at a fixed 60 Hz: every step
// applies gravity and solves *wheel* contacts only, then integrates the pose. PhysX resolves
// chassis contacts asynchronously and the result only comes back once per frame, in
// PhysXSynchronizer::SyncFromPhysX, as a velocity impulse (PhysX velocity minus the velocity
// that was pushed to it). In flight the wheels do not hold the vehicle up, so a vehicle on its
// body (a landed drone, a car on its roof, skidding along the ground) sank by gravity every
// step, was pushed back out once per frame and jittered; scraping over mesh seams could also
// return a large depenetration impulse that launched it.
//
// Two fixes, both only while flight is active:
// 1. SyncFromPhysX: the correction along its own direction is limited to the approach speed
//    plus a small bounce, so a contact can stop the vehicle but not launch it.
// 2. The correction is also an impulse J applied at the contact point r: J = m * dv and
//    I * dw = r x J, so r (perpendicular to J) = (J x I*dw) / |J|^2. That gives a smoothed
//    support normal and contact offset. Every fixed step (RigidBody::IntegrateMotion, RigidBodyStep.hpp), the
//    velocity into the surface is limited to a small creep, weighted down as the contact
//    moves off the centre of mass (a corner touching down pivots and falls freely). Once
//    PhysX stops reporting the contact (off a ledge) it lapses and the vehicle falls.
//    Applying it as an impulse at r with an angular part rocked the vehicle diagonally:
//    SyncFromPhysX's spin change also contains PushToPhysX's orientation chase, so r is
//    only good enough as a weight.

namespace {
using RED4ext::Vector3;

// velocity change from SyncFromPhysX below this is not treated as a contact
constexpr float kSupportThreshold = 0.03f;
// frames a support normal stays valid without PhysX reporting it again
constexpr uint32_t kSupportFrames = 3;
// m/s and rad/s past which a velocity is a fault, not flight (PushToPhysX)
constexpr float kMaxSpeed = 500.0f;
constexpr float kMaxSpin = 50.0f;
// allowed speed of the contact point into the surface, keeps PhysX reporting the contact
constexpr float kCreepSpeed = 0.05f;
// a correction only counts as support if it points at least this much up: corrections also
// carry friction impulses in arbitrary horizontal directions
constexpr float kMinSupportUp = 0.3f;
// per-frame blend of a new correction into the cached normal and contact offset
constexpr float kNormalBlend = 0.1f;
constexpr float kOffsetBlend = 0.3f;
// contact offsets further than this from the centre of mass are estimation noise
constexpr float kMaxOffset = 3.0f;
// contact offset at which the support has faded out completely (a corner far from the
// centre of mass must be free to pivot and fall)
constexpr float kFullReleaseOffset = 1.5f;
// launch guard: a correction may remove the approach speed (with this much restitution)
// plus kLaunchMargin, nothing more
constexpr float kRestitution = 0.2f;
constexpr float kLaunchMargin = 0.5f;

float Dot(const Vector3 &a, const Vector3 &b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
Vector3 Cross(const Vector3 &a, const Vector3 &b) {
  return Vector3(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X);
}
Vector3 Scale(const Vector3 &a, float s) { return Vector3(a.X * s, a.Y * s, a.Z * s); }
Vector3 Add(const Vector3 &a, const Vector3 &b) { return Vector3(a.X + b.X, a.Y + b.Y, a.Z + b.Z); }
Vector3 Sub(const Vector3 &a, const Vector3 &b) { return Vector3(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }
Vector3 Lerp(const Vector3 &a, const Vector3 &b, float t) { return Add(a, Scale(Sub(b, a), t)); }
// inertia tensors are symmetric, so row/column order does not matter
Vector3 Mul(const RED4ext::Matrix &m, const Vector3 &v) {
  return Vector3(m.X.X * v.X + m.Y.X * v.Y + m.Z.X * v.Z, m.X.Y * v.X + m.Y.Y * v.Y + m.Z.Y * v.Z,
                 m.X.Z * v.X + m.Y.Z * v.Y + m.Z.Z * v.Z);
}

// --- PhysX-owned flight -------------------------------------------------------------------
//
// With Mod Settings > PhysX Flight Physics on, a flying vehicle is simulated by PhysX alone:
// gravity, chassis contacts and surface friction are solved together in the PhysX step, so
// resting, skidding and crashing behave natively. The game has no such mode (even wrecks keep
// the RigidBody integrator), so it is built from the three sync points:
//   SyncFromPhysX   copy the PhysX pose and velocity into the RigidBody (not the delta)
//   IntegrateMotion skipped, the RigidBody no longer moves the vehicle; its velocity is put back to
//                   PhysX's (the fixed step's gravity left in it read as a sink)
//   PushToPhysX     write the PhysX velocity: current + LTBF thrust impulse + gravity * dt,
//                   instead of the velocity that chases the RigidBody pose
// The tracking velocities in the synchronizer are kept equal to what PhysX has, so switching
// back (flight off, or the setting off) resumes the vanilla delta sync with no jump.
// docs/design/physx-flight.md has the reverse-engineering behind this.

// vehicle::PhysXSynchronizer tracking: int state +0 (0 idle), pushed linear +0x10, angular +0x20
constexpr size_t kTrackingState = 0x0;
constexpr size_t kTrackingLinear = 0x10;
constexpr size_t kTrackingAngular = 0x20;
constexpr float kGravity = 9.81f;
constexpr float kMaxFrameDt = 0.1f;
// time constant for the contact spin to fade once contacts stop changing it
constexpr float kContactSpinDecay = 0.5f;
// a PhysX velocity correction counts as a contact above this size (m/s a frame): a light scrape
// pushes about a tenth of gravity's step
constexpr float kGroundPushThreshold = 0.015f;

using RED4ext::physics::ProxyHelper;

// vehicle::ChassisComponent::GetBodyIsKinematic, GetBodyLinearVelocity and GetBodyAngularVelocity (all inlined in
// 2.51): body 0's value as the chassis proxy's pending state has it
bool ChassisIsKinematic(void *chassis) {
  bool out = false;
  ProxyHelper::GetStateValue(static_cast<RED4ext::vehicle::ChassisComponent *>(chassis)->proxyID, 0, 0,
                             ProxyHelper::kStateValue_IsKinematic, &out, sizeof(out));
  return out;
}
RED4ext::Vector4 ChassisBodyVector(void *chassis, uint32_t aStateValue) {
  Vector3 out;
  ProxyHelper::GetStateValue(static_cast<RED4ext::vehicle::ChassisComponent *>(chassis)->proxyID, 0, 0, aStateValue,
                             &out, 0xC);
  return RED4ext::Vector4(out.X, out.Y, out.Z, 0.0f);
}
RED4ext::Vector4 ChassisLinearVelocity(void *chassis) {
  return ChassisBodyVector(chassis, ProxyHelper::kStateValue_LinearVelocity);
}
RED4ext::Vector4 ChassisAngularVelocity(void *chassis) {
  return ChassisBodyVector(chassis, ProxyHelper::kStateValue_AngularVelocity);
}
// vehicle::ChassisComponent::CreateWriter (inlined in 2.51): a writer on the chassis proxy, holding its lock
struct ChassisWriter : ProxyHelper {
  explicit ChassisWriter(void *chassis)
      : ProxyHelper(static_cast<RED4ext::vehicle::ChassisComponent *>(chassis)->proxyID,
                    &static_cast<RED4ext::vehicle::ChassisComponent *>(chassis)->sharedMutex) {
    mutex->Lock();
  }
  ~ChassisWriter() {
    UpdateProxyCache();
    Unlock();
  }
};
// vehicle::RigidBody::ApplyNewXform (inlined in 2.51): the pose, then the centre of mass and world inertia from it
void ApplyNewXform(RED4ext::vehicle::PhysicsData *rb, const RED4ext::WorldTransform &aXform) {
  auto body = reinterpret_cast<uint8_t *>(rb);
  *reinterpret_cast<RED4ext::WorldPosition *>(body + 0x150) = aXform.Position;
  *reinterpret_cast<RED4ext::Quaternion *>(body + 0x160) = aXform.Orientation;
  // void vehicle::RigidBody::RecalculateCOMPosition()
  RED4ext::UniversalRelocFunc<void (*)(void *)>(3738178120)(rb);
  // void vehicle::RigidBody::RecalculateMomentOfInertiaWorld()
  RED4ext::UniversalRelocFunc<void (*)(void *)>(2849248781)(rb);
}
void SetTracking(void *sync, const Vector3 &linear, const Vector3 &angular) {
  auto t = reinterpret_cast<uint8_t *>(sync);
  *reinterpret_cast<int32_t *>(t + kTrackingState) = 0;
  *reinterpret_cast<Vector3 *>(t + kTrackingLinear) = linear;
  *reinterpret_cast<Vector3 *>(t + kTrackingAngular) = angular;
}

// The RigidBody's world inertia and its inverse turned to aPose from its local ones (I_world = R I_local R^T). The game
// turns them in RigidBody::IntegrateMotion, which PhysX-owned flight skips, so they stayed at the last pose before
// PhysX took over: PushToPhysX turned the flight torque into spin with a tensor 38 degrees off the car's yaw, and a
// Shion's pitch answered 3x harder than its inertia with 0.54 of it into roll (a torque held on each axis in turn,
// and the world inertia read in the car's axes against its momentOfInertia).
void TurnInertia(RED4ext::vehicle::PhysicsData *rb, const RED4ext::Quaternion &aPose) {
  const float x = aPose.i, y = aPose.j, z = aPose.k, w = aPose.r;
  // column c is the body's axis c in the world
  const float R[3][3] = {{1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - z * w), 2.0f * (x * z + y * w)},
                         {2.0f * (x * y + z * w), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - x * w)},
                         {2.0f * (x * z - y * w), 2.0f * (y * z + x * w), 1.0f - 2.0f * (x * x + y * y)}};
  auto turn = [&](const RED4ext::Matrix &aLocal, RED4ext::Matrix &aWorld) {
    const RED4ext::Vector4 *rows[3] = {&aLocal.X, &aLocal.Y, &aLocal.Z};
    const float l[3][3] = {{rows[0]->X, rows[0]->Y, rows[0]->Z}, {rows[1]->X, rows[1]->Y, rows[1]->Z},
                           {rows[2]->X, rows[2]->Y, rows[2]->Z}};
    float o[3][3] = {};
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b)
        for (int c = 0; c < 3; ++c)
          for (int d = 0; d < 3; ++d)
            o[a][b] += R[a][c] * l[c][d] * R[b][d];
    RED4ext::Vector4 *out[3] = {&aWorld.X, &aWorld.Y, &aWorld.Z};
    for (int a = 0; a < 3; ++a) {
      out[a]->X = o[a][0];
      out[a]->Y = o[a][1];
      out[a]->Z = o[a][2];
    }
  };
  turn(rb->localInertiaTensor, rb->worldInertiaTensor);
  turn(rb->invertedLocalInertiaTensor, rb->invertedWorldInertiaTensor);
}

FlightComponent *GetActiveFlightComponent(RED4ext::vehicle::PhysicsData *rb) {
  if (!rb || !rb->vehicle) {
    return nullptr;
  }
  auto fc = FlightComponent::Get(rb->vehicle);
  return (fc && fc->active) ? fc : nullptr;
}
} // namespace

// void vehicle::PhysXSynchronizer::SyncFromPhysX(ChassisComponent &, RigidBody &, float, float, float)
// 2.31: 0x1401A56DC
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 547299556, PhysXSynchronizer_SyncFromPhysX, void *self, void *chassis,
                          RED4ext::vehicle::PhysicsData *rb, float a4, float consumedDt) {
  auto owner = GetActiveFlightComponent(rb);
  if (owner && owner->physxOwned && chassis && !ChassisIsKinematic(chassis)) {
    // full copy from PhysX
    struct alignas(16) {
      RED4ext::Vector4 position;
      RED4ext::Quaternion orientation;
    } pose;
    // Transform vehicle::ChassisComponent::GetBodyTransform() const
    RED4ext::IHookable::StaticHook<void *, 411244519>(chassis, &pose);
    // a pose past the world's fixed-point range (16384 m) or not finite would wrap to -16384
    if (!(std::fabs(pose.position.X) < 16000.0f && std::fabs(pose.position.Y) < 16000.0f &&
          std::fabs(pose.position.Z) < 16000.0f)) {
      return;
    }
    alignas(16) RED4ext::WorldTransform xform;
    xform.Position = RED4ext::WorldPosition(pose.position);
    xform.Orientation = pose.orientation;
    ApplyNewXform(rb, xform);
    if (Flight::Developer().currentInertia) {
      TurnInertia(rb, pose.orientation);
    }

    auto lv = ChassisLinearVelocity(chassis);
    auto av = ChassisAngularVelocity(chassis);
    if (owner->teleportHold >= 0.0f || owner->teleportSettle > 0) {
      // held or just let go after a teleport (Flight/Component.cpp): PhysX reports the jump as a
      // velocity (the distance over one frame); the car is at rest at the new place
      if (owner->teleportHold < 0.0f) {
        --owner->teleportSettle;
      }
      lv = RED4ext::Vector4();
      av = RED4ext::Vector4();
      {
        Vector3 zero;
        ChassisWriter writer(chassis);
        writer.SetLinearVelocity(zero, 0);
        writer.SetAngularVelocity(zero, 0);
      }
      SetTracking(self, Vector3(), Vector3());
    }

    // Inside the PhysX step only contacts change the spin, so what PhysX reports minus what
    // PushToPhysX wrote last frame is the spin the world gave the vehicle. Accumulate it with
    // a decay; FlightMode.ApplyPhysics leaves that part undamped.
    auto written = *reinterpret_cast<const Vector3 *>(reinterpret_cast<const uint8_t *>(self) + kTrackingAngular);
    auto worldSpin = Sub(Vector3(av.X, av.Y, av.Z), written);
    float decay = std::exp(-std::fmax(consumedDt, 0.0f) / kContactSpinDecay);
    owner->contactSpin = Add(Scale(owner->contactSpin, decay), worldSpin);
    if (!std::isfinite(Dot(owner->contactSpin, owner->contactSpin))) {
      owner->contactSpin = Vector3();
    }

    // Likewise the linear velocity PhysX changed is the contact push: its direction is the
    // surface normal and its size how hard the surface pushed (m/s this frame), the normal
    // impulse per mass that Coulomb friction scales with. Any surface: a car scraping along a
    // wall or a kerb grips it as it grips the road.
    auto writtenLinear =
        *reinterpret_cast<const Vector3 *>(reinterpret_cast<const uint8_t *>(self) + kTrackingLinear);
    auto push = Sub(Vector3(lv.X, lv.Y, lv.Z), writtenLinear);
    float pushLen = std::sqrt(Dot(push, push));
    owner->groundContact = std::isfinite(pushLen) && pushLen > kGroundPushThreshold;
    if (owner->groundContact) {
      owner->groundNormal = Scale(push, 1.0f / pushLen);
      owner->groundPush = pushLen;
    }

    rb->velocity = Vector3(lv.X, lv.Y, lv.Z);
    rb->angularVelocity = Vector3(av.X, av.Y, av.Z);
    rb->force = Vector3();
    rb->torque = Vector3();
    owner->physxLinear = rb->velocity;
    owner->physxAngular = rb->angularVelocity;
    owner->physxCopied = true;
    SetTracking(self, rb->velocity, rb->angularVelocity);
    // PushToPhysX only runs on frames with a physics step (60 Hz), this runs every frame: add up
    // the time so gravity covers all of it, not just the last frame (above 60 fps that left about
    // a quarter of gravity out and flying vehicles drifted up)
    owner->physxFrameDt += consumedDt;
    return;
  }

  if (owner) {
    owner->contactSpin = Vector3();
    owner->physxFrameDt = 0.0f;
    owner->physxCopied = false;
  }
  auto v0 = rb ? rb->velocity : Vector3();
  auto w0 = rb ? rb->angularVelocity : Vector3();
  PhysXSynchronizer_SyncFromPhysX_Original(self, chassis, rb, a4, consumedDt);

  auto fc = owner;
  if (!fc) {
    return;
  }
  auto dv = Sub(rb->velocity, v0);
  auto dw = Sub(rb->angularVelocity, w0);
  float len = std::sqrt(Dot(dv, dv));
  if (!std::isfinite(len) || len <= kSupportThreshold) {
    if (fc->framesSinceSupport < 1000) {
      fc->framesSinceSupport++;
    }
    return;
  }
  auto dir = Scale(dv, 1.0f / len);

  // 1. launch guard
  float approach = -Dot(v0, dir);
  float allowed = std::fmax(approach, 0.0f) * (1.0f + kRestitution) + kLaunchMargin;
  if (len > allowed) {
    float s = allowed / len;
    dv = Scale(dv, s);
    dw = Scale(dw, s);
    rb->velocity = Add(v0, dv);
    rb->angularVelocity = Add(w0, dw);
  }

  // 2. support normal and contact offset
  if (dir.Z <= kMinSupportUp || rb->inverseMass <= 0.0f) {
    if (fc->framesSinceSupport < 1000) {
      fc->framesSinceSupport++;
    }
    return;
  }
  auto J = Scale(dv, 1.0f / rb->inverseMass);
  auto T = Mul(rb->worldInertiaTensor, dw);
  float jj = Dot(J, J);
  auto r = jj > 0.000001f ? Scale(Cross(J, T), 1.0f / jj) : Vector3();
  float rl = std::sqrt(Dot(r, r));
  if (!std::isfinite(rl)) {
    r = Vector3();
  } else if (rl > kMaxOffset) {
    r = Scale(r, kMaxOffset / rl);
  }

  bool fresh = fc->framesSinceSupport > kSupportFrames;
  auto n = Lerp(fresh ? Vector3(0.0f, 0.0f, 1.0f) : fc->supportNormal, dir, kNormalBlend);
  float nl = std::sqrt(Dot(n, n));
  if (nl > 0.0001f) {
    fc->supportNormal = Scale(n, 1.0f / nl);
  }
  fc->supportOffset = fresh ? r : Lerp(fc->supportOffset, r, kOffsetBlend);
  fc->framesSinceSupport = 0;
}

// vehicle::RigidBody::IntegrateMotion(float) (2.5: hash 2021199885) runs once per fixed step after gravity and the
// wheel contact solve. Patch 2.51 inlined it into vehicle::BaseObject::FixedUpdate; its hook is now the two halves
// below (RigidBodyStep.hpp), started from the Recalculate hook (VehicleSpeedUnlimiter.cpp).
namespace {
// what BeginIntegrate held for the step's integration; FixedUpdate runs a vehicle's step on one thread
struct HeldStep {
  RED4ext::vehicle::PhysicsData *rigidBody = nullptr;
  Vector3 velocity;
  RED4ext::Quaternion spin;
};
thread_local HeldStep held;

// the return address of FixedUpdate's call to Recalculate, found when the plugin loads
uintptr_t fixedUpdateRecalculateReturn = 0;

struct RigidBodyStepModule : FlightModule {
  void Load(const RED4ext::Sdk *aSdk, RED4ext::PluginHandle aHandle) override {
    // void vehicle::BaseObject::FixedUpdate(FixedUpdateContext const &, tick::Info const &)
    auto fixedUpdate = reinterpret_cast<const uint8_t *>(RED4ext::UniversalRelocBase::Resolve(2899975327));
    // void vehicle::RigidBody::Recalculate(void)
    auto recalculate = RED4ext::UniversalRelocBase::Resolve(593628708);
    // 2.51: the call is 0x46 bytes in
    for (size_t i = 0; fixedUpdate && recalculate && i < 0x100; ++i) {
      if (fixedUpdate[i] != 0xE8) {
        continue;
      }
      auto next = reinterpret_cast<uintptr_t>(fixedUpdate + i + 5);
      if (next + *reinterpret_cast<const int32_t *>(fixedUpdate + i + 1) == recalculate) {
        fixedUpdateRecalculateReturn = next;
        break;
      }
    }
    if (fixedUpdateRecalculateReturn) {
      spdlog::info("FixedUpdate calls Recalculate, returning to 0x{:X}", fixedUpdateRecalculateReturn);
    } else {
      spdlog::error("FixedUpdate's call to Recalculate not found: flying cars sink into what they rest on");
    }
  }
};
REGISTER_FLIGHT_MODULE(RigidBodyStepModule);
} // namespace

bool RigidBodyStep::IsFixedUpdateCall(void *aReturnAddress) {
  return fixedUpdateRecalculateReturn && reinterpret_cast<uintptr_t>(aReturnAddress) == fixedUpdateRecalculateReturn;
}

bool RigidBodyStep::BeginIntegrate(RED4ext::vehicle::PhysicsData *rb) {
  auto fc = GetActiveFlightComponent(rb);
  if (fc && fc->physxOwned) {
    // PhysX moves the vehicle; the pose comes back in SyncFromPhysX. Recalculate is skipped, as IntegrateMotion
    // was, and the velocity and spin term are held at zero so the inlined integration leaves the pose alone
    // (EndIntegrate puts them back).
    held.rigidBody = rb;
    held.velocity = rb->velocity;
    held.spin = rb->orientation;
    rb->velocity = Vector3();
    rb->orientation = RED4ext::Quaternion(0.0f, 0.0f, 0.0f, 0.0f);
    return true;
  }
  if (fc && fc->framesSinceSupport <= kSupportFrames) {
    // Linear only, at the centre of mass. Applying the impulse at the estimated contact
    // point (with an angular part) fed back into PushToPhysX's orientation chase and rocked
    // the vehicle diagonally, so the offset only weights the support: full when the contact
    // is under the centre of mass, none for a corner far off it, which then pivots and falls
    // freely.
    const auto &n = fc->supportNormal;
    const auto &r = fc->supportOffset;
    float offCentre = std::sqrt(Dot(r, r));
    float weight = 1.0f - std::fmin(offCentre / kFullReleaseOffset, 1.0f);
    float vn = Dot(rb->velocity, n);
    if (weight > 0.0f && vn < -kCreepSpeed) {
      rb->velocity = Sub(rb->velocity, Scale(n, (vn + kCreepSpeed) * weight));
    }
  }
  return false;
}

void RigidBodyStep::EndIntegrate(RED4ext::vehicle::PhysicsData *rb) {
  if (!rb || held.rigidBody != rb) {
    return;
  }
  held.rigidBody = nullptr;
  rb->velocity = held.velocity;
  rb->orientation = held.spin;
  // The step's gravity and wheel solve have changed the RigidBody's velocity, which nothing moves with now
  // (PushToPhysX writes from PhysX's own), but the scripts read it (GetLinearVelocity): put PhysX's back. Left
  // in, the vertical speed read a step of gravity low, 0.16 m/s at 60 fps, and every mode's damping lifted the
  // car against a sink that was not there (Hover & Fly hovered 0.14 m over its hover height)
  auto fc = GetActiveFlightComponent(rb);
  if (fc && fc->physxCopied) {
    rb->velocity = fc->physxLinear;
    rb->angularVelocity = fc->physxAngular;
  }
}

// bool vehicle::PhysXSynchronizer::PushToPhysX(ChassisComponent &, RigidBody const &, float, float, float)
// 2.31: 0x1401A4F20, once per frame after the last fixed step
REGISTER_FLIGHT_HOOK_HASH(char __fastcall, 3628605463, PhysXSynchronizer_PushToPhysX, void *self, void *chassis,
                          RED4ext::vehicle::PhysicsData *rb, float a4, float a5, float a6) {
  auto fc = GetActiveFlightComponent(rb);
  if (!fc || !fc->physxOwned || !chassis || ChassisIsKinematic(chassis) || rb->inverseMass <= 0.0f) {
    return PhysXSynchronizer_PushToPhysX_Original(self, chassis, rb, a4, a5, a6);
  }

  float dt = std::fmin(std::fmax(fc->physxFrameDt, 0.0f), kMaxFrameDt);
  fc->physxFrameDt = 0.0f;
  // for FlightComponent.AngularImpulseFor: the inertia the impulse below is applied with
  fc->worldInertia = rb->worldInertiaTensor;
  fc->worldInertiaValid = true;
  auto lv = ChassisLinearVelocity(chassis);
  auto av = ChassisAngularVelocity(chassis);
  if (fc->teleportHold >= 0.0f || fc->teleportSettle > 0) {
    lv = RED4ext::Vector4(); // the jump of a teleport, not a velocity (SyncFromPhysX above)
    av = RED4ext::Vector4();
  }
  auto linear = Add(Vector3(lv.X, lv.Y, lv.Z), Scale(fc->pendingImpulse, rb->inverseMass));
  linear.Z -= kGravity * dt;
  auto angular = Add(Vector3(av.X, av.Y, av.Z), Mul(rb->invertedWorldInertiaTensor, fc->pendingAngularImpulse));
  fc->pendingImpulse = Vector3();
  fc->pendingAngularImpulse = Vector3();

  // Extra Coulomb friction against what the car touches: PhysX's own friction uses the chassis
  // material, which lets cars slide like soap. Remove up to groundFriction * normal push of the
  // sliding speed along the surface this frame.
  if (fc->groundContact && fc->groundFriction > 0.0f) {
    const auto &n = fc->groundNormal;
    auto tangent = Sub(linear, Scale(n, Dot(linear, n)));
    float slide = std::sqrt(Dot(tangent, tangent));
    if (slide > 0.0001f) {
      float remove = std::fmin(slide, fc->groundFriction * fc->groundMaterialFriction * fc->groundPush);
      linear = Sub(linear, Scale(tangent, remove / slide));
    }
  }
  // not finite, or faster than anything flies (a teleport's jump read as a velocity): leave it
  if (!std::isfinite(linear.X + linear.Y + linear.Z + angular.X + angular.Y + angular.Z) ||
      Dot(linear, linear) > kMaxSpeed * kMaxSpeed || Dot(angular, angular) > kMaxSpin * kMaxSpin) {
    return PhysXSynchronizer_PushToPhysX_Original(self, chassis, rb, a4, a5, a6);
  }

  {
    // committed and unlocked as it goes out of scope
    ChassisWriter writer(chassis);
    writer.SetLinearVelocity(linear, 0);
    writer.SetAngularVelocity(angular, 0);
    writer.SetIsSleeping(false, 0);
  }

  rb->velocity = linear;
  rb->angularVelocity = angular;
  SetTracking(self, linear, angular);
  return 1;
}
