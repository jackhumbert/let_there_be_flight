// Whole Autopilot trips flown offline (tools/flightsim/Trip.hpp; docs/design/autopilot.md, Trip): the
// Autopilot's own C++ from the engage to "landed" on flightsim's rigid body with the real force tail, over a nav map
// made in memory, plans handed over 0.5 s after they are asked for, boxes for what the map leaves out. Each test names
// the in-game problems it checks (numbered as in the list of Autopilot problems found in game); every trip is held
// to CheckTrip (docs/design/autopilot.md, Trip checks).
#include "check.hpp"

#include "nav_fixture.hpp"
#include "../tools/flightsim/Trip.hpp"

#include "Navigation/AutopilotTelemetry.hpp"
#include "Navigation/Landing.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace Navigation;
using FlightSim::Trip;
using FlightSim::TripBox;
using FlightSim::TripResult;
using FlightSim::TripSetup;

namespace {

#ifdef LTBF_SOURCE_DIR
const std::string kFleet = LTBF_SOURCE_DIR "/tools/flightsim/vehicles.tsv";
#else
const std::string kFleet = std::string(__FILE__).substr(0, std::string(__FILE__).find_last_of("/\\")) +
                           "/../tools/flightsim/vehicles.tsv";
#endif

// the benchmark car (tools/navplan/routes.json), as surveyed
const FlightSim::Car &Shion() {
  static const FlightSim::Car car = [] {
    for (const auto &c : FlightSim::LoadCars(kFleet)) {
      if (c.name == "Shion MZ1") {
        return c;
      }
    }
    return FlightSim::Car{};
  }();
  CHECK(car.name == "Shion MZ1");
  return car;
}

// 320 x 320 m, floor at 0 (a car's centre rests 0.6 m up): a 40 m tower with a pad on its roof
// (60..100, 140..180) and a 25 m block (140..160, 40..220) beside the diagonal the trips fly, grown 3 m round as
// the game's map is
const NavMap &Town() {
  static NavMap map;
  static bool loaded = [] {
    NavFixture::Spec spec;
    spec.width = 160;
    spec.height = 160;
    spec.radius = 3.0f; // the game's bake (navmap.md)
    spec.halfHeight = 1.5f;
    spec.grow = true;
    spec.blocks.push_back({60, 140, 100, 180, 40});
    spec.blocks.push_back({140, 40, 160, 220, 25});
    return map.Load(NavFixture::Make(spec), "trip town");
  }();
  CHECK(loaded);
  return map;
}

const std::vector<Helipad> kNoPads;
const std::vector<Gate> kNoGates;
const std::vector<Helipad> kPad{{"pad", "", 80, 160, 40, 30, 8, 1e9f}};

constexpr float kDeg = 57.29578f;

// a street to street trip across the town, 310 m
TripSetup Street() {
  TripSetup s;
  s.car = Shion();
  s.start = {40, 40, 0.6f};
  s.destination = {260, 260, 0};
  s.planBase.doorways = false; // the fixture has no doorway layer
  return s;
}

float Distance2D(const Vec3 &a, const Vec3 &b) { return std::hypot(a.x - b.x, a.y - b.y); }

// the rules a trip broke, printed; their count
size_t Broken(const char *aName, const TripResult &aResult, const AutopilotParams &aParams,
              const FlightSim::TripLimits &aLimits = {}) {
  const auto broken = FlightSim::CheckTrip(aResult, aParams, aLimits);
  for (const auto &b : broken) {
    std::printf("  %s: %s\n", aName, b.c_str());
  }
  if (const char *dir = std::getenv("LTBF_TRIP_CSV")) {
    FlightSim::WriteTripCsv(std::string(dir) + "/" + aName + ".csv", aResult);
  }
  return broken.size();
}

// the time of the first change to aStatus, -1 for none
float ChangeAt(const TripResult &aResult, const char *aStatus) {
  for (const auto &c : aResult.changes) {
    if (c.to == aStatus) {
      return c.t;
    }
  }
  return -1.0f;
}

// the first frame at or after aT
size_t FrameAt(const TripResult &aResult, float aT) {
  for (size_t i = 0; i < aResult.frames.size(); ++i) {
    if (aResult.frames[i].t >= aT - 1e-4f) {
      return i;
    }
  }
  return aResult.frames.size();
}

// runs of frames (s) with a flag, the longest
template <typename F> float LongestRun(const TripResult &aResult, size_t aFrom, size_t aTo, F &&aFlag) {
  float best = 0.0f, start = -1.0f;
  for (size_t i = aFrom; i < aTo && i < aResult.frames.size(); ++i) {
    const auto &f = aResult.frames[i];
    if (aFlag(f)) {
      start = start < 0.0f ? f.t : start;
      best = std::max(best, f.t - start);
    } else {
      start = -1.0f;
    }
  }
  return best;
}

// hits more than 0.5 s apart
int HitEpisodes(const TripResult &aResult) {
  int n = 0;
  float last = -10.0f;
  for (const auto &f : aResult.frames) {
    if (f.hit) {
      n += f.t - last > 0.5f ? 1 : 0;
      last = f.t;
    }
  }
  return n;
}

} // namespace

