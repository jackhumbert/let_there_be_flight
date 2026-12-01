// An example mod that uses all of LTBF's script API (docs/modding.md). It goes in r6/scripts/<your mod>/.
//
// Everything that names something of the API's is under the same @if, so it compiles without LTBF too. With it, it shows
// messages about flights and summons, keeps bikes from flying, and keeps V from starting a flight in combat. Take what
// you need, and give the classes and functions names of your own: no other mod can have the same ones.

@if(ModuleExists("LetThereBeFlight.API"))
public func ExampleFlight_Show(text: String) -> Void {
  let player = GetPlayer(GetGameInstance());
  if IsDefined(player) {
    player.SetWarningMessage(text);
  }
}

@if(ModuleExists("LetThereBeFlight.API"))
public class ExampleFlightListener extends FlightListener {
  public func OnFlightStarted(vehicle: wref<VehicleObject>) -> Void {
    let how = FlightAPI.IsAutopilot(vehicle) ? "on the Autopilot" : "in " + FlightAPI.GetMode(vehicle);
    ExampleFlight_Show("Example: flight started " + how + " at " + FloatToString(FlightAPI.GetSpeed(vehicle)) + " m/s");
  }

  public func OnFlightEnded(vehicle: wref<VehicleObject>, reason: FlightEndReason) -> Void {
    // a despawned car can be gone after this call: use it here, do not keep it
    if NotEquals(reason, FlightEndReason.Despawned) {
      ExampleFlight_Show("Example: flight ended, reason " + ToString(EnumInt(reason)));
    }
  }

  public func OnFlightModeChanged(vehicle: wref<VehicleObject>, mode: String) -> Void {
    ExampleFlight_Show("Example: flight mode: " + mode + (FlightAPI.IsFlying(vehicle) ? "" : ", not flying any more"));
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
    ExampleFlight_Show("Example: LTBF flies a summoned car " + (toPad ? "to a landing pad" : "to V"));
  }

  public func OnSummonFlying(vehicle: wref<VehicleObject>, toPad: Bool) -> Void {
    ExampleFlight_Show("Example: it is on its way");
  }

  public func OnSummonEnded(record: TweakDBID, landed: Bool) -> Void {
    ExampleFlight_Show(landed ? "Example: it landed" : "Example: it did not land");
  }
}

// Nothing registered is saved: register once the player is attached, after each load. The player can attach more than
// once in a session (as another character), so what was registered before goes first.
@if(ModuleExists("LetThereBeFlight.API"))
public class ExampleFlightSystem extends ScriptableSystem {
  private let listener: ref<ExampleFlightListener>;
  private let permission: ref<ExampleFlightPermission>;
  private let summons: ref<ExampleSummonHandler>;
  private let psm: wref<IBlackboard>;
  private let combatCallback: ref<CallbackHandle>;

  private func OnPlayerAttach(request: ref<PlayerAttachRequest>) -> Void {
    this.Stop();
    this.listener = new ExampleFlightListener();
    this.permission = new ExampleFlightPermission();
    this.summons = new ExampleSummonHandler();
    FlightAPI.RegisterListener(this.listener);
    FlightAPI.RegisterPermission(this.permission);
    FlightAPI.RegisterSummonHandler(this.summons);

    // V's combat state, as the game's own systems follow it, and what it is now
    let player = request.owner as PlayerPuppet;
    if IsDefined(player) {
      let combat = GetAllBlackboardDefs().PlayerStateMachine.Combat;
      this.psm = player.GetPlayerStateMachineBlackboard();
      this.combatCallback = this.psm.RegisterListenerInt(combat, this, n"OnCombatChanged");
      this.OnCombatChanged(this.psm.GetInt(combat));
    }
  }

  // Also for a mod that stops using them before the session ends.
  public func Stop() -> Void {
    FlightAPI.UnregisterListener(this.listener);
    FlightAPI.UnregisterPermission(this.permission);
    FlightAPI.UnregisterSummonHandler(this.summons);
    FlightAPI.RemoveLock(n"ExampleMod");
    if IsDefined(this.psm) && IsDefined(this.combatCallback) {
      this.psm.UnregisterListenerInt(GetAllBlackboardDefs().PlayerStateMachine.Combat, this.combatCallback);
    }
  }

  // A lock of this mod's own, by its own name: it stays on until this mod removes it, whatever other mods do. It only
  // keeps V from starting a flight: one under way goes on.
  protected cb func OnCombatChanged(state: Int32) -> Bool {
    if state == EnumInt(gamePSMCombat.InCombat) {
      FlightAPI.AddLock(n"ExampleMod");
      ExampleFlight_Show("No takeoff in combat");
    } else {
      FlightAPI.RemoveLock(n"ExampleMod");
      if FlightAPI.IsLocked() {
        ExampleFlight_Show("Another mod still locks flight");
      }
    }
  }

  // The compass heading of V's flying car, from the blackboard: Yaw is counterclockwise from north.
  public func GetHeading() -> Float {
    let defs = GetAllBlackboardDefs().VehicleFlight;
    let yaw = GameInstance.GetBlackboardSystem(this.GetGameInstance()).Get(defs).GetFloat(defs.Yaw);
    return yaw > 0.0 ? 360.0 - yaw : -yaw;
  }

  // The flight route to what is tracked, for a mod that draws it. Call it now and then, and draw again when the
  // revision changes; the line's start moves with the car in between.
  public func DescribeRoute() -> String {
    if !FlightAPI.HasRoute() {
      return "no route";
    }
    let points = FlightAPI.GetRoute();
    return (FlightAPI.IsAutopilotRoute() ? "the Autopilot's route " : "a route to fly by hand ")
      + ToString(FlightAPI.GetRouteRevision()) + ": " + ToString(ArraySize(points))
      + " points, " + FloatToString(FlightAPI.GetDistanceToRoute()) + " m from the car";
  }
}
