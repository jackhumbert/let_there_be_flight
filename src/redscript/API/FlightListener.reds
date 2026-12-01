// Other mods told of flights (docs/design/mod-api.md): FlightAPI.RegisterListener.

// Why a flight ended. Summon: the summon's own end, landed or given up (FlightSummonHandler says which).
enum FlightEndReason {
  Other = 0,
  Player = 1,
  AutopilotLanded = 2,
  Quickhack = 3,
  Destroyed = 4,
  Despawned = 5,
  Summon = 6
}

// Extend this with the calls wanted, and register an instance once the player is attached (again after each load).
// For any car, with V in it or not. Every flight has one start and one end, and the calls come in the order things
// happened. One that happens during a call (a listener that switches flight itself) waits until after it, so
// FlightAPI.IsFlying can already say something newer. The car can be gone after a call with Despawned, so use it in
// the call. One registered during a flight can hear its end and not its start. A session that ends (a load) ends its
// flights without a call.
public abstract class FlightListener extends IScriptable {
  // Flight is on. FlightAPI.GetMode has the mode it starts in, which is no change of mode.
  public func OnFlightStarted(vehicle: wref<VehicleObject>) -> Void {}
  // Flight is off. V getting out of a car that stays up is no end.
  public func OnFlightEnded(vehicle: wref<VehicleObject>, reason: FlightEndReason) -> Void {}
  // The flight mode changed while flying: its English name, as FlightAPI.GetMode has it.
  public func OnFlightModeChanged(vehicle: wref<VehicleObject>, mode: String) -> Void {}
}

enum FlightNoticeKind {
  Started = 0,
  Ended = 1,
  ModeChanged = 2
}

public class FlightNotice extends IScriptable {
  public let kind: FlightNoticeKind;
  public let vehicle: wref<VehicleObject>;
  public let reason: FlightEndReason;
  public let mode: String;
}

public class FlightNoticeCallback extends DelayCallback {
  public let system: wref<FlightAPISystem>;

  public func Call() -> Void {
    if IsDefined(this.system) {
      this.system.DeliverWaiting();
    }
  }
}

// What other mods registered through FlightAPI. Not saved: a load starts with none.
public class FlightAPISystem extends ScriptableSystem {
  private let listeners: array<ref<FlightListener>>;
  private let notices: array<ref<FlightNotice>>;   // not delivered yet, in order
  private let delivering: Bool;
  private let scheduled: Bool;                     // DeliverWaiting is on its way
  private let permissions: array<ref<FlightPermission>>;
  private let asking: Bool;                        // a permission is answering
  private let locks: array<CName>;

  public static func GetInstance(game: GameInstance) -> ref<FlightAPISystem> {
    return GameInstance.GetScriptableSystemsContainer(game).Get(n"FlightAPISystem") as FlightAPISystem;
  }

  public func RegisterListener(listener: ref<FlightListener>) -> Void {
    if IsDefined(listener) && !ArrayContains(this.listeners, listener) {
      ArrayPush(this.listeners, listener);
    }
  }

  public func UnregisterListener(listener: ref<FlightListener>) -> Void {
    ArrayRemove(this.listeners, listener);
  }

  public func RegisterPermission(permission: ref<FlightPermission>) -> Void {
    if IsDefined(permission) && !ArrayContains(this.permissions, permission) {
      ArrayPush(this.permissions, permission);
    }
  }

  public func UnregisterPermission(permission: ref<FlightPermission>) -> Void {
    ArrayRemove(this.permissions, permission);
  }

  // Whether every permission lets this car start a flight; vehicle is null before a summoned car is spawned. A
  // permission that asks this again, through IsFlightAvailable say, would never return: it gets true.
  public func CanFly(record: TweakDBID, vehicle: wref<VehicleObject>) -> Bool {
    if this.asking || ArraySize(this.permissions) == 0 {
      return true;
    }
    this.asking = true;
    let asked = this.permissions;
    let allowed = true;
    for permission in asked {
      if allowed && !permission.CanFly(record, vehicle) {
        allowed = false;
      }
    }
    this.asking = false;
    return allowed;
  }

