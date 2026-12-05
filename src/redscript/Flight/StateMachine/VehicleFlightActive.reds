public class VehicleFlightActiveDecisions extends VehicleFlightTransition {

  public const func ToVehicleFlightDeactivating(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    let ctlr = FlightController.GetInstance();
    return this.IsFlightToggleRequested(scriptInterface) || (IsDefined(ctlr) && ctlr.autopilotRequestsFlightOff);
  }

  public const func ToVehicleFlightDisabled(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    let stopFlight = stateContext.GetTemporaryBoolParameter(n"stopVehicleFlight");
    if stopFlight.valid {
      return stopFlight.value;
    }
    return false;
  }
}

public class VehicleFlightActiveEvents extends VehicleFlightEventsTransition {

  protected func OnDetach(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Void {
    if this.IsInFlight() {
      // V got out of a flying car, unless this is remote control ending: V is on foot all along then
      let flight = (scriptInterface.owner as VehicleObject).GetFlightComponent();
      if !IsDefined(flight) || !flight.endingRemoteControl {
        FlightController.GetInstance().GetBlackboard().SetBool(GetAllBlackboardDefs().VehicleFlight.ExitedWhileActive, true, true);
      }
      this.SetIsInFlight(false);
    }
  }

  protected func OnEnter(stateContext: ref<StateContext>, scriptInterface: ref<StateGameScriptInterface>) -> Void {
    super.OnEnter(stateContext, scriptInterface);
    this.SetIsInFlight(true);
  }

  protected func OnExit(stateContext: ref<StateContext>, scriptInterface: ref<StateGameScriptInterface>) -> Void {
    this.SetIsInFlight(false);
  }
  
  public final func OnUpdate(timeDelta: Float, stateContext: ref<StateContext>, scriptInterface: ref<StateGameScriptInterface>) -> Void {
    // by remote control the camera key is vanilla's remote camera (VehicleRemoteControlFlightContextEvents)
    let vehicle = scriptInterface.owner as VehicleObject;
    if !FlightController.GetInstance().showOptions && !(IsDefined(vehicle) && vehicle.IsVehicleRemoteControlled()) {
      this.HandleFlightCameraInput(scriptInterface);
    }
  }

}
