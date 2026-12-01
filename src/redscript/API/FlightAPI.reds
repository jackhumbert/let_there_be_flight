// The script API for other mods (docs/design/mod-api.md). Guard all use of it with
// @if(ModuleExists("LetThereBeFlight.API")). What has been released stays as it is. An addition says which LTBF
// version it came with ("since").
public abstract class FlightAPI {
  // The state of any car, with V in it or not. Each is safe to call for a car that is null or that LTBF is not on.

  // Flight is on in the car.
  public static func IsFlying(vehicle: wref<VehicleObject>) -> Bool {
    if !IsDefined(vehicle) {
      return false;
    }
    let component = vehicle.GetFlightComponent();
    return IsDefined(component) && component.active;
  }

  // Flying, with the Autopilot: V's, or a summoned car's on its way.
  public static func IsAutopilot(vehicle: wref<VehicleObject>) -> Bool {
    return FlightAPI.IsFlying(vehicle) && IsDefined(vehicle.GetFlightComponent().GetFlightMode() as FlightModeAutopilot);
  }

  // The flight mode's English name ("Standard", "Autopilot"), the same in every language; "" when not flying.
  public static func GetMode(vehicle: wref<VehicleObject>) -> String {
    if !FlightAPI.IsFlying(vehicle) {
      return "";
    }
    let mode = vehicle.GetFlightComponent().GetFlightMode();
    return IsDefined(mode) ? mode.GetDescription() : "";
  }

  // The car's speed in any direction, up and down too, in m/s; flying or not.
  public static func GetSpeed(vehicle: wref<VehicleObject>) -> Float {
    return IsDefined(vehicle) ? Vector4.Length(vehicle.GetLinearVelocity()) : 0.0;
  }

  // Told of flights as they start, end and change mode (FlightListener). Register once the player is attached,
  // again after each load: listeners are not saved. Registered twice, a listener is still told once.
  public static func RegisterListener(listener: ref<FlightListener>) -> Void {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.RegisterListener(listener);
    } else {
      FlightLog.Warn("[FlightAPI] no API system yet: the listener is not registered");
    }
  }

  // Not called again after this, even for what is being told when it is called.
  public static func UnregisterListener(listener: ref<FlightListener>) -> Void {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.UnregisterListener(listener);
    }
  }

  // A say in which cars may start a flight (FlightPermission): V's flight and its hint, auto activation, the
  // flight quickhacks and flying summons. One refusal is enough, and none ends a flight under way. Register once
  // the player is attached, again after each load: permissions are not saved.
  public static func RegisterPermission(permission: ref<FlightPermission>) -> Void {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.RegisterPermission(permission);
    } else {
      FlightLog.Warn("[FlightAPI] no API system yet: the permission is not registered");
    }
  }

  public static func UnregisterPermission(permission: ref<FlightPermission>) -> Void {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.UnregisterPermission(permission);
    }
  }

  // Keeps V from starting a flight, in any car (the toggle, its hint and auto activation), until every lock is
  // removed. id names the lock, so use one of your mod's own: adding it again changes nothing, and RemoveLock only
  // removes that one. A flight under way goes on. Quickhacks and summons are not V starting a flight, and go on too.
  // Locks are not saved: a load starts with none.
  public static func AddLock(id: CName) -> Void {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.AddLock(id);
    } else {
      FlightLog.Warn("[FlightAPI] no API system yet: the lock is not added");
    }
  }

  public static func RemoveLock(id: CName) -> Void {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    if IsDefined(system) {
      system.RemoveLock(id);
    }
  }

  // Whether any mod's lock is on. VehicleBlockFlight, the status effect, is apart from these.
  public static func IsLocked() -> Bool {
    let system = FlightAPISystem.GetInstance(GetGameInstance());
    return IsDefined(system) && system.IsLocked();
  }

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