TEST(autopilot_trip_ground_spot) {
  // regressions 2.1 (no hang over the spot), 2.2 (into the descent slow enough), 2.5 (touchdown detection),
  // 9.2 (no tilt past the cap); Land at Destination's Touch Down
  TripSetup s = Street();
  s.params.landingMode = kLandTouchDown;
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("ground", r, s.params) == 0);
  CHECK(r.landed);
  CHECK(r.time < 30.0f); // 22.1 s measured
  CHECK(r.hits == 0 && r.replans == 0);
  CHECK(r.flightOff); // mounted: landed asks for flight off
  // taken over by the descent within landingEntry of the route's end, below landingEntrySpeed
  const float descent = ChangeAt(r, "descending");
  const size_t d = FrameAt(r, descent);
  CHECK(d < r.frames.size());
  CHECK(r.frames[d].speed < s.params.landingEntrySpeed + 0.5f);
  CHECK(Distance2D(r.frames[d].p, r.landingSpot) < s.params.landingEntry + 1.0f);
  // the floor reached, then landed once it stops sinking: no new low for 0.7 s, within 2 s
  size_t touch = d;
  while (touch < r.frames.size() && !r.frames[touch].contact) {
    ++touch;
  }
  CHECK(touch < r.frames.size());
  const float landedAt = ChangeAt(r, "landed");
  std::printf("  ground: landed %.2f s after the floor was reached\n", landedAt - r.frames[touch].t);
  CHECK(landedAt - r.frames[touch].t >= 0.5f); // 0.7 s without a new low, the last low up to 0.1 m above the floor
  CHECK(landedAt - r.frames[touch].t < 2.0f);
  // never hanging still over the spot on the way down
  CHECK(LongestRun(r, d, touch, [](const auto &f) { return f.speed < 0.5f; }) < 0.5f);
  float tilt = 0.0f;
  for (const auto &f : r.frames) {
    tilt = std::max(tilt, f.tiltDeg);
  }
  std::printf("  ground: %.1f s, tilt at most %.1f deg, off p95 %.2f m, touchdown %.2f m/s, %lld rays\n", r.time, tilt,
              r.offP95, r.touchdownSpeed, static_cast<long long>(r.rays));
  CHECK(tilt < s.params.droneMaxTilt + 5.0f);
  CHECK(r.frames.back().tiltDeg < 5.0f); // on its wheels
}

// The descent's sink speed (m/s down) at each frame from aFrom to aTo, the fastest, and when it was reached
float FastestSink(const TripResult &aResult, size_t aFrom, size_t aTo, float *aAt = nullptr) {
  float best = 0.0f;
  for (size_t i = aFrom; i < aTo && i < aResult.frames.size(); ++i) {
    if (-aResult.frames[i].v.z > best) {
      best = -aResult.frames[i].v.z;
      if (aAt) {
        *aAt = aResult.frames[i].t;
      }
    }
  }
  return best;
}

