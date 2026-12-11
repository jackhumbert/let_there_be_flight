#include "VehicleSpeedUnlimiter.hpp"
#include "RigidBodyStep.hpp"
#include <Windows.h>
#include <intrin.h>
#include <cstring>
#include <vector>

// Vehicle Speed Unlimiter: the game zeroes a vehicle's velocity once it passes 100 m/s.

namespace vehicle {

// void vehicle::RigidBody::Recalculate(void): folds force and torque into the velocity, then works out the spin
// term from the angular velocity
REGISTER_FLIGHT_HOOK_HASH(short, 593628708, RigidBody_Recalculate, RED4ext::vehicle::PhysicsData *ps) {
  // IntegrateMotion's start, inlined into FixedUpdate in 2.51
  if (RigidBodyStep::IsFixedUpdateCall(_ReturnAddress()) && RigidBodyStep::BeginIntegrate(ps)) {
    return 0;
  }
  ImpulseGuard::BeforeRecalculate(ps);

  // apply force to linear velocity
  RED4ext::Vector3 unlimitedVelocity;
  unlimitedVelocity.X = ps->velocity.X + ps->force.X * ps->inverseMass;
  unlimitedVelocity.Y = ps->velocity.Y + ps->force.Y * ps->inverseMass;
  unlimitedVelocity.Z = ps->velocity.Z + ps->force.Z * ps->inverseMass;

  auto result = RigidBody_Recalculate_Original(ps);

  // ignore speed limit in og function
  if (result != FP_INFINITE) {
    ps->velocity = unlimitedVelocity;
  }

  return result;
}

} // namespace vehicle

// vehicle::RigidBody::ForceSetLinearVelocity(Vector4 const &) (2.5: hash 4067628720) left the velocity alone when
// the new one was 100 m/s or faster, or not finite; its hook set it anyway when finite. Patch 2.51 inlined it into
// its callers. Two of them set a velocity they work out from a move (the others set zero, or check the speed
// themselves): their inlined check is `comiss xmmN, [10000.0]` then `jnb`, the speed squared against 100 m/s
// squared, after the check for not finite. The `jnb` is taken out, so a finite velocity is always set.
namespace {
struct SpeedCapSite {
  uint32_t hash;
  const char *name;
  size_t size;    // bytes of the function to look through (2.51)
  int expected;   // checks to find in it
};
constexpr SpeedCapSite kSpeedCapSites[] = {
    // void vehicle::SuspensionBase::ForceMoveTo(WorldTransform const &, float)
    {542316499, "SuspensionBase::ForceMoveTo", 0x7D0, 1},
    // void vehicle::BaseObject::PostMove_Common(float, tick::Info const &)
    {2709001554, "BaseObject::PostMove_Common", 0xA31, 2},
};

struct SpeedCapPatch {
  uint8_t *address;
  uint8_t original[2];
};
std::vector<SpeedCapPatch> speedCapPatches;

void WriteCode(uint8_t *aAddress, const uint8_t *aBytes, size_t aSize) {
  DWORD protect;
  if (VirtualProtect(aAddress, aSize, PAGE_EXECUTE_READWRITE, &protect)) {
    std::memcpy(aAddress, aBytes, aSize);
    VirtualProtect(aAddress, aSize, protect, &protect);
    FlushInstructionCache(GetCurrentProcess(), aAddress, aSize);
  }
}

struct SpeedCapModule : FlightModule {
  void Load(const RED4ext::Sdk *aSdk, RED4ext::PluginHandle aHandle) override {
    for (const auto &site : kSpeedCapSites) {
      auto code = reinterpret_cast<uint8_t *>(RED4ext::UniversalRelocBase::Resolve(site.hash));
      std::vector<uint8_t *> found;
      for (size_t i = 0; code && i + 10 <= site.size; ++i) {
        // comiss xmmN, dword ptr [rip + disp32]; jnb short
        if (code[i] != 0x0F || code[i + 1] != 0x2F || (code[i + 2] & 0xC7) != 0x05 || code[i + 7] != 0x73) {
          continue;
        }
        auto constant = code + i + 7 + *reinterpret_cast<const int32_t *>(code + i + 3);
        float value;
        std::memcpy(&value, constant, sizeof(value));
        if (value == 10000.0f) {
          found.push_back(code + i + 7);
        }
      }
      if (static_cast<int>(found.size()) != site.expected) {
        spdlog::error("Speed limit in {}: found {} checks, not {}; left in", site.name, found.size(), site.expected);
        continue;
      }
      for (auto jump : found) {
        speedCapPatches.push_back({jump, {jump[0], jump[1]}});
        const uint8_t nops[2] = {0x90, 0x90};
        WriteCode(jump, nops, sizeof(nops));
      }
      spdlog::info("Speed limit in {} lifted", site.name);
    }
  }

  void Unload(const RED4ext::Sdk *aSdk, RED4ext::PluginHandle aHandle) override {
    for (const auto &patch : speedCapPatches) {
      WriteCode(patch.address, patch.original, sizeof(patch.original));
    }
    speedCapPatches.clear();
  }
};
REGISTER_FLIGHT_MODULE(SpeedCapModule);
} // namespace
