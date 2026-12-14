
#include <Utils/FlightModule.hpp>
#include <FlightController.hpp>
#include <RED4ext/RED4ext.hpp>
#include <RED4ext/Scripting/Natives/vehicleBaseObject.hpp>
#include <RED4ext/Scripting/Natives/Generated/EInputKey.hpp>

using namespace RED4ext;

namespace {
// Whether the gamepad flight toggle is still L3: vehicleFlightPad is a script field of FlightController that Mod
// Settings keeps current (FlightController.reds Initialize registers it)
bool FlightToggleOnLeftThumb(FlightController *fc) {
  static const auto prop = fc->GetType()->GetProperty("vehicleFlightPad");
  if (!prop)
    return true;
  return *prop->GetValuePtr<EInputKey>(fc) == EInputKey::IK_Pad_LeftThumb;
}
} // namespace

// L3 is both the vanilla camera reset and LTBF's flight toggle, so the reset is dropped while the mod is on and the
// toggle is on L3; bound to another button (or cleared), L3 resets the camera again
// void vehicle::BaseObject::UpdateVehicleCameraInput(void)
REGISTER_FLIGHT_HOOK_HASH(void, 501486464, BaseObject_UpdateVehicleCameraInput, vehicle::BaseObject * self) {
  BaseObject_UpdateVehicleCameraInput_Original(self);
  auto fc = FlightController::FlightController::GetInstance();
  if (fc && fc->enabled && FlightToggleOnLeftThumb(fc.GetPtr())) {
    self->input.vehicleCameraReset = 0;
  }
}