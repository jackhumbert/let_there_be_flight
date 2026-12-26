#pragma once

// FlightCarSummon: the VehicleSystem's own record spawn, for the pad summon
// (src/redscript/Summon/FlightSummonSystem.reds, docs/design/vehicle-summon.md). The vanilla
// summon cannot deliver a car at a landing pad: its spawn-point search is tied to road-side
// summon spots. The garage's other path - the quest node's summon-to-transform call
// (quest::SpawnPlayerVehicle_NodeType::OnExecute, the VehicleSystem vtable slot at +616 with
// a resolved GarageVehicleID, drive-in flag and three zeros filled after) - only feeds the
// garage machine, which drives on traffic lanes (none at a pad). And the script-side helpers
// this feature could lean on are unreliable in a modded launch: the TweakDB natives' runtime
// wrappers (TweakDBInterface.GetVehicleRecord, TDBID.Create, ...) carry unbound native
// pointers and crash the game at the call, and GarageVehicleID.Resolve leaves recordID zero
// when its own record check (GetRecordHandle) misses (docs section 4).
//
// So the spawn is game::VehicleSystem::RequestNewVehicle(WorldTransform const&, TweakDBID,
// red::FixedSizeFunction<void(EntityStub*),64,8> const&): it prepares an entity id and hands the
// record to the stub set through the VehicleSystem's own wrapper. The record comes from the
// player's unlocked vehicles (the garage's own list), and the callback - 64 bytes of storage
// plus the erased dispatcher at +64 - is this class's own (FlightCarSummon.cpp): at stub
// materialization the machinery calls the dispatcher's [0] unconditionally (a zeroed callback
// crashed that way) and [0] is where the spawned entity's id lands.
//
// The function resolves by its RED4ext address hash, and the call checks that the live VehicleSystem
// vtable holds it before calling; a missing hash or no matching entry = false and the summon stays
// vanilla (which refuses at a pad rather than crash).
#include <RED4ext/Common.hpp>
#include <RED4ext/NativeTypes.hpp>
#include <RED4ext/Scripting/Natives/entEntityID.hpp>
#include <RedLib.hpp>

struct FlightCarSummon : RED4ext::IScriptable {
  // Spawns the vehicle aRecord stands for at (aX, aY, aZ), yaw in degrees - the pads' heading
  // convention, +Y turned by it, CCW. False when the system is not there, the record is not a
  // TweakDB record or the vtable slot is missing. The spawn's entity is not returned here:
  // LastSpawnEntity hands it to the summon machine's tick when the stub materializes.
  static bool SpawnVehicleAt(RED4ext::TweakDBID aRecord, float aX, float aY, float aZ, float aYaw);

  // The entity id of the last vehicle this class spawned, from its callback's stub; empty
  // (zero) until one materializes. The summon machine's tick reads it to find its vehicle.
  static RED4ext::ent::EntityID LastSpawnEntity();

  // The entity id of the player's car V was last in, when the save just loaded brought it back
  // (Hooks/GarageComponent_OnAttach.cpp); empty when there is none.
  static RED4ext::ent::EntityID LoadedCar();

  // Whether the Autopilot can take a summoned vehicle and put it down: its mode on and Land at Destination on
  // (the player's Mod Settings, Flight::AutopilotPlayer). Asked before a spawn, since a vehicle spawned in the
  // air that the Autopilot will not land can only be dropped.
  static bool AutopilotLands();

  // Whether the flight flags let V fly this vehicle record: what VehicleObject.CanEnterFlight answers for a car,
  // and with aWhitelistOnly (Flight Availability) its canEnterFlight set to true too. Asked before a spawn, when
  // there is no car to ask.
  static bool RecordCanFly(RED4ext::TweakDBID aRecord, bool aWhitelistOnly);
  // A vehicle that cannot be V's active one (canBeActiveVehicle false): a service the game runs, the Delamain taxi
  // of the vehicle menu. Read in C++, as RecordCanFly is, since script's TweakDB natives can crash in summon flows.
  static bool IsServiceVehicle(RED4ext::TweakDBID aRecord);

  // How many times script has asked the garage for a car (VehicleSystem's SpawnActivePlayerVehicle and
  // SpawnPlayerVehicle), or -1 when the hooks that count them are not attached
  // (Hooks/VehicleSystem_SpawnPlayerVehicle.cpp).
  static int32_t GarageSpawnCalls();
  RTTI_IMPL_TYPEINFO(FlightCarSummon);
  RTTI_IMPL_ALLOCATOR();
};

RTTI_DEFINE_CLASS(FlightCarSummon, {
  RTTI_METHOD(SpawnVehicleAt);
  RTTI_METHOD(LastSpawnEntity);
  RTTI_METHOD(LoadedCar);
  RTTI_METHOD(AutopilotLands);
  RTTI_METHOD(RecordCanFly);
  RTTI_METHOD(IsServiceVehicle);
  RTTI_METHOD(GarageSpawnCalls);
});