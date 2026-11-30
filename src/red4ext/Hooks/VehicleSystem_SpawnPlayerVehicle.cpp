#include "Summon/FlightCarSummon.hpp"
#include "Utils/FlightModule.hpp"

#include <atomic>

// Counts the script calls of the two natives that ask the garage for a car, so the summon wraps can tell a summon
// the game tried (and may have failed) from one another mod held back (docs/design/vehicle-summon.md section 5).
namespace {
std::atomic<int32_t> g_spawnCalls{0};
}

// void game::VehicleSystem::funcSpawnActivePlayerVehicle(CScriptStackFrame&, void*, rtti::IType const*)
REGISTER_FLIGHT_HOOK_HASH(void, 1700865110, VehicleSystem_funcSpawnActivePlayerVehicle, void *self,
                          RED4ext::CStackFrame &frame, void *result, const void *resultType) {
  g_spawnCalls++;
  VehicleSystem_funcSpawnActivePlayerVehicle_Original(self, frame, result, resultType);
}

// void game::VehicleSystem::funcSpawnPlayerVehicle(CScriptStackFrame&, void*, rtti::IType const*)
REGISTER_FLIGHT_HOOK_HASH(void, 2140348922, VehicleSystem_funcSpawnPlayerVehicle, void *self,
                          RED4ext::CStackFrame &frame, void *result, const void *resultType) {
  g_spawnCalls++;
  VehicleSystem_funcSpawnPlayerVehicle_Original(self, frame, result, resultType);
}

int32_t FlightCarSummon::GarageSpawnCalls() {
  // without both hooks the count cannot be trusted
  if (!VehicleSystem_funcSpawnActivePlayerVehicle_Original || !VehicleSystem_funcSpawnPlayerVehicle_Original) {
    return -1;
  }
  return g_spawnCalls;
}
