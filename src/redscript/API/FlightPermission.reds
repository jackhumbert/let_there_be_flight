// Other mods' say in which cars may start a flight (docs/design/mod-api.md): FlightAPI.RegisterPermission.
// Extend this, and register an instance once the player is attached (again after each load). It can only refuse:
// true never allows a car that Flight Availability, a flight flag or its configuration refuses.
public abstract class FlightPermission extends IScriptable {
  // False refuses. vehicle is null when LTBF asks before it spawns a summoned car, so go by the record where you can.
  // Only an answer: no side effects, and quick, as it can be asked every frame. Asked when a flight starts, never to
  // end one. If it asks LTBF about flight itself (IsFlightAvailable), that answer leaves permissions out.
  public func CanFly(record: TweakDBID, vehicle: wref<VehicleObject>) -> Bool {
    return true;
  }
}

// The hints after a lock was added or removed, out of the call that did it: they read TweakDB, which can crash in some
// callers (docs/design/vehicle-summon.md section 3).
public class FlightHintsCallback extends DelayCallback {
  public let system: wref<FlightAPISystem>;

  public func Call() -> Void {
    if IsDefined(this.system) {
      this.system.RefreshHints();
    }
  }
}
