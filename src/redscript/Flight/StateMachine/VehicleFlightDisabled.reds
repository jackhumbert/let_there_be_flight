public class VehicleFlightDisabledDecisions extends VehicleFlightTransition {
  
  public const func ToVehicleFlightEnabled(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    return this.IsFlightUsable(scriptInterface);
      // let fc = scriptInterface.owner.FindComponentByName(n"flightComponent") as FlightComponent;
      // if (scriptInterface.IsActionJustTapped(n"Flight_Toggle") || (IsDefined(fs().playerComponent) && fs().playerComponent.active)) &&
      //     GameInstance.GetQuestsSystem(scriptInterface.GetGame()).GetFact(n"map_blocked") == 0 &&
      //     Equals(this.GetCurrentTier(stateContext), GameplayTier.Tier1_FullGameplay) {
  }

  public const func EnterCondition(const stateContext: ref<StateContext>, const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    return !this.IsFlightUsable(scriptInterface);
  }

  // V may start a flight, or is in a car that is flying already: one that is not allowed (any more) still needs
  // the toggle, to switch it off.
  private final const func IsFlightUsable(const scriptInterface: ref<StateGameScriptInterface>) -> Bool {
    return FlightAPI.IsFlying(scriptInterface.owner as VehicleObject)
      || this.IsPlayerAllowedToEnterFlight(scriptInterface) && this.CanVehicleEnterFlight(scriptInterface);
  }

}

public class VehicleFlightDisabledEvents extends VehicleFlightEventsTransition {

}