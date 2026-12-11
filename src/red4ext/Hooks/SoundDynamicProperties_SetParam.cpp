#include "Utils/FlightModule.hpp"
#include <RED4ext/Common.hpp>

#include <atomic>

namespace VehicleAudio {
extern std::atomic<uint64_t> flyingVehicle;
extern std::atomic<void *> generalEntry;
extern std::atomic<uint64_t> generalEntity;
} // namespace VehicleAudio

// The properties live 0x10 into audio::SoundPropertiesEntry
constexpr uintptr_t kPropertiesOffset = 0x10;

// void audio::SoundDynamicProperties::SetParam(CName param, float value, float interp)
//
// No road under a flying car: the game's driving wind (v_car_movement_wind, on the car's general
// emitter) carries a road surface layer that follows veh_speed and the last surface the wheels
// touched, so in the air it played a dirt or gravel rush that grew with speed. veh_speed is held at
// 0 on the general emitter while flying; the engine and wheel emitters keep it, and LTBF's own wind
// (FMOD) takes over. Found by muting in flight. The general emitter's entry is found by
// SoundPropertyAllocator_AcquireEntry.cpp.
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 1868829864, SoundDynamicProperties_SetParam, void *aProperties,
                          RED4ext::CName aParam, float aValue, float aInterp) {
  static const RED4ext::CName speed("veh_speed");
  if (aParam == speed) {
    auto entry = VehicleAudio::generalEntry.load();
    auto flying = VehicleAudio::flyingVehicle.load();
    if (entry && flying != 0 && VehicleAudio::generalEntity.load() == flying &&
        reinterpret_cast<uintptr_t>(entry) + kPropertiesOffset == reinterpret_cast<uintptr_t>(aProperties)) {
      aValue = 0.0f;
    }
  }
  SoundDynamicProperties_SetParam_Original(aProperties, aParam, aValue, aInterp);
}
