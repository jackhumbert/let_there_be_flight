# Planner

Route planning over the nav map, in the plugin and in navplan (the same sources). Code:
`src/red4ext/Navigation/` (`Planner.hpp` for `PlanParams` and the entry points).

| File | What |
|---|---|
| `NavMap.hpp/.cpp` | the baked map: per 2 m column, the vertical gaps a car's centre can occupy (`docs/design/navmap.md`) |
| `Planner.hpp/.cpp` | `PlanParams`, `Plan`, `PlanWithRetries`, `RacePreset`, `TryDirect` |
| `Doorways.hpp/.cpp` | the doorway layer for long routes, `WorkOutDoorways` for the bake |
| `Line.cpp` | the line: its passes and its repair (`Line`, `RepairLine`) |
| `PlannerCommon.hpp/.cpp` | grid keys, gaps, leg checks shared by the above |
| `Vehicle.hpp/.cpp` | the car's limits (`docs/design/vehicle-limits.md`) |
| `NavDraw.hpp/.cpp` | geometry for drawing the map in game |
| `FlightNavMap.*` | script bindings (async plans, queries, pads, gates, drawing) |

## Plan

1. Search: A* over (2 m column, gap) nodes, 8-connected, from every free gap within `startRadius` of
   the car. Step cost: distance, `underCost` under cover, a climb cost growing exponentially with
   the rise in one step (`ClimbCost`, `climbScale`), and `turnCost` per 45 degrees turned (straighter
   corridors). `minPassage` keeps the route out of slots too low to fly fast.
2. Long routes (over `doorwaysFrom`) search the doorways between 32 m blocks first, then plan inside
   the blocks that route passes. Doorways are worked out per block on first use and kept for the
   session; the Race's set is baked into `navmap.bin` (`tools/navmap_bake/doorways.py`) and has to be
   rebaked when the Race's step costs change.
3. The route is pulled straight (only the corners every free leg needs).
4. The line (`Line`), the only line made: the route spread into even points (`lineSpacing`), smoothed and pushed
   away from blocked space (`lineClearance`, spread over `lineSpread`), then:
   - `SmoothLateral`: the path across solved in a corridor of free width either side, smoothest bend
     plus its rate of change, then `lineTurnRounds` rounds weighting each bend by the speed it costs
     the car (`TurnCost`). A leg left blocked, or closer to the sides than it was, holds its points
     where they were and the offsets are solved again round them (put back alone, they left a step);
   - `SmoothHeights`: the heights solved alone within each point's band (floor clearance below,
     ceiling clearance above), coarse to fine, with a height cost over the terrain
     (`lineHeightFree`, `lineHeightScale`, `lineHeightWavelength`); thin obstacles in the way are
     tried over the top (`lineOver*`). Under anything low the floor clearance gives way along the
     car's tightest vertical bend at the speed it would carry there, so the line dips under it
     instead of notching. Then `lineHeightTurnRounds` rounds weight each vertical bend by the speed
     it costs the car (`HeightTurnCost`): a dip against the lift, a crest against gravity's own
     parabola less the lift a turn there needs (drone style the body tilts into a turn only
     through the lift, so a crest on a bend turns the car at a third of its level rate). A leg left
     blocked holds its points on the side of where they were that the solve went past, and the
     heights are solved again round them. Solved twice with the points respaced evenly (`Respace`).
   - The path across was solved at the line's earlier heights. Where the heights then brought it
     down beside something it had been over, closer than `linePinchClear` on one side with room on
     the other (a stair tower passed a metre off, where the room cap slowed the car to 15 m/s), it is
     pushed out to `lineCorridorMargin` there, easing in and out along a raised cosine long enough
     to bend the line no tighter than the car turns at its speed (`PushOutOfPinches`).
   - Every leg is checked free with the grazes either side taken as one run (`LegRunFree`). Where
     a stretch is blocked (`RepairLine`), that stretch and a few points either side (more until it
     fits) are replaced by the route between them, evened out wherever the moves stay free; the
     rest of the line is kept. `PlanResult::repaired` counts the stretches.
5. `PlanWithRetries`: a search that runs out of expansions retries with a greedier heuristic (1.5,
   then 2.0); a route with no way through a `minPassage` squeeze retries without it.
6. `PlanRace`: where the line's room would cost the car too much speed (`slotDetour*`), the route
   is searched again round those slots, up to three times, and the line whose trajectory is fastest
   is kept, the first one included.

## Offline

`build/navplan.exe` (`cmake --build build --target navplan`) plans with the same code:
`NAVPLAN_RACE=1` for the Race preset, `NAVPLAN_PARAMS=name=value,...` for any `PlanParams` field,
`NAVPLAN_VEHICLE` for the car. It writes the route, the line and its speed profile as CSV.
`tools/navplan/bench.py` plans the benchmark routes (`routes.json`) and compares two builds or
parameter sets; `tune.py` searches parameters with Optuna; `plot.py`, `city.py`, `navviz.py` draw
lines over the map or a recorded run.
