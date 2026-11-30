// The module other mods test for before they use FlightSummonHandler (docs/design/vehicle-summon.md section 6):
// LetThereBeFlight alone is also there in versions without it. In a file of its own, since a file is one module.
module LetThereBeFlight.SummonAPI

public func GetSummonAPIVersion() -> Int32 {
  return 1;
}