TEST(autopilot_trip_wheel_landing) {
  // Land at Destination's default, Wheels: the descent's profile (speeding up then braking at descentAccel) down to
  // wheelClearance over the car's rest on its wheels, held still there, then flight off and a short drop onto them
  TripSetup s = Street();
  CHECK(s.params.landingMode == kLandWheels);
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("wheels", r, s.params) == 0);
  CHECK(r.landed);
  CHECK(r.flightOff);
  CHECK(r.hits == 0);
  const size_t d = FrameAt(r, ChangeAt(r, "descending"));
  const size_t l = FrameAt(r, ChangeAt(r, "landed"));
  CHECK(d < l && l < r.frames.size());
  // nothing touched before flight off: held over the floor, not sunk onto it
  bool contact = false;
  for (size_t i = d; i < l; ++i) {
    contact |= r.frames[i].contact;
  }
  CHECK(!contact);
  // released wheelClearance over the rest height (the floor is at 0, the centre rests -bottom over it)
  const float rest = -Shion().bottom;
  const float over = r.frames[l].p.z - rest;
  // the profile's peak sink: from where it began over the spot, sqrt(a D), capped at descentRate
  size_t over0 = d;
  while (over0 < l && Distance2D(r.frames[over0].p, r.landingSpot) > s.params.landingOverSpot) {
    ++over0;
  }
  const float drop = r.frames[over0].p.z - (rest + s.params.wheelClearance);
  const float expected = std::min(std::sqrt(s.params.descentAccel * drop), s.params.descentRate);
  float peakAt = 0.0f;
  const float peak = FastestSink(r, over0, l, &peakAt);
  const float seconds = r.frames[l].t - r.frames[over0].t;
  std::printf("  wheels: released %.3f m over the rest height, dropped onto the wheels at %.2f m/s; %.1f m descent in "
              "%.1f s, peak sink %.2f m/s (profile %.2f) at %.1f s\n",
              over, r.touchdownSpeed, drop, seconds, peak, expected, peakAt - r.frames[over0].t);
  CHECK(std::fabs(over - s.params.wheelClearance) < s.params.wheelTolerance + 0.01f);
  CHECK(r.touchdownSpeed > 0.0f && r.touchdownSpeed < 2.0f); // free fall over the clearance: 1.4 m/s
  CHECK(std::fabs(peak - expected) < 0.15f * expected);
  // speeding up and braking take as long, a descent without a cruise: the peak near the middle
  if (expected < s.params.descentRate) {
    const float t = peakAt - r.frames[over0].t;
    CHECK(t > 0.3f * seconds && t < 0.7f * seconds);
  }
  // never hanging over the spot, beyond the settle at the end
  CHECK(LongestRun(r, over0, l, [](const auto &f) { return f.speed < 0.3f; }) < s.params.wheelSettle + 0.3f);
  CHECK(r.frames.back().tiltDeg < 5.0f);
}

TEST(autopilot_trip_wheel_landing_kerb) {
  // a step the nav map lacks under half the car (a kerb, 0.4 m): the ground under the wheels is uneven, so it touches
  // down instead of setting down
  TripSetup s = Street();
  TripBox kerb{{{260.0f, 250.0f, 0.0f}, {270.0f, 270.0f, 0.4f}}};
  kerb.kind = TripBox::Kind::Static;
  s.boxes.push_back(kerb);
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  std::printf("  kerb: landed %d, spot %.1f, %.1f, touchdown %.2f m/s\n", int(r.landed), r.landingSpot.x,
              r.landingSpot.y, r.touchdownSpeed);
  CHECK(r.landed);
  CHECK(r.hits == 0);
  // touched down: the floor (or the kerb) reached before "landed"
  const size_t l = FrameAt(r, ChangeAt(r, "landed"));
  bool contact = false;
  for (size_t i = FrameAt(r, ChangeAt(r, "descending")); i < l && i < r.frames.size(); ++i) {
    contact |= r.frames[i].contact;
  }
  CHECK(contact);
}

TEST(autopilot_trip_wheel_landing_not_still) {
  // held at the set-down height but never still enough to release (in game it was still sliding over to the spot): it
  // touches down after the wait and lands. It must not take the hold for a descent held up over the floor ("arrived",
  // the car left hovering 1.2 m under the map's floor in game)
  TripSetup s = Street();
  s.params.wheelStill = 0.0f;
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  std::printf("  not still: landed %d at %.1f s, arrived at %.1f s\n", int(r.landed), ChangeAt(r, "landed"),
              ChangeAt(r, "arrived"));
  CHECK(r.landed);
  CHECK(ChangeAt(r, "arrived") < 0.0f);
  CHECK(r.flightOff);
  // touched down: on the floor before "landed", not let go from the hold
  const size_t l = FrameAt(r, ChangeAt(r, "landed"));
  bool contact = false;
  for (size_t i = FrameAt(r, ChangeAt(r, "descending")); i < l && i < r.frames.size(); ++i) {
    contact |= r.frames[i].contact;
  }
  CHECK(contact);
}

