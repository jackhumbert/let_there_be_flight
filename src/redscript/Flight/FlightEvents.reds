public abstract class vehicleFlightEvent extends Event {
}

public class VehicleFlightActivationEvent extends vehicleFlightEvent {
}

public class VehicleFlightDeactivationEvent extends vehicleFlightEvent {
  let silent: Bool;
  let reason: FlightEndReason;
}

public class VehicleFlightModeChangeEvent extends vehicleFlightEvent {
  let mode: Int32;
}

public class FlightFxCleanedUpEvent extends Event {
  public let delay: Float = 0.5;
}
