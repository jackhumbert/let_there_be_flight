#include "Summon/FlightCarSummon.hpp"
#include "Utils/FlightModule.hpp"
#include "Utils/Resolve.hpp"

#include <RED4ext/GameEngine.hpp>
#include <RED4ext/Scripting/Natives/Generated/vehicle/GarageComponent.hpp>
#include <RED4ext/Scripting/Natives/Generated/vehicle/GarageComponentPS.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>

// Brings a car LTBF flew in back with the save made in it (docs/design/vehicle-summon.md section 3).
//
// On a load the garage restores the cars of its own spawns (spawnedVehiclesData), and the car V sits in
// (mountedVehicleData) only when it took it over from traffic (mountedVehicleStolen). A car spawned through
// RequestNewVehicle is neither, so V came back mounted to a car that is not there: no way out, and the fast travel lock
// of being in a vehicle for good. Its id is in the save all the same, and its state too (GarageComponent::OnMountEvent
// keeps both), so it only has to be on the list before the garage reads it.

// game::PersistencySystem::IsPersistencyEnabledForDynamicEntity(unsigned int) const
constexpr uint32_t kIsPersistencyEnabledHash = 3925941006;

namespace {
using namespace RED4ext;

// The car V was last in, of those that come back with the save
ent::EntityID g_loadedCar;

// Whether the save has the dynamic entity's state. The garage drops it with the car, so this is false for a car that was
// despawned after V left it.
bool IsSaved(ent::EntityID aEntity) {
  using IsPersistencyEnabled_t = bool(__fastcall *)(void *, uint32_t);
  static const auto isEnabled = reinterpret_cast<IsPersistencyEnabled_t>(Utils::TryResolve(kIsPersistencyEnabledHash));
  auto *engine = CGameEngine::Get();
  auto *type = CRTTISystem::Get()->GetType("gamePersistencySystem");
  auto *system = type && engine && engine->framework && engine->framework->gameInstance
                     ? engine->framework->gameInstance->GetSystem(type)
                     : nullptr;
  return isEnabled && system && isEnabled(system, static_cast<uint32_t>(aEntity.hash));
}

vehicle::GarageComponentPS *SavedState(vehicle::GarageComponent *aGarage) {
  // game::Component::persistentState, read on 2.51
  auto *state = *reinterpret_cast<IScriptable **>(reinterpret_cast<uintptr_t>(aGarage) + 0x98);
  auto *type = CRTTISystem::Get()->GetClass("vehicleGarageComponentPS");
  return state && type && state->GetType()->IsA(type) ? reinterpret_cast<vehicle::GarageComponentPS *>(state) : nullptr;
}

void ListMountedVehicle(vehicle::GarageComponentPS &aState) {
  const auto mounted = aState.mountedVehicleData;
  if (!mounted.entityID.hash || !mounted.spawnRecordID.value || aState.mountedVehicleStolen) {
    return;
  }
  const auto isMounted = [&](const auto &aCar) { return aCar.entityID.hash == mounted.entityID.hash; };
  if (std::any_of(aState.spawnedVehiclesData.begin(), aState.spawnedVehiclesData.end(), isMounted)) {
    g_loadedCar = mounted.entityID;
    return;
  }
  if (std::any_of(aState.unregisteredVehiclesData.begin(), aState.unregisteredVehiclesData.end(), isMounted)) {
    return;
  }
  // only V's own: a car of a quest or of another mod is theirs to bring back
  const auto owned = std::find_if(aState.unlockedVehicleArray.begin(), aState.unlockedVehicleArray.end(),
                                  [&](const auto &aCar) { return aCar.vehicleID.recordID == mounted.spawnRecordID; });
  if (owned == aState.unlockedVehicleArray.end()) {
    return;
  }
  if (!IsSaved(mounted.entityID)) {
    spdlog::info("[Summon] the car V was last in ({:016x}) is not in the save", mounted.spawnRecordID.value);
    return;
  }
  g_loadedCar = mounted.entityID;
  auto car = mounted;
  car.despawnOnDistanceEnabled = true; // as the garage's player summon sets it
  // one car of a record at a time, as the garage's spawn keeps it: the one V sits in stands for an earlier one
  const auto same = std::find_if(aState.spawnedVehiclesData.begin(), aState.spawnedVehiclesData.end(),
                                 [&](const auto &aCar) { return aCar.spawnRecordID == mounted.spawnRecordID; });
  if (same != aState.spawnedVehiclesData.end()) {
    *same = car;
  } else {
    aState.spawnedVehiclesData.PushBack(car);
  }
  // the garage takes a restored car away again when its last car of the record was a wreck; its summon repairs first
  if (owned->health < 0.1f) {
    owned->health = 100.0f;
  }
  spdlog::info("[Summon] the car V was last in ({:016x}) goes on the garage's list to come back with the save",
               mounted.spawnRecordID.value);
}
} // namespace

// void vehicle::GarageComponent::OnAttach(ent::ComponentAttachContext const&)
REGISTER_FLIGHT_HOOK_HASH(void, 4263123779, GarageComponent_OnAttach, RED4ext::vehicle::GarageComponent *garage,
                          const void *context) {
  g_loadedCar = {};
  if (auto *state = SavedState(garage)) {
    ListMountedVehicle(*state);
  }
  GarageComponent_OnAttach_Original(garage, context);
}

RED4ext::ent::EntityID FlightCarSummon::LoadedCar() { return g_loadedCar; }
