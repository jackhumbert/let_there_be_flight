#include "Utils/FlightModule.hpp"
#include <RED4ext/Scripting/Natives/vehiclePhysics.hpp>
#include <RED4ext/Scripting/Natives/vehicleCollisions.hpp>
#include <RED4ext/Scripting/Natives/Generated/vehicle/BaseObject.hpp>
#include <RED4ext/Scripting/Natives/Generated/vehicle/CarBaseObject.hpp>
#include <RED4ext/Common.hpp>
#include <spdlog/spdlog.h>
#include "VehiclePhysicsUpdate.hpp"
#include "Flight/Component.hpp"

#include "VehicleSpeedUnlimiter.hpp"
#include "RigidBodyStep.hpp"
#include "Audio/Acoustics/LiveRays.hpp"
#include <queue>

// void vehicle::WheelSuspensionBase::ApplyAllResistances(float)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 2526549425, WheelSuspensionBase_ApplyAllResistances, 
    RED4ext::vehicle::WheeledPhysics *self, float deltaTime) {
  auto physicsData = self->parent->physicsData;
  auto velocity = physicsData->velocity;
  auto X = velocity.X;
  auto Y = velocity.Y;
  auto Z = velocity.Z;
  auto speedSquared = (float)((float)(X * X) + (float)(Y * Y)) + (float)(Z * Z);
  // only need to apply air resistance when speed is >= 100.0
  if (_fdclass(speedSquared) != 1 && speedSquared >= 10000.0) {
    self->ApplyAirResistance(velocity, deltaTime);
    self->ApplyLowSpeedResistances(velocity, deltaTime);
  }
  WheelSuspensionBase_ApplyAllResistances_Original(self, deltaTime);
}

// vehicle::RigidBody::ApplyImpulse and ApplyAngularImpulse (2.5: hashes 611586815, 3303544265) add to the rigid
// body's force and torque, which Recalculate folds into the velocity. Their hooks dropped every impulse while
// flying. Patch 2.51 inlined them into their callers, so each caller is wrapped in an ImpulseGuard::Scope instead.
// Not wrapped: vehicle::Solver::SolveContacts, whose linear push and scaled torque got past the old hooks too, and
// the callers already skipped while flying (ApplyAntiSwaybarForce, DrivingForcesHelper::Apply below).
namespace {
thread_local ImpulseGuard::Scope *openScope = nullptr;
}

ImpulseGuard::Scope::Scope(RED4ext::vehicle::BaseObject *aVehicle) {
  if (!aVehicle || !aVehicle->physicsData) {
    return;
  }
  auto fc = FlightComponent::Get(aVehicle);
  if (!fc || !fc->active) {
    return;
  }
  rigidBody = aVehicle->physicsData;
  force = rigidBody->force;
  torque = rigidBody->torque;
  outer = openScope;
  openScope = this;
}

ImpulseGuard::Scope::~Scope() {
  if (!rigidBody) {
    return;
  }
  rigidBody->force = force;
  rigidBody->torque = torque;
  openScope = outer;
}

void ImpulseGuard::BeforeRecalculate(RED4ext::vehicle::PhysicsData *aRigidBody) {
  bool dropped = false;
  for (auto scope = openScope; scope; scope = scope->outer) {
    if (scope->rigidBody != aRigidBody) {
      continue;
    }
    if (!dropped) {
      aRigidBody->force = scope->force;
      aRigidBody->torque = scope->torque;
      dropped = true;
    }
    // folded into the velocity now: nothing of it to put back when the scope closes
    scope->force = RED4ext::Vector3();
    scope->torque = RED4ext::Vector3();
  }
}

// void vehicle::WheelSuspensionBase::ApplySpringForce(float, uint32_t, Wheel const &, WheelRuntimeData &, float)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 842735857, WheelSuspensionBase_ApplySpringForce,
                          RED4ext::vehicle::WheeledPhysics *self, float a2, uint32_t wheelIndex, void *wheel,
                          void *runtimeData, float a6) {
  ImpulseGuard::Scope guard(self->parent);
  WheelSuspensionBase_ApplySpringForce_Original(self, a2, wheelIndex, wheel, runtimeData, a6);
}

// void vehicle::BaseObject::OnPhysicalImpulseEvent(ent::events::PhysicalImpulseEvent const &)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 3222806751, BaseObject_OnPhysicalImpulseEvent,
                          RED4ext::vehicle::BaseObject *self, void *event) {
  ImpulseGuard::Scope guard(self);
  BaseObject_OnPhysicalImpulseEvent_Original(self, event);
}

