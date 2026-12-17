#include "Summon/FlightCarSummon.hpp"

#include "Flight/Settings.hpp"
#include "Utils/Resolve.hpp"

#include <Windows.h>
#include <spdlog/spdlog.h>

#include <RED4ext/Scripting/IScriptable.hpp>
#include <RED4ext/Scripting/Natives/entEntityID.hpp>
#include <RED4ext/Scripting/Natives/Generated/Quaternion.hpp>
#include <RED4ext/Scripting/Natives/Generated/Vector4.hpp>
#include <RED4ext/Scripting/Natives/Transform.hpp>
#include <RED4ext/TweakDB.hpp>

#include <optional>
#include <shared_mutex>

// game::VehicleSystem::RequestNewVehicle(WorldTransform const&, TweakDBID,
// red::FixedSizeFunction<void(EntityStub*),64,8> const&), a virtual bool: its RED4ext address hash
// (in the address database of 2.5 and 2.51). The call also checks that the VehicleSystem's vtable
// holds it (see FlightCarSummon.hpp).
constexpr uint32_t kRequestNewVehicleHash = 1416967275;

namespace {
// The red::FixedSizeFunction the spawn takes: 64 bytes of storage plus the erased dispatcher
// (the table of handlers) at +64. The machinery reads that slot unconditionally and calls its
// [0] with (the wrapper's capture, the EntityStub*'s location) when the stub materializes, its
// [8] when copying the callable (dest, this) and its [24] to destroy (the buffer) : a
// zeroed callback puts null there, and the materialize's call through it crashes the game (docs/design/vehicle-summon.md section 3). The table's
// unfilled entries point at the destroy no-op: a call through any slot lands somewhere safe.
RED4ext::ent::EntityID g_lastSpawnedEntity;

void __fastcall SpawnDispatchInvoke(void* /*aCapture*/, void** aStubPtr) {
  auto* stub = aStubPtr ? *aStubPtr : nullptr;
  if (stub) {
    // the stub's entity id, the field the machinery's own broadcast reads
    g_lastSpawnedEntity =
        *reinterpret_cast<RED4ext::ent::EntityID*>(reinterpret_cast<uintptr_t>(stub) + 64);
  }
}

void __fastcall SpawnDispatchCopy(void* aDest, void* aSrc) {
  auto* dest = reinterpret_cast<void**>(aDest);
  memset(dest, 0, 64);
  dest[8] = aSrc ? *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(aSrc) + 64) : nullptr;
}

void __fastcall SpawnDispatchNothing(void* /*aBuffer*/) {}

void* g_spawnDispatcher[8] = {
    SpawnDispatchInvoke, SpawnDispatchCopy, SpawnDispatchNothing, SpawnDispatchNothing,
    SpawnDispatchNothing, SpawnDispatchNothing, SpawnDispatchNothing, SpawnDispatchNothing,
};

// A Bool flat; none when it is not set, or is of another type (TryGetValue does not check).
std::optional<bool> BoolFlat(RED4ext::TweakDBID aFlat) {
  auto* tweaks = RED4ext::TweakDB::Get();
  auto* boolType = RED4ext::CRTTISystem::Get()->GetType("Bool");
  if (!tweaks || !boolType) {
    return std::nullopt;
  }
  std::shared_lock<RED4ext::SharedSpinLock> lock(tweaks->mutex00);
  auto* flat = tweaks->GetFlatValue(aFlat);
  if (!flat) {
    return std::nullopt;
  }
  const RED4ext::CStackType value = flat->GetValue();
  if (value.type != boolType || !value.value) {
    return std::nullopt;
  }
  return *static_cast<bool*>(value.value);
}
} // namespace

bool FlightCarSummon::IsServiceVehicle(RED4ext::TweakDBID aRecord) {
  return !BoolFlat(RED4ext::TweakDBID(aRecord, ".canBeActiveVehicle")).value_or(true);
}

bool FlightCarSummon::RecordCanFly(RED4ext::TweakDBID aRecord, bool aWhitelistOnly) {
  if (BoolFlat(RED4ext::TweakDBID(aRecord, ".flightDisabled")).value_or(false)) {
    return false;
  }
  const auto listed = BoolFlat(RED4ext::TweakDBID(aRecord, ".canEnterFlight"));
  if (listed.has_value()) {
    return *listed;
  }
  return !aWhitelistOnly && BoolFlat(RED4ext::TweakDBID("player.vehicle.canEnterFlight")).value_or(true);
}