TEST(autopilot_trip_pad_landing) {
  // regression 3.2: the landing turn done at approach speed (droneBrakeTurn, as the summon sets it) puts the nose
  // on the pad's heading; without it the descent's blend turns the target slower than the sink (the bug's mechanism)
  TripSetup s = Street();
  s.destination = {80, 160, 40};
  s.params.droneBrakeTurn = true;
  Trip turned(Town(), kPad, kNoGates, s);
  const TripResult r = turned.Run();
  FlightSim::TripLimits limits;
  limits.landingHeadingDeg = 10.0f;
  CHECK(Broken("pad", r, s.params, limits) == 0);
  CHECK(Distance2D(r.frames.back().p, {80, 160, 40}) < 2.0f);
  CHECK(r.frames.back().p.z > 40.3f && r.frames.back().p.z < 41.0f); // on the deck
  s.params.droneBrakeTurn = false;
  Trip blended(Town(), kPad, kNoGates, s);
  const TripResult b = blended.Run();
  std::printf("  pad: %.1f deg off the pad's heading with droneBrakeTurn, %.1f without\n", r.landingHeadingDeg,
              b.landingHeadingDeg);
  CHECK(b.landed);
  CHECK(b.landingHeadingDeg > 10.0f); // 39 deg measured
}

TEST(autopilot_trip_summon_to_pad) {
  // regressions 3.1 (unmounted, the force tail's tensor set: upright, little attitude error), 3.3 (the external
  // destination written after Activate: no free roam), 3.4 (the drive sim's inputs are not the player's)
  TripSetup s = Street();
  s.destination = {80, 160, 40};
  s.tracked = false;
  s.external = true;
  s.mounted = false;
  s.params.droneBrakeTurn = true;
  s.controls.surge = 0.5f;
  s.controls.yaw = 0.3f;
  Trip trip(Town(), kPad, kNoGates, s);
  const TripResult r = trip.Run();
  FlightSim::TripLimits limits;
  limits.landingHeadingDeg = 10.0f;
  CHECK(Broken("summon", r, s.params, limits) == 0);
  CHECK(ChangeAt(r, "free roam") < 0.0f);
  CHECK(!r.flightOff && !r.exitAutopilot && r.notifications.empty());
  float attitude = 0.0f;
  for (const auto &f : r.frames) {
    if (std::string(FlightSim::TripStatusName(f.status)) == "descending") {
      attitude = std::max(attitude, f.attitudeErrorDeg);
    }
  }
  std::printf("  summon: %.1f s, attitude error at most %.2f deg in the descent\n", r.time, attitude);
  CHECK(attitude < 5.0f);
  CHECK(r.frames.back().tiltDeg < 10.0f);
}

TEST(autopilot_trip_taken_spot) {
  // regression 1.4: a parked car on the nearest spot from the start
  TripSetup s = Street();
  s.boxes.push_back({{{258, 258, 0}, {262, 262, 1.5f}}});
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("taken", r, s.params) == 0);
  CHECK(Distance2D(r.landingSpot, {260, 260, 0}) >= 4.0f);
  CHECK(r.hits == 0);
}

TEST(autopilot_trip_spot_taken_late) {
  // regression 1.5: the parked car streams in 85 m out; the route's end moves before the arrival, one motion into
  // the landing
  TripSetup s = Street();
  TripBox car{{{258, 258, 0}, {262, 262, 1.5f}}};
  car.appearWithin = 85.0f;
  s.boxes.push_back(car);
  Vec3 first{}, atDescent{};
  bool seen = false;
  s.onFrame = [&](Trip &aTrip) {
    if (!seen && aTrip.ap.landing) {
      first = aTrip.ap.landingSpot;
      seen = true;
    }
    if (aTrip.ap.status == "descending" && atDescent.x == 0.0f) {
      atDescent = aTrip.ap.landingSpot;
    }
    return true;
  };
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("taken_late", r, s.params) == 0);
  CHECK(Distance2D(first, {260, 260, 0}) < 2.0f);
  CHECK(Distance2D(atDescent, first) > 4.0f); // moved on the approach, not on arrival
  CHECK(Distance2D(atDescent, r.landingSpot) < 0.01f);
  const size_t d = FrameAt(r, ChangeAt(r, "descending"));
  CHECK(Distance2D(r.frames[d].p, r.landingSpot) < s.params.landingEntry + 1.0f);
  CHECK(r.hits == 0);
}