// void vehicle::WaterControl::Update(float), its vehicle first
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 376180158, WaterControl_Update, RED4ext::vehicle::BaseObject **self,
                          float deltaTime) {
  ImpulseGuard::Scope guard(*self);
  WaterControl_Update_Original(self, deltaTime);
}

// void vehicle::AirControl::Update(float), its vehicle first. (AirControl::ApplyImpulse itself has callers that
// keep registers across the call, which a hook would not.)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 4131392727, AirControl_Update, RED4ext::vehicle::BaseObject **self,
                          float deltaTime) {
  ImpulseGuard::Scope guard(*self);
  AirControl_Update_Original(self, deltaTime);
}

// void game::VehicleDestruction::Wheel::ProcessHit(Vector3 const &, Vector3 const &, vehicle::BaseObject *,
//   uint32_t, WeakHandle<game::Object>, float)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 1101212268, VehicleDestructionWheel_ProcessHit, void *self,
                          RED4ext::Vector3 *a2, RED4ext::Vector3 *a3, RED4ext::vehicle::BaseObject *vehicle,
                          uint32_t a5, void *instigator, float a7) {
  ImpulseGuard::Scope guard(vehicle);
  VehicleDestructionWheel_ProcessHit_Original(self, a2, a3, vehicle, a5, instigator, a7);
}

// void vehicle::TankSuspension::QuerySprings(float)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 2778927400, TankSuspension_QuerySprings,
                          RED4ext::vehicle::WheeledPhysics *self, float deltaTime) {
  ImpulseGuard::Scope guard(self->parent);
  TankSuspension_QuerySprings_Original(self, deltaTime);
}

// void vehicle::BaseObject::FixedUpdate(FixedUpdateContext const &, tick::Info const &)
// IntegrateMotion was inlined here (RigidBodyStep.hpp). FixedUpdate_PostSolve below puts back what the step's
// integration held; this is for vehicles whose physics has no FixedUpdate_PostSolve.
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 2899975327, BaseObject_FixedUpdate, RED4ext::vehicle::BaseObject *self,
                          void *context, void *info) {
  BaseObject_FixedUpdate_Original(self, context, info);
  RigidBodyStep::EndIntegrate(self->physicsData);
}

// where driverHelpers are processed
// void vehicle::WheelSuspensionBase::FixedUpdate_PostSolve(float)
// vehicleWheeledPhysics::sub_58
/// @hash 3281786499
// uintptr_t __fastcall WheelSuspensionBase_FixedUpdate_PostSolve(RED4ext::vehicle::WheeledPhysics *, float);

// void vehicle::WheelSuspensionBase::FixedUpdate_PostSolve(float)
REGISTER_FLIGHT_HOOK_HASH(uintptr_t __fastcall, 3281786499, WheelSuspensionBase_FixedUpdate_PostSolve, RED4ext::vehicle::WheeledPhysics *p, float deltaTime) {
  // the next thing BaseObject::FixedUpdate does after the integration inlined there
  if (p->parent) {
    RigidBodyStep::EndIntegrate(p->parent->physicsData);
  }
  auto fc = FlightComponent::Get(p->parent);
  if (fc) {
    auto size = p->driveHelpers.size;
    if (fc->active) {
      p->driveHelpers.size = 0;
    }
    auto result = WheelSuspensionBase_FixedUpdate_PostSolve_Original(p, deltaTime);
    p->driveHelpers.size = size;
    // the echoes' near rays through the scene, from where the game runs its own wheel raycasts
    Acoustics::CastLiveRays(fc);
    return result;
  } else {
    return WheelSuspensionBase_FixedUpdate_PostSolve_Original(p, deltaTime);
  }
}

// disables angular damping
//REGISTER_FLIGHT_HOOK(void __fastcall, vehiclePhysicsData_AddTorque,
//    RED4ext::vehicle::PhysicsData *a1, RED4ext::Vector3 *torque) {
//  auto fc = FlightComponent::Get(a1->vehicle);
//  if (fc && fc->active) {
//    return;
//  } else {
//    vehiclePhysicsData_AddTorque_Original(a1, torque);
//  }
//}

