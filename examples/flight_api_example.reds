// An example mod that uses all of LTBF's script API (docs/design/mod-api.md). It goes in r6/scripts/<your mod>/.
//
// Everything that names something of the API's is under the same @if, so it compiles without LTBF too. With it, it logs
// flights, keeps bikes from flying, and locks flight until V has been out of combat. ctest checks that it uses every
// FlightAPI function and every call of its classes, and compiles it with and without LTBF
// (tools/maintenance/check_api.py).

@if(ModuleExists("LetThereBeFlight.API"))
public class ExampleFlightListener extends FlightListener {
  public func OnFlightStarted(vehicle: wref<VehicleObject>) -> Void {
    let how = FlightAPI.IsAutopilot(vehicle) ? "on the Autopilot" : "in " + FlightAPI.GetMode(vehicle);
    FTLog("[Example] flight started " + how + " at " + FloatToString(FlightAPI.GetSpeed(vehicle)) + " m/s");
  }

  public func OnFlightEnded(vehicle: wref<VehicleObject>, reason: FlightEndReason) -> Void {
    // a despawned car can be gone after this call: use it here, do not keep it
    if NotEquals(reason, FlightEndReason.Despawned) {
      FTLog("[Example] flight ended, reason " + ToString(EnumInt(reason)));
    }
  }

  public func OnFlightModeChanged(vehicle: wref<VehicleObject>, mode: String) -> Void {
    FTLog("[Example] flight mode: " + mode + (FlightAPI.IsFlying(vehicle) ? "" : ", not flying any more"));
  }
}

@if(ModuleExists("LetThereBeFlight.API"))
public class ExampleFlightPermission extends FlightPermission {
  // Only an answer, and quick: it can be asked every frame. vehicle is null before a summoned car is spawned, so a
  // mod that can goes by the record.
  public func CanFly(record: TweakDBID, vehicle: wref<VehicleObject>) -> Bool {
    return !IsDefined(vehicle as BikeObject);
  }
}

@if(ModuleExists("LetThereBeFlight.API"))
public class ExampleSummonHandler extends FlightSummonHandler {
  // True only for summons this mod makes itself: LTBF then leaves them alone.
  public func IsSummonHandledElsewhere(record: TweakDBID) -> Bool {
    return false;
  }

  public func OnSummonTaken(record: TweakDBID, toPad: Bool) -> Void {
    FTLog("[Example] LTBF flies a summoned car " + (toPad ? "to a landing pad" : "to V"));
  }

  public func OnSummonFlying(vehicle: wref<VehicleObject>, toPad: Bool) -> Void {
    FTLog("[Example] it is on its way");
  }

  public func OnSummonEnded(record: TweakDBID, landed: Bool) -> Void {
    FTLog(landed ? "[Example] it landed" : "[Example] it did not land");
  }
}

// Nothing registered is saved: register once the player is attached, after each load.
@if(ModuleExists("LetThereBeFlight.API"))
public class ExampleFlightSystem extends ScriptableSystem {
  private let listener: ref<ExampleFlightListener>;
  private let permission: ref<ExampleFlightPermission>;
  private let summons: ref<ExampleSummonHandler>;

  private func OnPlayerAttach(request: ref<PlayerAttachRequest>) -> Void {
    this.listener = new ExampleFlightListener();
    this.permission = new ExampleFlightPermission();
    this.summons = new ExampleSummonHandler();
    FlightAPI.RegisterListener(this.listener);
    FlightAPI.RegisterPermission(this.permission);
    FlightAPI.RegisterSummonHandler(this.summons);
  }

  // Only for a mod that stops using them before the session ends.
  public func Stop() -> Void {
    FlightAPI.UnregisterListener(this.listener);
    FlightAPI.UnregisterPermission(this.permission);
    FlightAPI.UnregisterSummonHandler(this.summons);
    FlightAPI.RemoveLock(n"ExampleMod");
  }

  // A lock of this mod's own, by its own name: it stays on until this mod removes it, whatever other mods do.
  public func SetCombat(inCombat: Bool) -> Void {
    if inCombat {
      FlightAPI.AddLock(n"ExampleMod");
    } else {
      FlightAPI.RemoveLock(n"ExampleMod");
    }
    FTLog("[Example] flight is " + (FlightAPI.IsLocked() ? "locked" : "not locked"));
  }

  // The compass heading of V's flying car, from the blackboard: Yaw is counterclockwise from north.
  public func GetHeading() -> Float {
    let defs = GetAllBlackboardDefs().VehicleFlight;
    let yaw = GameInstance.GetBlackboardSystem(this.GetGameInstance()).Get(defs).GetFloat(defs.Yaw);
    return yaw > 0.0 ? 360.0 - yaw : -yaw;
  }
}
