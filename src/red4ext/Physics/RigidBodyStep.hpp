#pragma once

#include <RED4ext/Scripting/Natives/Generated/vehicle/BaseObject.hpp>
#include <RED4ext/Scripting/Natives/vehiclePhysicsData.hpp>

// Patch 2.51 inlined vehicle::RigidBody's small functions into their callers: IntegrateMotion,
// ApplyImpulse, ApplyAngularImpulse and ForceSetLinearVelocity have no address of their own any more.
// What the mod did in their hooks is done from the functions around them, through these.

namespace RigidBodyStep {
// True when the Recalculate hook was called from vehicle::BaseObject::FixedUpdate, which IntegrateMotion
// was inlined into: Recalculate, then the pose moved on by deltaTime times the velocity and the spin term
// (PhysicsData::orientation), then the centre of mass and the world inertia worked out again.
bool IsFixedUpdateCall(void *aReturnAddress);
// IntegrateMotion's start, from the Recalculate hook on FixedUpdate's call. True to skip Recalculate:
// PhysX moves the car, and the velocity and spin term are held at zero so the inlined integration leaves
// the pose where it is.
bool BeginIntegrate(RED4ext::vehicle::PhysicsData *aRigidBody);
// After the inlined integration (FixedUpdate_PostSolve, the next thing FixedUpdate does, or after
// FixedUpdate): puts back what BeginIntegrate held. Does nothing when nothing is held.
void EndIntegrate(RED4ext::vehicle::PhysicsData *aRigidBody);
} // namespace RigidBodyStep

namespace ImpulseGuard {
// While the vehicle flies, the force and torque a game function adds to its rigid body inside this scope
// are dropped. Wraps the functions ApplyImpulse and ApplyAngularImpulse were inlined into.
class Scope {
public:
  explicit Scope(RED4ext::vehicle::BaseObject *aVehicle);
  ~Scope();
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;

private:
  friend void BeforeRecalculate(RED4ext::vehicle::PhysicsData *aRigidBody);
  RED4ext::vehicle::PhysicsData *rigidBody = nullptr;
  RED4ext::Vector3 force;
  RED4ext::Vector3 torque;
  Scope *outer = nullptr;
};

// From the Recalculate hook, before the original folds force and torque into the velocity: drops what was
// added inside an open scope for this rigid body, so only what was there before reaches the velocity.
void BeforeRecalculate(RED4ext::vehicle::PhysicsData *aRigidBody);
} // namespace ImpulseGuard