// vehicle->sub_2A8
// void vehicle::CarBaseObject::AdjustSplineTransformToRoad(Transform &, float, float)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 1414536155, CarBaseObject_AdjustSplineTransformToRoad, 
    RED4ext::vehicle::CarBaseObject *a1, RED4ext::Transform *a2, float a3, float a4) {
  auto fc = FlightComponent::Get(a1);
  if (fc && fc->active) {
    return;
  }
  CarBaseObject_AdjustSplineTransformToRoad_Original(a1, a2, a3, a4);
}

// void vehicle::CarSuspension::UpdateAnimVars(float)
REGISTER_FLIGHT_HOOK_HASH(uintptr_t __fastcall, 2879787320, CarSuspension_UpdateAnimVars, RED4ext::vehicle::CarPhysics *a1,
                     float timeDelta) {
  auto fc = FlightComponent::Get(a1->parent);
  if (fc) {
    auto rtti = RED4ext::CRTTISystem::Get();
    auto fcc = rtti->GetClass("FlightComponent");
    auto rollProp = fcc->GetProperty("roll");
    if (fc->active) {
      a1->parent->input.turnInput = rollProp->GetValue<float>(fc);
    }
  }
  return CarSuspension_UpdateAnimVars_Original(a1, timeDelta);
}

// void vehicle::BikeSuspension::UpdateAnimVars(float)
REGISTER_FLIGHT_HOOK_HASH(uintptr_t __fastcall, 3191280029, BikeSuspension_UpdateAnimVars, RED4ext::vehicle::BikePhysics *a1, float timeDelta) {
  auto fc = FlightComponent::Get(a1->parent);
  if (fc && fc->active) {
    a1->parent->input.turnInput = 0.0;
    a1->turnRate = 0.0;
    a1->tiltControlEnabled = 0;
  } else {
    a1->tiltControlEnabled = 1;
  }
  auto og = BikeSuspension_UpdateAnimVars_Original(a1, timeDelta);
  // UpdateAnimValueForCName(a1->parent3, "throttle", 0.0);
  return og;
}

//// hopefully stop wheel effects
//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleUnk570_ProcessEffects, RED4ext::vehicle::Unk570 *unk570,
//                     unsigned int wheelIndex, RED4ext::vehicle::Unk570::Unk40 *unk40, float deltaTime) {
//  auto fc = FlightComponent::Get(unk570->vehicle);
//  if (fc && fc->active) {
//
//  } else {
//    vehicleUnk570_ProcessEffects_Original(unk570, wheelIndex, unk40, deltaTime);
//  }
//}
//
//// hopefully stop wheel effects somewhere else
//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleUnk570_UpdateEffectsBlackboard, RED4ext::vehicle::Unk570 *unk570,
//                     unsigned int wheelCount) {
//  auto fc = FlightComponent::Get(unk570->vehicle);
//  if (fc && fc->active) {
//
//  } else {
//    vehicleUnk570_UpdateEffectsBlackboard_Original(unk570, wheelCount);
//  }
//}

//#include <RED4ext/Scripting/Natives/Generated/game/GameAudioSystem.hpp>
//
//void RED4ext::game::GameAudioSystem::UpdateParameter(int *audioReference, CName parameterName, float parameterValue) {
//  RelocFunc<decltype(&RED4ext::game::GameAudioSystem::UpdateParameter)> call(gameGameAudioSystem_UpdateParameter_Addr);
//  return call(audioReference, parameterName, parameterValue);
//}


