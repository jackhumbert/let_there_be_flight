# Making mods that work with Let There Be Flight

LTBF has a script API. With it, a redscript mod can:

- [react when a flight starts, ends or changes mode](#react-to-flights)
- [keep some vehicles from flying](#keep-some-vehicles-from-flying)
- [keep V from starting a flight for a while](#lock-flight-for-a-while)
- [read a vehicle's flight mode, speed and heading](#read-speed-and-heading)
- [make its own summons, or follow LTBF's](#handle-summons)
- [draw the flight route](#draw-the-flight-route)

[`examples/flight_api_example.reds`](https://github.com/jackhumbert/let_there_be_flight/blob/main/examples/flight_api_example.reds)
is one mod that uses all of it. To change how a vehicle flies, see [Vehicle authors](#vehicle-authors).

**Version:** the API is in LTBF 0.4.17 and later.

## Quick start

Put this in `r6/scripts/MyMod/MyMod.reds`. It shows a message on screen when a flight starts.

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public class MyFlightListener extends FlightListener {
  public func OnFlightStarted(vehicle: wref<VehicleObject>) -> Void {
    GetPlayer(GetGameInstance()).SetWarningMessage("Flying: " + FlightAPI.GetMode(vehicle));
  }
}

@if(ModuleExists("LetThereBeFlight.API"))
public class MyFlightSystem extends ScriptableSystem {
  private let listener: ref<MyFlightListener>;

  private func OnPlayerAttach(request: ref<PlayerAttachRequest>) -> Void {
    if !IsDefined(this.listener) {
      this.listener = new MyFlightListener();
    }
    FlightAPI.RegisterListener(this.listener);
  }
}
```

Four rules go for all of the API:

1. **Put the `@if` on everything that uses it:** each class, and each function outside a class. Your mod then compiles
   without LTBF, and with an LTBF from before the API. The name is matched exactly, upper and lower case too. No
   import is needed. If other code of yours calls such a function, give it a second version for when the API is not
   there, under `@if(!ModuleExists("LetThereBeFlight.API"))`.
2. **Register when the player attaches**, as above. Nothing you register is saved, so this does it again after each
   load. Keep the object in a field, and make it only once: the player can attach more than once in a session.
   Registering the same object twice does nothing.
3. **Extend LTBF's classes, do not wrap them.** Redscript cannot wrap a method of a class another mod's scripts add.
   Leave out the calls you do not need.
4. **Use only what is on this page.** LTBF's other classes and functions can change in any version. Give your own
   classes names no other mod has.

## Recipes

Each one compiles as it is. Where one says to register a class, do it in a system, as in the quick start, with the
function it names.

### React to flights

Register with `FlightAPI.RegisterListener`. This one tells a landing by the Autopilot from V switching flight off:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public class MyLandingListener extends FlightListener {
  public func OnFlightEnded(vehicle: wref<VehicleObject>, reason: FlightEndReason) -> Void {
    switch reason {
      case FlightEndReason.AutopilotLanded:
        GetPlayer(GetGameInstance()).SetWarningMessage("The Autopilot has landed");
        break;
      case FlightEndReason.Player:
        GetPlayer(GetGameInstance()).SetWarningMessage("Flight is off");
        break;
      default:
        break;
    }
  }
}
```

A listener is told about every vehicle, with V in it or not. To react only to V's:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public class MyOwnCarListener extends FlightListener {
  public func OnFlightModeChanged(vehicle: wref<VehicleObject>, mode: String) -> Void {
    let player = GetPlayer(GetGameInstance());
    if Equals(GetMountedVehicle(player), vehicle) {
      player.SetWarningMessage("Flight mode: " + mode);
    }
  }
}
```

### Keep some vehicles from flying

Register with `FlightAPI.RegisterPermission`. This one refuses one vehicle, summoned or not:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public class MyNoTurbo extends FlightPermission {
  public func CanFly(record: TweakDBID, vehicle: wref<VehicleObject>) -> Bool {
    return NotEquals(record, t"Vehicle.v_sport1_quadra_turbo_player");
  }
}
```

Go by `record` where you can: `vehicle` is null when LTBF asks before it spawns a summoned vehicle.

If your list of vehicles never changes, you need no script:
[Restricting flight to certain vehicles](https://github.com/jackhumbert/let_there_be_flight#restricting-flight-to-certain-vehicles)
in the readme has the flags.

### Lock flight for a while

For a mission, a cutscene or an empty tank. There is nothing to register:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public func MyMod_SetMission(active: Bool) -> Void {
  if active {
    FlightAPI.AddLock(n"MyMod.Mission");
  } else {
    FlightAPI.RemoveLock(n"MyMod.Mission");
  }
}

@if(!ModuleExists("LetThereBeFlight.API"))
public func MyMod_SetMission(active: Bool) -> Void {}
```

A lock does not end a flight that is under way. Locks are not saved: after a load, once the player is attached, add
yours again if it is still needed. The example mod has a lock that is on while V is in combat.

Use a lock, not the `GameplayRestriction.VehicleBlockFlight` status effect. That still works, but all mods share it,
so one mod that removes it removes it for all.

### Read speed and heading

`FlightAPI` answers for any vehicle. The `VehicleFlight` blackboard has the angles of V's, so this is for the vehicle
V flies:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public func MyMod_Describe(vehicle: wref<VehicleObject>) -> String {
  if !FlightAPI.IsFlying(vehicle) {
    return "not flying";
  }
  let defs = GetAllBlackboardDefs().VehicleFlight;
  let yaw = GameInstance.GetBlackboardSystem(GetGameInstance()).Get(defs).GetFloat(defs.Yaw);
  let heading = yaw > 0.0 ? 360.0 - yaw : -yaw;
  return FlightAPI.GetMode(vehicle) + ", " + FloatToString(FlightAPI.GetSpeed(vehicle) * 3.6) + " km/h, heading "
    + FloatToString(heading);
}
```

### Handle summons

Register with `FlightAPI.RegisterSummonHandler`. Answer true for the summons your mod makes itself, and LTBF leaves
them alone:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public class MySummonHandler extends FlightSummonHandler {
  public let mine: TweakDBID;   // what your mod is summoning now

  public func IsSummonHandledElsewhere(record: TweakDBID) -> Bool {
    return TDBID.IsValid(this.mine) && Equals(record, this.mine);
  }

  public func OnSummonEnded(record: TweakDBID, landed: Bool) -> Void {
    if !landed {
      GetPlayer(GetGameInstance()).SetWarningMessage("The vehicle did not make it");
    }
  }
}
```

### Draw the flight route

While V flies with something tracked, LTBF has a flight route to it. There is nothing to register, so ask for it as
often as you draw:

```swift
@if(ModuleExists("LetThereBeFlight.API"))
public class MyRoute {
  private let revision: Int32;

  // World positions from V's vehicle to the destination. Empty when there is no flight route: draw the game's own.
  public func GetPoints() -> array<Vector4> {
    return FlightAPI.GetRoute();
  }

  // True when the route has been replaced since this was last called.
  public func IsReplaced() -> Bool {
    let now = FlightAPI.GetRouteRevision();
    let replaced = now != this.revision;
    this.revision = now;
    return replaced;
  }
}
```

The start of the route moves with the vehicle. That does not change the revision.

## Reference

### Vehicle state

For any vehicle, with V in it or not.

| `FlightAPI` | Returns |
|---|---|
| `IsFlying(vehicle) -> Bool` | flight is on. False for null |
| `IsAutopilot(vehicle) -> Bool` | it flies with the Autopilot: V's, or a summoned vehicle's on its way |
| `GetMode(vehicle) -> String` | the flight mode's English name in every language, such as `Standard` or `Autopilot`, or `""` when not flying. Another mod's mode has its own name |
| `GetSpeed(vehicle) -> Float` | m/s in any direction, up and down too, flying or not. 0 for null |

### The `VehicleFlight` blackboard

`GetAllBlackboardDefs().VehicleFlight`, for V's vehicle, written each frame it flies. The last values stay after a
flight, so check `IsFlying` too. All are `Float`.

| Field | Value |
|---|---|
| `Yaw` | degrees, -180 to 180, as the game's `GetWorldYaw`: 0 is north (+Y) and it grows counterclockwise, so 90 is west, -90 is east, and a left turn makes it larger |
| `Speed` | m/s, as `GetSpeed` |
| `Pitch` | degrees, the nose above the horizon |
| `Roll` | degrees |

### Listeners

`FlightAPI.RegisterListener(listener)` and `FlightAPI.UnregisterListener(listener)`, with a class that extends
`FlightListener`:

| Call | When |
|---|---|
| `OnFlightStarted(vehicle)` | flight is on. `GetMode` has the mode it starts in, which is not told as a change |
| `OnFlightEnded(vehicle, reason)` | flight is off. V getting out of a vehicle that stays up does not end its flight |
| `OnFlightModeChanged(vehicle, mode)` | the mode changed in flight. `mode` is as from `GetMode` |

| `FlightEndReason` | Why |
|---|---|
| `Player` | V switched it off |
| `AutopilotLanded` | V's Autopilot flight landed |
| `Quickhack` | a quickhack |
| `Destroyed` | the vehicle was destroyed |
| `Despawned` | the vehicle is being removed. It can be gone after the call, so do not keep it |
| `Summon` | LTBF's summon ended it, landed or given up. `OnSummonEnded` says which |
| `Other` | anything else, such as another mod. Later versions can add reasons: treat one you do not know like this |

- Each start and end is told once, in the order they happened, and the same for every listener. A landing by hand is
  not detected.
- Calls come at once, except for what a listener causes in its own call, such as by switching flight. That is told
  after the call. So `IsFlying` and `GetMode` can already say something newer than the call you are in, and a vehicle
  that a listener removed can be gone.
- A listener registered during a flight can hear its end without its start. A load ends flights without a call.
- After `UnregisterListener`, a listener is not called again.

### Permissions

`FlightAPI.RegisterPermission(permission)` and `FlightAPI.UnregisterPermission(permission)`, with a class that extends
`FlightPermission`:

| Call | Answer |
|---|---|
| `CanFly(record, vehicle) -> Bool` | false keeps this vehicle from starting a flight |

- **It can only refuse**, and one refusal is enough. True does not allow a vehicle that the player's Flight
  Availability setting, a flight flag or its configuration's `CanActivate` refuses.
- **It counts for** V's flight key and its hint, automatic takeoff, the flight quickhacks, and LTBF's flying summons.
- **It never ends a flight.** One under way goes on, V can switch it off (also after getting into a vehicle that is
  already flying), and the Flight Disable quickhack still works.
- **Summons:** LTBF can ask before it spawns the vehicle, with `vehicle` null. After a refusal then, the summon is left
  to the game. A vehicle LTBF flew in is not asked about again when it is summoned again.
- **Only answer:** change nothing in the call, and be quick, since it can be asked every frame. If you ask LTBF in turn
  (`IsFlightAvailable`), that answer leaves permissions out.
- A hint on screen can be behind a changed answer until the game next refreshes it.

### Locks

| `FlightAPI` | What it does |
|---|---|
| `AddLock(id: CName)` | keeps V from starting a flight in any vehicle. Adding the same id again changes nothing |
| `RemoveLock(id: CName)` | removes that lock, and no other |
| `IsLocked() -> Bool` | whether any mod's lock is on |

- Use an id of your own. Flight stays locked until every lock is removed.
- A lock counts for the flight key, its hint and automatic takeoff. Quickhacks and summons still work, a flight under
  way goes on, and V can switch it off.
- `IsLocked` does not know about the `VehicleBlockFlight` status effect.

### Summon handlers

`FlightAPI.RegisterSummonHandler(handler)` and `FlightAPI.UnregisterSummonHandler(handler)`, with a class that extends
`FlightSummonHandler`:

| Call | When |
|---|---|
| `IsSummonHandledElsewhere(record) -> Bool` | LTBF asks whether this summon is your mod's own. One true from any mod is enough |
| `OnSummonTaken(record, toPad)` | LTBF flies this summon, to a landing pad or (`toPad` false) next to V. The vehicle may still have to be spawned |
| `OnSummonFlying(vehicle, toPad)` | the Autopilot is on in the vehicle |
| `OnSummonEnded(record, landed)` | it is over. `landed` is true only after a completed landing. It is false when no vehicle came, there was no room or no route, flight was switched off, or the vehicle was destroyed or left hovering |

- **`IsSummonHandledElsewhere`** is asked more than once for a summon, so change nothing in it. Answer true only for
  your own summons, and go on until that summon is over. A summon flight LTBF has already started goes on.
- **The other calls** come at most once each for a summon, in that order. A summon can end without `OnSummonFlying`.
  There are none for a summon left to the game or to another mod, or when the vehicle is already next to V or flying
  in. A load during a flight ends it without a call.
- Do not summon from any of these.

### The flight route

For V's vehicle.

| `FlightAPI` | Returns |
|---|---|
| `HasRoute() -> Bool` | it is flying, something is tracked, and there is a route to it |
| `IsAutopilotRoute() -> Bool` | the Autopilot is on and this is its route. False when the route was planned for flying by hand, or there is none |
| `GetRoute() -> array<Vector4>` | world positions in metres, about 5 m apart, from the point on the route nearest the vehicle to the destination. Empty without a route. The end can be above the ground |
| `GetRouteRevision() -> Int32` | changes when the route is replaced, not as the vehicle moves along it |
| `GetDistanceToRoute() -> Float` | metres from the vehicle to the route. 0 without one |

## Versions

- **What has been released stays.** Nothing on this page is renamed or removed once it is out, and what it does stays
  the same. A mod that works with one LTBF goes on working with later ones, with nothing to update.
- **Additions** say which version they came with ("since ..."). If you use one, ask for that LTBF version or later:
  with an older one that has the API, the `@if` is true, and your mod's scripts do not compile.
- `GetVersion()` and `GetVersionString()`, in the module `LetThereBeFlight`, are for logs and messages. They cannot be
  used in an `@if`.

## Vehicle authors

These are outside the script API and its promise:

- **Which vehicles may fly:** the `canEnterFlight` and `flightDisabled` flags
  ([Restricting flight to certain vehicles](https://github.com/jackhumbert/let_there_be_flight#restricting-flight-to-certain-vehicles)).
- **How one vehicle flies, and its thrusters:**
  [per-vehicle configuration classes](https://github.com/jackhumbert/let_there_be_flight#per-vehicle-configuration-classes).
