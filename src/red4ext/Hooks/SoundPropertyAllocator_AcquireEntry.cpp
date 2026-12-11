#include "Utils/FlightModule.hpp"
#include <RED4ext/Common.hpp>

#include <atomic>

namespace VehicleAudio {
// entity id of the flying vehicle (0: none), set by UpdateTireParameters while its flight is on
std::atomic<uint64_t> flyingVehicle{0};
// the sound properties entry of the flying vehicle's general emitter, and its entity
std::atomic<void *> generalEntry{nullptr};
std::atomic<uint64_t> generalEntity{0};
} // namespace VehicleAudio

// audio::SoundPropertiesEntry *audio::SoundPropertyAllocator::AcquireEntry(uint64 entityId, CName emitter)
// Until 2.5 the hook was on audio::SetSoundParameter(entityId, param, value, emitter, interp) (1874005891), which 2.51
// inlined into its callers as AcquireEntry(entity, emitter) followed by SetParam on the entry. This hook notes which
// entry is the flying vehicle's general emitter; SoundDynamicProperties_SetParam.cpp holds veh_speed at 0 on it.
REGISTER_FLIGHT_HOOK_HASH(void *__fastcall, 3095797848, SoundPropertyAllocator_AcquireEntry, void *aAllocator,
                          uint64_t aEntity, RED4ext::CName aEmitter) {
  auto entry = SoundPropertyAllocator_AcquireEntry_Original(aAllocator, aEntity, aEmitter);
  static const RED4ext::CName general("vehicle_general_emitter");
  if (entry && aEntity != 0 && aEmitter == general && aEntity == VehicleAudio::flyingVehicle.load()) {
    VehicleAudio::generalEntity = aEntity;
    VehicleAudio::generalEntry = entry;
  } else if (entry && entry == VehicleAudio::generalEntry.load()) {
    // the entry now belongs to another entity or emitter
    VehicleAudio::generalEntry = nullptr;
  }
  return entry;
}