//REGISTER_FLIGHT_HOOK(RED4ext::vehicle::Unk570::FxLookup *__fastcall, vehicleUnk570_GetFxForMaterial,
//                     RED4ext::vehicle::Unk570 *unk570, RED4ext::CName material, char isBackWheel) {
//  auto og = vehicleUnk570_GetFxForMaterial_Original(unk570, material, isBackWheel);
//  auto fc = FlightComponent::Get(unk570->vehicle);
//  if (fc && fc->active && fc->configuration) {
//    auto ng = new RED4ext::vehicle::Unk570::FxLookup();
//
//    ng->skid_marks_particle = fc->configuration.instance->particleEffect;
//    ng->skid_marks_decal = fc->configuration.instance->decalEffect;
//
//    ng->tire_tracks_particle = fc->configuration.instance->particleEffect;
//    ng->tire_tracks_decal = fc->configuration.instance->decalEffect;
//
//    ng->wet_skid_marks_particle = fc->configuration.instance->particleEffect;
//    ng->wet_skid_marks_decal = fc->configuration.instance->decalEffect;
//
//    ng->wet_tire_tracks_particle = fc->configuration.instance->particleEffect;
//    ng->wet_tire_tracks_decal = fc->configuration.instance->decalEffect;
//
//    ng->rain_skid_marks_particle = fc->configuration.instance->particleEffect;
//    ng->rain_skid_marks_decal = fc->configuration.instance->decalEffect;
//
//    ng->rain_tire_tracks_particle = fc->configuration.instance->particleEffect;
//    ng->rain_tire_tracks_decal = fc->configuration.instance->decalEffect;
//
//    return ng;
//  } else {
//    return og;
//  }
//}
//
//REGISTER_FLIGHT_HOOK(RED4ext::vehicle::Unk570::SmearFxLookup *__fastcall, vehicleUnk570_GetSmearFxForMaterial,
//                     RED4ext::vehicle::Unk570 *unk570, RED4ext::CName material, char isBackWheel) {
//  auto og = vehicleUnk570_GetSmearFxForMaterial_Original(unk570, material, isBackWheel);
//  auto fc = FlightComponent::Get(unk570->vehicle);
//  if (fc && fc->active && fc->configuration) {
//    auto ng = new RED4ext::vehicle::Unk570::SmearFxLookup();
//
//    ng->skid_marks_decal = fc->configuration.instance->decalEffect.resource.path;
//    ng->tire_tracks_decal = fc->configuration.instance->decalEffect.resource.path;
//
//    return ng;
//  } else {
//    return og;
//  }
//}

// could be used to adjust the sound events? maybe
//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleUnk580_Update, RED4ext::vehicle::Unk580* unk580, __int64 a2, float a3, uint64_t *a4) {
//  auto fc = FlightComponent::Get(unk580->vehicle);
//  if (fc && fc->active) {
//    //unk580->player_audio_resource_metadata->generalData.skid = "v_car_dst_default_scrape_start";
//
//    //unk580->player_audio_resource_metadata->generalData.skid = "ph_metal_barrel_solid_roll";
//    unk580->player_audio_resource_metadata->collisionCooldown = 0.1;
//    //std::queue<RED4ext::CName> starts, stops;
//    //for (auto &event : unk580->player_audio_resource_metadata->wheelData.wheelStartEvents) {
//    //  starts.push(event);
//    //  event = "ph_metal_car";
//    //  //event = "ph_metal_barrel_solid_roll";
//    //}
//    //for (auto &event : unk580->player_audio_resource_metadata->wheelData.wheelStopEvents) {
//    //  stops.push(event);
//    //  event = "ph_metal_car";
//    //  //event = "ph_metal_barrel_solid_roll";
//    //}
//
//    vehicleUnk580_Update_Original(unk580, a2, a3, a4);
//
//    //for (auto &event : unk580->player_audio_resource_metadata->wheelData.wheelStartEvents) {
//    //  event = starts.front();
//    //  starts.pop();
//    //}
//    //for (auto &event : unk580->player_audio_resource_metadata->wheelData.wheelStopEvents) {
//    //  event = stops.front();
//    //  stops.pop();
//    //}
//
//    //unk580->player_audio_resource_metadata->generalData.skid = "veh_wheel_skid";
//  } else {
//    unk580->player_audio_resource_metadata->collisionCooldown = 0.5;
//    vehicleUnk580_Update_Original(unk580, a2, a3, a4);
//  }
//}


//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleUnk580_UpdateEvents, 
//  RED4ext::vehicle::Unk580 *unk580, RED4ext::vehicle::WheelUpdate *update, __int64 a2) {
//  auto fc = FlightComponent::Get(unk580->vehicle);
//  if (fc && fc->active) {
//  } else {
//    vehicleUnk580_UpdateEvents(unk580, update, a2);
//  }
//}