TEST(autopilot_trip_spot_taken_on_arrival) {
  // regression 1.6: the parked car streams in 12 m out, past the approach's rechecks: the arrival moves the spot,
  // and the descent closes on it at its height before it sinks
  TripSetup s = Street();
  TripBox car{{{258, 258, 0}, {262, 262, 1.5f}}};
  car.appearWithin = 12.0f;
  s.boxes.push_back(car);
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("taken_on_arrival", r, s.params) == 0);
  CHECK(Distance2D(r.landingSpot, {260, 260, 0}) >= 4.0f);
  const size_t d = FrameAt(r, ChangeAt(r, "descending"));
  CHECK(d < r.frames.size());
  const float startZ = r.frames[d].p.z;
  float sunk = 0.0f;
  for (size_t i = d; i < r.frames.size(); ++i) {
    if (Distance2D(r.frames[i].p, r.landingSpot) > s.params.landingOverSpot + 0.5f) {
      sunk = std::max(sunk, startZ - r.frames[i].p.z);
    }
  }
  std::printf("  taken on arrival: moved %.1f m, sank %.2f m before over the spot\n",
              Distance2D(r.landingSpot, {260, 260, 0}), sunk);
  CHECK(sunk < 2.0f);
  CHECK(r.hits == 0);
}

TEST(autopilot_trip_descent_held_up) {
  // regression 2.4: something solid the map lacks 4 m over the spot (a canopy the rays under it cannot see): it
  // stops sinking 3 m or more above the floor and hovers ("arrived"), not "landed"
  TripSetup s = Street();
  TripBox canopy{{{254, 254, 4.0f}, {266, 266, 4.5f}}};
  canopy.kind = TripBox::Kind::Static;
  s.boxes.push_back(canopy);
  s.maxTime = 60.0f;
  s.settle = 0.0f;
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  FlightSim::TripLimits limits;
  limits.mustLand = false;
  CHECK(Broken("held_up", r, s.params, limits) == 0);
  CHECK(!r.landed);
  CHECK(ChangeAt(r, "arrived") > ChangeAt(r, "descending"));
  CHECK(!r.flightOff);
  CHECK(r.frames.back().p.z > 4.5f);
}

TEST(autopilot_trip_prop_not_on_map) {
  // regression 6.9 with a box: a pillar the nav map does not have, across the route at its height. The Autopilot
  // cannot see it (no ray looks ahead), so the honest check is that the hit is survived: one hit, the rejoin asked
  // for after it, the trip landed, nothing hit again
  TripSetup s = Street();
  TripBox pillar{{{105, 105, 0}, {112, 112, 80}}};
  pillar.kind = TripBox::Kind::Static;
  s.boxes.push_back(pillar);
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("prop", r, s.params) == 0);
  CHECK(HitEpisodes(r) == 1);
  CHECK(r.replans >= 1);
  float hitAt = -1.0f;
  for (const auto &f : r.frames) {
    if (f.hit) {
      hitAt = f.t;
      break;
    }
  }
  bool asked = false;
  for (const auto &f : r.frames) {
    asked |= f.planFrame && f.t > hitAt && f.t < hitAt + 2.0f;
  }
  std::printf("  prop: hit at %.1f s at %.1f m/s, landed at %.1f s, %d replans\n", hitAt, r.impactMax, r.time,
              r.replans);
  CHECK(asked);
}

TEST(autopilot_trip_knock_on_approach) {
  // regressions 6.1 (knocked on the approach: back on the line, landed), 6.2 (the rejoin does not climb), over
  // seeds as the in-game recoveries vary run to run
  for (uint64_t seed = 1; seed <= 5; ++seed) {
    Rng pick(seed * 7919u);
    TripSetup s = Street();
    s.seed = seed;
    FlightSim::TripKnock k;
    k.atRemaining = pick.RangeF(90.0f, 170.0f);
    k.bodySpin = {pick.RangeF(-1.5f, 1.5f), pick.RangeF(-3.0f, 3.0f), pick.RangeF(-1.5f, 1.5f)};
    const float side = pick.RangeF(6.0f, 12.0f) * (pick.Unit() < 0.5f ? -1.0f : 1.0f);
    k.velocity = {side * 0.7071f, -side * 0.7071f, 0.0f}; // across the diagonal
    s.knocks.push_back(k);
    float knockedAt = -1.0f, knockZ = 0.0f;
    s.onFrame = [&](Trip &aTrip) {
      if (knockedAt < 0.0f && aTrip.knocks > 0) {
        knockedAt = aTrip.time;
        knockZ = aTrip.sim.Position().z;
      }
      return true;
    };
    Trip trip(Town(), kNoPads, kNoGates, s);
    const TripResult r = trip.Run();
    const std::string name = "knock" + std::to_string(seed);
    CHECK(Broken(name.c_str(), r, s.params) == 0);
    CHECK(knockedAt > 0.0f);
    float climb = -100.0f, back = -1.0f, slowest = 1000.0f;
    for (const auto &f : r.frames) {
      if (f.t <= knockedAt || f.t > knockedAt + 8.0f) {
        continue;
      }
      climb = std::max(climb, f.p.z - knockZ);
      if (std::string(FlightSim::TripStatusName(f.status)) == "following") {
        slowest = std::min(slowest, f.speed);
      }
      if (back < 0.0f && f.following && f.off < 2.0f && f.t > knockedAt + 0.5f) {
        back = f.t - knockedAt;
      }
    }
    std::printf("  knock seed %llu: at %.1f s, %d replans, back on the line in %.1f s, climbed %.1f m, slowest %.1f "
                "m/s following, off p99 %.1f m, landed %d at %.1f s\n",
                static_cast<unsigned long long>(seed), knockedAt, r.replans, back, climb, slowest, r.offP99, r.landed,
                r.time);
    CHECK(r.replans >= 1);
    CHECK(back > 0.0f && back < 6.0f);
    CHECK(climb < 15.0f);
  }
}

