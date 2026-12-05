// Flying a car with vanilla's remote control quickhack. Vanilla's remote control context
// (VehicleRemoteControlDrive) has only the ground driving actions, so a flying car got Accelerate and
// Decelerate and nothing else. This state takes its place while the car flies: the flight actions plus
// vanilla's remote control keys (camera, exit), with vanilla's events (hints, the save lock).
// The flight state comes from the player's VehicleFlight machine, which runs on the remote car too
// (FlightComponent.OnPlayerRemoteControl).

public func IsPlayerFlightActive() -> Bool {
  let ctlr = FlightController.GetInstance();
  return IsDefined(ctlr) && ctlr.GetBlackboard().GetBool(GetAllBlackboardDefs().VehicleFlight.IsActive);
}

public class VehicleRemoteControlFlightContextDecisions extends VehicleRemoteControlDriverContextDecisions {

  // Vanilla's (VehicleGameplayContextDecisions) turns the enter condition off while V is not in a vehicle, which V
  // is not by remote control: EnterCondition below decides alone.
  protected func OnAttach(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) {
    this.EnableOnEnterCondition(true);
  }

  protected cb func OnVehicleStateChanged(value: Int32) {
    this.EnableOnEnterCondition(true);
  }

  protected const func EnterCondition(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    return this.IsVehicleRemoteControlled(scriptInterface) && IsPlayerFlightActive();
  }

  // flight switched off: back to vanilla's remote driving
  protected const func ToVehicleRemoteControlDriverContext(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    return this.IsVehicleRemoteControlled(scriptInterface) && !IsPlayerFlightActive();
  }
}

public class VehicleRemoteControlFlightContextEvents extends VehicleRemoteControlDriverContextEvents {

  protected func OnEnter(stateContext: ref<StateContext>, scriptInterface: ref<StateGameScriptInterface>) {
    // (vanilla's OnEnter logs the state change: Extensions/OnEnter.reds)
    super.OnEnter(stateContext, scriptInterface);
    // vanilla's OnEnter clears every hint: the flight ones go back up
    FlightController.GetInstance().RefreshInputHints();
  }
}

// From vanilla's states into this one while the remote car flies.

@addMethod(BaseContextDecisions)
protected const func ToVehicleRemoteControlFlightContext(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
  return this.IsVehicleRemoteControlled(scriptInterface) && IsPlayerFlightActive();
}

@wrapMethod(BaseContextDecisions)
protected const func ToVehicleRemoteControlDriverContext(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
  return wrappedMethod(stateContext, scriptInterface) && !IsPlayerFlightActive();
}

@addMethod(VehicleRemoteControlDriverContextDecisions)
protected const func ToVehicleRemoteControlFlightContext(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
  return this.IsVehicleRemoteControlled(scriptInterface) && IsPlayerFlightActive();
}
