# The script API for other mods

`docs/modding.md` is the guide for mod authors and the only place that says what is in the API and how it behaves.
This is how the API is kept.

- **What it is:** `FlightAPI`, the classes mods extend (`src/redscript/API/`, and `FlightSummonHandler` in
  `src/redscript/Summon/FlightSummonSystem.reds`) and four fields of the `VehicleFlight` blackboard. LTBF's other classes can change in any version.
- **The module:** mods test for `LetThereBeFlight.API`, not only `LetThereBeFlight`, which versions from before the API
  have too. The classes are in `packed.reds`, outside any module. The module is in a file of its own
  (`src/redscript_modules/api.reds`, shipped as `api.reds`), since a file is one module. It can be empty.
- **`FlightGuidance`** (`guidance.md`) is behind `FlightAPI`'s route functions, and not in the guide. It was released in
  0.4.6, and In-World Navigation (from its 0.2.1) finds it by its class name, so it and its functions stay
  (`script_api.txt`, under `[used]`).
- **Classes to extend, not methods to wrap:** the compiler finds no method to wrap on a class another script declares
  (`UNRESOLVED_METHOD`, in either file order), and a method added to a game class can only be wrapped by scripts
  compiled after it. Extending a class and calling its functions work in any order.

## How it grows

- **What has been released stays:** nothing in it is renamed or removed, and what it does stays the same. Something that
  has to work differently is a new function, and the old one goes on working.
- **Additions** go in the same classes, under the same module, with the LTBF version they came with ("since 0.4.18") in
  their comment and in the guide. With an older LTBF that has the API, the test is true, so a mod that uses one has to
  ask for that version. An addition worth guarding against that can get a module of its own.
- `ModuleExists` is answered when the scripts compile, before any function can run, so a version function cannot guard
  code.
- **At the API's first release:** put its version in the guide, in place of "not in a release yet".

## What checks it

`ctest` runs `tools/maintenance/check_api.py` (the test `script_api`), in CI too. It reads the source and fails when:

- a declaration in `tools/maintenance/script_api.txt` is gone or changed: the API's, and the other names published
  mods use (`fs()`, `GetFlightComponent().active`, `LTBF_ResizeHudEntry` and more);
- the API has a declaration that is not in that list, so add it there in the same change;
- the guide's reference does not name something in the API;
- `examples/flight_api_example.reds` does not use a function or a call of the API, or it or a recipe in the guide has a
  declaration that is under no `@if`.

Where the game's `final.redscripts` is, it also compiles the example and the guide's recipes with LTBF and without, and
each recipe alone with LTBF. CI does not have that file. It compares names, parameters, results and enum values, not
what a function does.