TEST(autopilot_trip_same_seed_same_flight) {
  // Trip checks: the same setup and seed fly the same trip, bit for bit (a knock and its replans included)
  TripSetup s = Street();
  s.seed = 3;
  FlightSim::TripKnock k;
  k.atRemaining = 120.0f;
  k.bodySpin = {1.0f, 2.0f, 0.5f};
  k.velocity = {6.0f, -6.0f, 0.0f};
  s.knocks.push_back(k);
  Trip a(Town(), kNoPads, kNoGates, s), b(Town(), kNoPads, kNoGates, s);
  const TripResult ra = a.Run(), rb = b.Run();
  CHECK(ra.frames.size() > 100);
  CHECK(FlightSim::SameTrip(ra, rb));
  // and free roam's legs follow the seed
  TripSetup roam = Street();
  roam.tracked = false;
  roam.maxTime = 12.0f;
  roam.params.freeRoamLegMin = 100.0f;
  roam.params.freeRoamLegMax = 150.0f;
  roam.params.freeRoamRadius = 150.0f;
  roam.start = {160, 250, 0.6f};
  roam.seed = 7;
  Trip c(Town(), kNoPads, kNoGates, roam), d(Town(), kNoPads, kNoGates, roam);
  roam.seed = 8;
  Trip e(Town(), kNoPads, kNoGates, roam);
  const TripResult rc = c.Run(), rd = d.Run(), re = e.Run();
  CHECK(FlightSim::SameTrip(rc, rd));
  CHECK(!FlightSim::SameTrip(rc, re));
}

namespace {
// the town's blocks as solid boxes: the body runs into them (pushed out, a hit over 2 m/s) as a car does in the
// game, rather than flying through the nav map's cells
std::vector<TripBox> TownBoxes() {
  std::vector<TripBox> boxes;
  for (const auto &[lo, hi] : {std::pair{Vec3{60, 140, 0}, Vec3{100, 180, 40}}, {Vec3{140, 40, 0}, Vec3{160, 220, 25}}}) {
    TripBox b{{lo, hi}};
    b.kind = TripBox::Kind::Static;
    boxes.push_back(b);
  }
  return boxes;
}

struct RoamScore {
  TripResult r;
  float flown = 0.0f;
  int hits = 0;           // runs into a block over 2 m/s, 0.5 s apart
  float scrapeTime = 0.0f; // s touching a block slower than that
  size_t broken = 0;       // every other rule (CheckTrip)
};

RoamScore FreeRoam(uint64_t aSeed, const char *aTelemetryDir = nullptr) {
  TripSetup s = Street();
  s.tracked = false;
  s.start = {160, 250, 0.6f};
  s.maxTime = 60.0f;
  s.seed = aSeed;
  s.boxes = TownBoxes();
  s.params.freeRoamLegMin = 100.0f;
  s.params.freeRoamLegMax = 150.0f;
  s.params.freeRoamRadius = 150.0f;
  s.params.freeRoamChainAt = 100.0f;
  s.params.freeRoamJoinMin = 30.0f;
  s.telemetry = aTelemetryDir != nullptr;
  Trip trip(Town(), kNoPads, kNoGates, s);
  RoamScore out;
  out.r = trip.Run();
  if (aTelemetryDir) {
    // the Autopilot's telemetry as the game writes it, for tools/telemetry
    if (FILE *f = std::fopen((std::string(aTelemetryDir) + "/free_roam_telemetry.csv").c_str(), "w")) {
      std::fprintf(f, "%s\n", Navigation::kAutopilotTelemetryHeader);
      for (const auto &row : trip.telemetry) {
        for (size_t i = 0; i < row.size(); ++i)
          std::fprintf(f, i ? ",%g" : "%g", row[i]);
        std::fprintf(f, "\n");
      }
      std::fclose(f);
    }
  }
  FlightSim::TripLimits limits;
  limits.mustLand = false;
  limits.queueEmptyAtEnd = false; // cut off at a minute, mid-flight
  limits.inside = 1e9f;           // the blocks are solid: the body's contacts are the check, not the map's cells
  out.broken = Broken(("free_roam" + std::to_string(aSeed)).c_str(), out.r, s.params, limits);
  out.hits = HitEpisodes(out.r);
  for (size_t i = 1; i < out.r.frames.size(); ++i) {
    const auto &f = out.r.frames[i];
    out.flown += Distance2D(f.p, out.r.frames[i - 1].p);
    out.scrapeTime += f.contact && !f.hit && !f.low ? s.dt : 0.0f;
  }
  return out;
}
} // namespace

