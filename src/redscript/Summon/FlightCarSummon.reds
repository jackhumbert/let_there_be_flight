// The VehicleSystem's own record spawn (game::VehicleSystem::RequestNewVehicle), called by
// FlightSummonSystem (docs/design/vehicle-summon.md) and run from C++ (src/red4ext/Summon/
// FlightCarSummon.cpp): the vehicle the record stands for is created at the given transform.
// The id is the vehicle record itself; the spawned entity's id comes back through
// LastSpawnEntity once the game materializes it - the summon machine's tick reads that.
public native class FlightCarSummon extends IScriptable {
  public native static func SpawnVehicleAt(record: TweakDBID, x: Float, y: Float, z: Float, yaw: Float) -> Bool;
  public native static func LastSpawnEntity() -> EntityID;
  // V's car the loaded save brought back, the one V was last in; empty when there is none.
  public native static func LoadedCar() -> EntityID;
  // The Autopilot's mode and Land at Destination both on in Mod Settings: it can take a summoned vehicle and
  // put it down. Asked before a spawn.
  public native static func AutopilotLands() -> Bool;
  // Whether the flight flags let V fly this vehicle record (VehicleObject.CanEnterFlight without the car); with
  // whitelistOnly its canEnterFlight has to be true too. In C++ since script's TweakDB natives can crash in a summon.
  public native static func RecordCanFly(record: TweakDBID, whitelistOnly: Bool) -> Bool;
  // A record that cannot be V's active vehicle: a service the game runs (the Delamain taxi), handed back on landing.
  public native static func IsServiceVehicle(record: TweakDBID) -> Bool;
  // The script calls so far that asked the garage for a car, -1 when they cannot be counted. Unchanged over
  // vanilla's summon: another mod's wrap kept it from running.
  public native static func GarageSpawnCalls() -> Int32;
}