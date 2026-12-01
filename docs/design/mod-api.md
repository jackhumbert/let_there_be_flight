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
- `FlightAPI.RegisterSummonHandler` / `UnregisterSummonHandler`: a say in LTBF's summons, and what it
  does with them (`FlightSummonHandler`, `vehicle-summon.md` section 6).