TEST(autopilot_trip_free_roam) {
  // free roam legs chained over the town for a minute, from kRoamSeeds seeds (the legs follow the seed, and one
  // seed's pass or fail swings with small changes): no landing, every rule kept, and the town's blocks run into
  // no more than measured. LTBF_TRIP_SEED: that seed alone, printed; LTBF_TRIP_TELEMETRY: a folder for its
  // Autopilot telemetry.
  constexpr uint64_t kRoamSeeds = 8;
  uint64_t from = 1, to = kRoamSeeds;
  if (const char *seed = std::getenv("LTBF_TRIP_SEED")) {
    from = to = std::strtoull(seed, nullptr, 10);
  }
  int hits = 0, hitSeeds = 0;
  float scrape = 0.0f, impact = 0.0f;
  for (uint64_t seed = from; seed <= to; ++seed) {
    const RoamScore r = FreeRoam(seed, std::getenv("LTBF_TRIP_TELEMETRY"));
    std::printf("  free roam seed %llu: %.0f m in %.0f s, %d plans, %d hits, %.2f s scraping, fastest contact %.1f m/s\n",
                (unsigned long long)seed, r.flown, r.r.time, r.r.requests, r.hits, r.scrapeTime, r.r.impactMax);
    for (const auto &f : r.r.frames) {
      if (f.hit) {
        std::printf("    first hit at %.2f s (%.1f, %.1f, %.1f), %.1f m/s, %.1f m off the line\n", f.t, f.p.x, f.p.y, f.p.z,
                    f.impactSpeed, f.off);
        break;
      }
    }
    CHECK(r.broken == 0);
    CHECK(!r.r.landed && !r.r.exitAutopilot);
    CHECK(r.flown > 600.0f);
    CHECK(r.r.requests >= 3);
    hits += r.hits;
    hitSeeds += r.hits > 0 ? 1 : 0;
    scrape += r.scrapeTime;
    impact = std::max(impact, r.r.impactMax);
  }
  std::printf("  free roam over seeds %llu to %llu: %d hits in %d seeds, %.2f s scraping, fastest contact %.1f m/s\n",
              (unsigned long long)from, (unsigned long long)to, hits, hitSeeds, scrape, impact);
  if (from == 1 && to == kRoamSeeds) {
    // 2 seeds measured, each once at about 10 m/s: climbing over the long block's west wall from 13 to 15 m/s the car
    // falls behind the line's pull-up and meets the roof's edge (seeds 1 and 2); 2 and 13 m/s
    CHECK(hitSeeds <= 2);
    CHECK(impact < 13.0f);
  }
}

TEST(autopilot_trip_no_route) {
  // nowhere to go (off the map): "no route", never retried, nothing left in the queue
  TripSetup s = Street();
  s.destination = {2000, 2000, 30};
  s.settle = 5.0f;
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  FlightSim::TripLimits limits;
  limits.mustLand = false;
  CHECK(Broken("no_route", r, s.params, limits) == 0);
  CHECK(r.status == "no route");
  CHECK(r.requests == 1);
  CHECK(r.time < 1.0f);
  CHECK(Distance2D(r.frames.back().p, s.start) < 1.0f);
}