bool FlightCarSummon::SpawnVehicleAt(RED4ext::TweakDBID aRecord, float aX, float aY, float aZ,
                                     float aYaw) {
  spdlog::info("[FlightCarSummon] SpawnVehicleAt: record {:016x} at ({:0.1f}, {:0.1f}, {:0.1f}) yaw {:0.0f}",
               aRecord.value, aX, aY, aZ, aYaw);
  ZeroMemory(&g_lastSpawnedEntity, sizeof(g_lastSpawnedEntity)); // no stale capture from an earlier summon
  auto* rtti = RED4ext::CRTTISystem::Get();
  // the RTTI type's name is "gameVehicleSystem"; the script-visible "VehicleSystem" is only
  // its alias and the hash lookup here finds nothing for it
  auto* type = rtti ? rtti->GetType("gameVehicleSystem") : nullptr;
  if (!type) {
    spdlog::warn("[FlightCarSummon] no gameVehicleSystem type in the RTTI - no spawn");
    return false;
  }
  auto* engine = RED4ext::CGameEngine::Get();
  auto* system = engine && engine->framework && engine->framework->gameInstance
                     ? engine->framework->gameInstance->GetSystem(type)
                     : nullptr;
  if (!system || !aRecord.value) {
    spdlog::warn("[FlightCarSummon] no VehicleSystem system or a zero record - no spawn");
    return false;
  }
  // the record must be in TweakDB at all - through the C++ API, not the script native: the
  // GetVehicleRecord wrapper's native binding can be unbound in a modded launch and the script
  // call crashes no matter whose frame it is (docs/design/vehicle-summon.md section 3)
  auto* tweaks = RED4ext::TweakDB::Get();
  RED4ext::Handle<RED4ext::IScriptable> vehicleRecord;
  if (!tweaks || !tweaks->TryGetRecord(aRecord, vehicleRecord) || !vehicleRecord) {
    spdlog::warn("[FlightCarSummon] record {:016x} is not a TweakDB record - no spawn", aRecord.value);
    return false;
  }
  auto* vtable = *reinterpret_cast<void***>(system);
  if (!vtable) {
    return false;
  }
  const auto expected = Utils::TryResolve(kRequestNewVehicleHash);
  if (!expected) {
    spdlog::warn("[FlightCarSummon] RequestNewVehicle is not in this game's address database - the pad summon "
                 "yields to vanilla");
    return false;
  }
  for (uintptr_t i = 0; i < 256; ++i) {
    auto* entry = vtable[i];
    if (reinterpret_cast<uintptr_t>(entry) != expected) {
      continue;
    }
    spdlog::info("[FlightCarSummon] RequestNewVehicle at the VehicleSystem vtable slot {}", i);
    // (WorldTransform const&: three int32 of the fixed-point position, the float read as the
    // value scaled by 2^17 (math::WorldTransform::_ToXForm multiplies by 2^-17), then the
    // quaternion; TweakDBID by value; our FixedSizeFunction const& - storage plus the
    // dispatcher at +64.) Verified against the 2.5 binary (the summon machine's own spawn, and
    // a spawn that passed floats here landed 8 km up); a vtable that does not hold the resolved function
    // never gets here.
    struct alignas(16) WorldTransform {
      int32_t x;
      int32_t y;
      int32_t z;
      int32_t zero;
      RED4ext::Quaternion orientation; // 10
    };
    const auto yawRad = aYaw * 0.0174532925f;
    WorldTransform at{};
    at.x = static_cast<int32_t>(aX * 131072.0f);
    at.y = static_cast<int32_t>(aY * 131072.0f);
    at.z = static_cast<int32_t>(aZ * 131072.0f);
    at.orientation =
        RED4ext::Quaternion(0.0f, 0.0f, std::sin(yawRad * 0.5f), std::cos(yawRad * 0.5f));
    alignas(8) struct {
      uint8_t storage[64];
      void* dispatcher;
    } callback = {};
    callback.dispatcher = g_spawnDispatcher;
    using RequestFn = bool(__fastcall*)(void*, const void*, uint64_t, const void*);
    return reinterpret_cast<RequestFn>(entry)(system, &at, aRecord.value, &callback);
  }
  spdlog::warn(
      "[FlightCarSummon] RequestNewVehicle is not in the VehicleSystem's vtable - the pad summon yields to vanilla");
  return false;
}

RED4ext::ent::EntityID FlightCarSummon::LastSpawnEntity() {
  return g_lastSpawnedEntity;
}

bool FlightCarSummon::AutopilotLands() {
  const auto &autopilot = Flight::AutopilotPlayer();
  return autopilot.enabled && autopilot.landingMode != 0; // not Hover
}