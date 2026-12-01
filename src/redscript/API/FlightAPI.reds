// The script API for other mods (docs/design/mod-api.md). Guard all use of it with
// @if(ModuleExists("LetThereBeFlight.API")). What has been released stays as it is. An addition says which LTBF
// version it came with ("since").
public abstract class FlightAPI {
  // A say in LTBF's summons, and what it does with them (FlightSummonHandler). Register once the player is
  // attached, again after each load: handlers are not saved. Registered twice, a handler is still told once.
  public static func RegisterSummonHandler(handler: ref<FlightSummonHandler>) -> Void {
    let system = FlightSummonSystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.RegisterSummonHandler(handler);
    } else {
      FlightLog.Warn("[FlightAPI] no summon system yet: the summon handler is not registered");
    }
  }

  public static func UnregisterSummonHandler(handler: ref<FlightSummonHandler>) -> Void {
    let system = FlightSummonSystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.UnregisterSummonHandler(handler);
    }
  }
}