// prevents wheels from adding torque/etc
//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleWheeledPhysics_SomethingWheelRayTrace,
//    RED4ext::vehicle::WheeledPhysics *physics, unsigned __int8 index) {
//  auto fc = FlightComponent::Get(physics->parent);
//  if (fc && fc->active) {
//    for (int i = 0; i < physics->unkD10->numWheels; i++) {
//      auto wheel = physics->unkD10->wheel[i];
//      wheel.unk8C = RED4ext::Vector3(INFINITY, INFINITY, INFINITY);
//      wheel.unkA0.position.X = INFINITY;
//      wheel.unkA0.position.Y = INFINITY;
//      wheel.unkA0.position.Z = INFINITY;
//      wheel.unkA0.position.W = 0.0;
//      wheel.unkA0.orientation = RED4ext::Quaternion(0.0, 0.0, 0.0, 1.0);
//      wheel.physMaterial.hash = 0;
//      wheel.unkC0[0] = 0x00000000;
//      wheel.unkC0[1] = 0x00000000;
//      wheel.unkC0[2] = 0xffffffff;
//      wheel.unkC0[3] = 0x00000000;
//      wheel.unkC0[4] = 0xffffffff;
//      wheel.unkD4 = 0;
//      wheel.unkD8 = 0x00030000;
//      wheel.unkCF0 = false;
//      wheel.unkCF8 = INFINITY;
//      wheel.relatedToAir = INFINITY;
//    }
//    for (int i = 0; i < physics->insert2Count; i++) {
//      physics->insert2[i].worldPosition.X = 0.0;
//      physics->insert2[i].worldPosition.Y = 0.0;
//      physics->insert2[i].worldPosition.Z = 0.0;
//      physics->insert2[i].unk0C.X = 0.0;
//      physics->insert2[i].unk0C.Y = 0.0;
//      physics->insert2[i].unk18 = 0.0;
//      physics->insert2[i].unk110 = 0.0;
//      physics->insert2[i].unk118 = 0.0;
//      physics->insert2[i].unk11C = 0.0;
//      physics->insert2[i].unk120 = 0.0;
//      physics->insert2[i].unk150 = INFINITY;
//      physics->insert2[i].unk154 = INFINITY;
//      physics->insert2[i].unk158 = INFINITY;
//      physics->insert2[i].unk15C = 0.0;
//      physics->insert2[i].unk160 = 0.0;
//    }
//
//    physics->unkAC = 0xFFFFFFFF;
//    physics->wheelsNeedUpdate = 0;
//    physics->unkC40 = 0.0;
//  } else {
//    vehicleWheeledPhysics_SomethingWheelRayTrace_Original(physics, index);
//  }
//}


//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleWheeledPhysics_Update, RED4ext::vehicle::WheeledPhysics *physics) {
//  auto fc = FlightComponent::Get(physics->parent);
//  if (fc && fc->active) {
//    //physics->isMoving = true;
//  }
//  vehicleWheeledPhysics_Update_Original(physics);
//  //if (fc && fc->active) {
//  //  physics->isMoving = 1;
//  //  physics->unkAC = -1;
//  //  physics->unkB0 = 0.0;
//  //  physics->unkA4 = -INFINITY;
//  //}
//}

// disables tire torque & friction
// void vehicle::DrivingForcesHelper::Apply(float)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 1989218322, DrivingForcesHelper_Apply,
    uint64_t *a1, float a2) {
  auto physics = (RED4ext::vehicle::WheeledPhysics *)a1[2];
  if (physics->parent) {
    auto fc = FlightComponent::Get(physics->parent);
    if (fc && fc->active) {
      return;
    }
  }
  DrivingForcesHelper_Apply_Original(a1, a2);
}

// disables tire friction
// void vehicle::WheelSuspensionBase::ApplyAntiSwaybarForce(vehicle::CarWheel, vehicle::CarWheel, float, math::Transform const &)
REGISTER_FLIGHT_HOOK_HASH(void __fastcall, 2268865059, WheelSuspensionBase_ApplyAntiSwaybarForce,
    RED4ext::vehicle::WheeledPhysics *physics, unsigned __int8 rearWheelIndex, unsigned __int8 frontWheelIndex, float a4, RED4ext::Transform *transform) {
  if (physics->parent) {
    auto fc = FlightComponent::Get(physics->parent);
    if (fc && fc->active) {
      vehicle::RigidBody_Recalculate(physics->parent->physicsData);
      return;
    }
  }
  WheelSuspensionBase_ApplyAntiSwaybarForce_Original(physics, rearWheelIndex, frontWheelIndex, a4, transform);
}

//REGISTER_FLIGHT_HOOK(void __fastcall, vehicleUnk588_UpdateTransform, RED4ext::vehicle::Unk588 * unk588, RED4ext::Transform * transform) {
//  ;
//  vehicleUnk588_UpdateTransform_Original(unk588, transform);
//  ;
//}