  public func AddLock(id: CName) -> Void {
    if IsNameValid(id) && !ArrayContains(this.locks, id) {
      ArrayPush(this.locks, id);
      this.RefreshHintsSoon();
    }
  }

  public func RemoveLock(id: CName) -> Void {
    if ArrayContains(this.locks, id) {
      ArrayRemove(this.locks, id);
      this.RefreshHintsSoon();
    }
  }

  public func IsLocked() -> Bool {
    return ArraySize(this.locks) > 0;
  }

  private func RefreshHintsSoon() -> Void {
    let callback = new FlightHintsCallback();
    callback.system = this;
    GameInstance.GetDelaySystem(this.GetGameInstance()).DelayCallback(callback, 0.01, false);
  }

  public func RefreshHints() -> Void {
    let player = GetPlayer(this.GetGameInstance());
    if IsDefined(player) && IsDefined(fs().playerComponent) {
      fc().SetupActions();
      PlayerGameplayRestrictions.PushForceRefreshInputHintsEventToPSM(player);
    }
  }

  public func TellStarted(vehicle: wref<VehicleObject>) -> Void {
    this.Tell(FlightNoticeKind.Started, vehicle, FlightEndReason.Other, "");
  }

  public func TellEnded(vehicle: wref<VehicleObject>, reason: FlightEndReason) -> Void {
    this.Tell(FlightNoticeKind.Ended, vehicle, reason, "");
  }

  public func TellModeChanged(vehicle: wref<VehicleObject>, mode: String) -> Void {
    this.Tell(FlightNoticeKind.ModeChanged, vehicle, FlightEndReason.Other, mode);
  }

  // At once, after any still waiting (a despawned car is still there), but not from inside a listener's call: then it
  // waits for a moment (a later frame), or the next notice. Two listeners that keep undoing each other (one switches flight off
  // at each start, one on at each end) would otherwise never let the frame end.
  private func Tell(kind: FlightNoticeKind, vehicle: wref<VehicleObject>, reason: FlightEndReason, mode: String) -> Void {
    if ArraySize(this.listeners) == 0 && ArraySize(this.notices) == 0 {
      return;
    }
    let notice = new FlightNotice();
    notice.kind = kind;
    notice.vehicle = vehicle;
    notice.reason = reason;
    notice.mode = mode;
    ArrayPush(this.notices, notice);
    if !this.delivering {
      this.Deliver();
    }
  }

  public func DeliverWaiting() -> Void {
    this.scheduled = false;
    if !this.delivering {
      this.Deliver();
    }
  }

  private func Deliver() -> Void {
    this.delivering = true;
    let batch = this.notices;
    ArrayClear(this.notices);
    for notice in batch {
      // a copy: a listener may be registered or removed in a call; one removed is not called again
      let told = this.listeners;
      for listener in told {
        if ArrayContains(this.listeners, listener) {
          switch notice.kind {
            case FlightNoticeKind.Started:
              listener.OnFlightStarted(notice.vehicle);
              break;
            case FlightNoticeKind.Ended:
              listener.OnFlightEnded(notice.vehicle, notice.reason);
              break;
            case FlightNoticeKind.ModeChanged:
              listener.OnFlightModeChanged(notice.vehicle, notice.mode);
              break;
          }
        }
      }
    }
    this.delivering = false;
    if ArraySize(this.notices) > 0 && !this.scheduled {
      this.scheduled = true;
      let callback = new FlightNoticeCallback();
      callback.system = this;
      // not DelayCallbackNextFrame: asked for inside another one's call, as it is here when a listener answers a
      // delivery that waited, the game never runs it
      GameInstance.GetDelaySystem(this.GetGameInstance()).DelayCallback(callback, 0.01, false);
    }
  }
}
