# The script API for other mods

What other mods can call, and can rely on staying as it is. `FlightAPI`
(`src/redscript/API/FlightAPI.reds`) is the way in: LTBF's other classes can change in any version.
`FlightGuidance` (`guidance.md`) is older than it and has its own test.

## The test

```swift
@if(ModuleExists("LetThereBeFlight.API"))
```

- It goes on everything that uses the API's classes, so that a mod compiles without LTBF and with one from
  before the API. Those have the `LetThereBeFlight` module too, so a test for that alone is not enough.
- The name is matched exactly, upper and lower case too.
- No import is needed. The classes are in `packed.reds`, outside any module; the module is in a file of its
  own (`src/redscript_modules/api.reds`, shipped as `api.reds`), since a file is one module. It can be empty.

`examples/flight_api_example.reds` is an example mod that uses all of it.

## What keeps it so

`ctest` runs `tools/maintenance/check_api.py` (the test `script_api`), in CI too. It reads the source, and fails when a
declaration in `tools/maintenance/script_api.txt` is gone or changed: the API's, and the other names published mods
use (`fs()`, `GetFlightComponent().active`, `LTBF_ResizeHudEntry` and more). An API declaration not in the list
fails too, so add one there in the same change. It compares names, parameters, results and enum values, not what
a function does. The example has to use every function and call. Where the game's `final.redscripts` is, the test also
compiles the example with LTBF and without: CI does not have that file.

## How it grows

- **What has been released stays:** nothing in it is renamed or removed, and what it does stays the same. A mod
  that works with one LTBF goes on working with later ones, with nothing to change. Something that has to
  work differently is a new function, and the old one goes on working.
- **Additions** go in the same classes, under the same module, with the LTBF version they came with ("since
  0.4.18") in their comment and here. A mod that uses one asks for that version of LTBF: with an older one that has
  the API, the test is true and the mod's scripts do not compile. An addition worth guarding against that
  can get a module of its own.
- `GetVersion()` and `GetVersionString()` (module `LetThereBeFlight`) are for logs and messages. `ModuleExists`
  is answered when the scripts compile, before any function can run, so they cannot guard code.

## What is in it

Since the first release with the API (not out yet):

- The state of any car, with V in it or not. With a null car, or one LTBF is not on, the first three answer as
  for a car that is not flying; the speed of a null car is 0.
  - `FlightAPI.IsFlying(vehicle)`: flight is on.
  - `FlightAPI.IsAutopilot(vehicle)`: flying with the Autopilot, V's or a summoned car's on its way.
  - `FlightAPI.GetMode(vehicle)`: the flight mode's English name, the same in every language ("Standard",
    "Autopilot"), or "" when not flying. Another mod's mode has its own name.
  - `FlightAPI.GetSpeed(vehicle)`: m/s in any direction, up and down too, flying or not.
- The `VehicleFlight` blackboard, for V's car, written each frame it flies. After a flight the last values
  stay, so check `IsFlying` too.
  - `Yaw`: degrees, -180 to 180, the game's `GetWorldYaw`. 0 is north (+Y) and it grows counterclockwise: 90 is
    west, -90 east, and a left turn makes it larger. A compass heading is `-Yaw`, plus 360 when that is below 0.
  - `Speed`: `GetSpeed`, m/s.
  - `Pitch` (nose above the horizon) and `Roll`, degrees.
- `FlightAPI.RegisterListener` / `UnregisterListener`: a `FlightListener` is told of every car's flights, with V in
  it or not. Extend it with the calls wanted:
  - `OnFlightStarted(vehicle)`. The mode it starts in is no change of mode: read it with `GetMode`.
  - `OnFlightEnded(vehicle, reason)`. V getting out of a car that stays up is no end. The `FlightEndReason`:
    `Player` (V switched it off), `AutopilotLanded` (V's Autopilot flight landed), `Quickhack`, `Destroyed`,
    `Despawned` (the car can be gone after the call: use it in the call), `Summon` (LTBF's summon ended it, landed
    or given up; `FlightSummonHandler` says which) and `Other` (another mod, for one). A landing by hand is not
    detected.
  - `OnFlightModeChanged(vehicle, mode)`, while flying: the mode's English name, as `GetMode` has it.
  - Register once the player is attached, and again after each load. A listener registered during a flight can
    hear its end and not its start, and a load ends flights without a call.
  - Each start and end is told once, in the order they happened, the same for every listener. They come at once,
    except those a listener causes in its own call (by switching flight, say): they wait until after it, so
    `IsFlying` and `GetMode` can already say something newer, and a car a listener despawns can be gone.
- `FlightAPI.RegisterPermission` / `UnregisterPermission`: a `FlightPermission`, a say in which cars may start a
  flight. Extend it with `CanFly(record, vehicle)`; false refuses.
  - It can only refuse, and one refusal is enough. True never allows a car that Flight Availability, a flight flag
    or its configuration's `CanActivate` refuses.
  - It counts for V's toggle and its hint, auto activation, the flight quickhacks, and flying summons. Never for ending
    a flight: one under way goes on, V can switch it off (in a car V gets into while it flies too), and the
    Flight Disable quickhack stays.
  - `vehicle` is null when LTBF asks before it spawns a summoned car: go by the record where you can. A refusal then
    leaves the summon to the game. A car LTBF flew in is not asked about again when it is summoned again.
  - Only an answer: no side effects, and quick, as it can be asked every frame. If it asks LTBF in turn
    (`IsFlightAvailable`), that answer leaves permissions out. A hint on screen can be behind a changed answer until
    the game next refreshes it.
  - Register once the player is attached, and again after each load.
- `FlightAPI.AddLock(id)` / `RemoveLock(id)` / `IsLocked()`: keeps V from starting a flight in any car (the toggle, its
  hint and auto activation) until every mod's lock is removed. Use an id of your mod's own: adding it twice is one
  lock, and `RemoveLock` removes only that one. A flight under way goes on, and V can switch it off. Quickhacks
  and summons go on. Locks are not saved, so a load starts with none. The `VehicleBlockFlight` status effect still
  works, apart from these: mods share it, so one mod removing it removes it for all. Use a lock.
- `FlightAPI.RegisterSummonHandler` / `UnregisterSummonHandler`: a say in LTBF's summons, and what it
  does with them (`FlightSummonHandler`, `vehicle-summon.md` section 6).