TEST(autopilot_trip_teleport_mid_route) {
  // regression 6.7: teleported mid-route, the old route and plan dropped, planned again from where it is, landed
  TripSetup s = Street();
  s.teleports.push_back({6.0f, {60, 250, 0.6f}, 90.0f});
  Vec3 startAfter{};
  bool replanned = false, following = false;
  s.onFrame = [&](Trip &aTrip) {
    replanned |= aTrip.teleportDone[0] && aTrip.ap.status == "planning";
    if (replanned && !following && aTrip.ap.status == "following") {
      following = true;
      startAfter = aTrip.ap.route.Point(0);
    }
    return true;
  };
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("teleport", r, s.params) == 0);
  // the first frame after the teleport: no frame follows the old route
  const size_t after = FrameAt(r, 6.0f + 1.5f * s.dt);
  CHECK(std::string(FlightSim::TripStatusName(r.frames[after].status)) == "planning");
  CHECK(r.requests == 2);
  CHECK(following && Distance2D(startAfter, {60, 250, 0}) < 5.0f);
  CHECK(r.landed);
}

TEST(autopilot_trip_arrives_and_hands_back) {
  // regression 8.1: no landing, a point in the air: held there until still (or 5 s), then handed back
  TripSetup s = Street();
  s.params.landingMode = kLandHover;
  s.destination = {260, 260, 30};
  s.settle = 0.0f;
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  FlightSim::TripLimits limits;
  limits.mustLand = false;
  CHECK(Broken("hand_back", r, s.params, limits) == 0);
  CHECK(r.exitAutopilot && r.status == "idle");
  const float arrived = ChangeAt(r, "arrived"), idle = ChangeAt(r, "idle");
  CHECK(arrived > 0.0f && idle > arrived);
  const auto &last = r.frames[FrameAt(r, idle)];
  CHECK(last.speed < 0.5f || idle - arrived > 4.9f);
  float drift = 0.0f;
  const float z = r.frames[FrameAt(r, arrived)].p.z;
  for (size_t i = FrameAt(r, arrived); i < r.frames.size(); ++i) {
    drift = std::max(drift, std::fabs(r.frames[i].p.z - z));
  }
  std::printf("  hand back: arrived at %.1f s, handed back %.1f s later at %.2f m/s, height held within %.2f m\n",
              arrived, idle - arrived, last.speed, drift);
  CHECK(drift < 1.0f);
}

TEST(autopilot_trip_budgets) {
  // the budgets (docs/design/autopilot.md, Trip checks): rays per frame and per trip, rays per landing search, time
  // per Step and the plan's wait, so a change that makes the Autopilot expensive again fails here
  TripSetup s = Street();
  s.boxes.push_back({{{258, 258, 0}, {262, 262, 1.5f}}});
  s.boxes.back().appearWithin = 85.0f;
  Trip trip(Town(), kNoPads, kNoGates, s);
  const TripResult r = trip.Run();
  CHECK(Broken("budgets", r, s.params) == 0);
  std::printf("  budgets: %lld rays in the trip, %d at most in a frame; Step %.4f ms mean, %.4f p99, %.3f max (frames "
              "that planned nothing)\n",
              static_cast<long long>(r.rays), r.raysMaxFrame, r.stepMsMean, r.stepMsP99, r.stepMsMax);
  CHECK(r.raysMaxFrame <= 200); // 150 measured: the recheck's search round the taken spot
  CHECK(r.rays <= 1500);        // 687 measured
  CHECK(r.stepMsP99 < 0.5f);    // 0.01 ms measured
  // the plan's wait: asked on the first frame, followed once the delay is up
  CHECK_NEAR(ChangeAt(r, "following") - ChangeAt(r, "planning"), s.planDelay, 2.0f * s.dt);
  // one landing search round a taken spot: the old search cast up to 18 rays for each of 469 candidates, twice
  FlightSim::TripWorld world(Town(), kNoPads, kNoGates);
  world.vehicles.push_back({{258, 258, 0}, {262, 262, 1.5f}});
  GroundSpot spot;
  CHECK(FindLandingSpot(world, s.params, {260, 260, 0}, {}, spot));
  std::printf("  one landing search round a taken spot: %lld rays\n", static_cast<long long>(world.rays));
  CHECK(world.rays <= 200);
}
