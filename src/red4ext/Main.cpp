#include "Audio/FlightAudio.hpp"
#include "Audio/FmodHelper.hpp"
#include "Utils/Utils.hpp"
#include "Utils/FlightModule.hpp"
#include "stdafx.hpp"
#include <InputLoader.hpp>
#include <RED4ext/Api/Sdk.hpp>
#include <RED4ext/InstanceType.hpp>
#include <RED4ext/Common.hpp>
#include <RED4ext/RTTITypes.hpp>
#include <RED4ext/Version.hpp>
#include <RedLib.hpp>
#include <iostream>
#include <CyberpunkMod.hpp>

#include <ArchiveXL.hpp>
#include <TweakXL.hpp>
#include "GameModFolders.hpp"
#include "Audio/Wwise/WwiseSpike.hpp"
#include "Flight/FlightDeveloperSettings.hpp"
#include "Flight/FlightSettingsLink.hpp"
#include "Navigation/Blockers.hpp"
#include "Navigation/Boundaries.hpp"
#include "Navigation/Gates.hpp"
#include "Navigation/Helipads.hpp"
#include "Navigation/NavMap.hpp"
#include "Navigation/Roads.hpp"
#include <RED4ext/ResourceDepot.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <libloaderapi.h>
#include <map>
#include <string>
#include <winbase.h>

using Query_t = void (*)(RED4ext::PluginInfo *);

enum EDependencyStatus {
  FoundWithCorrectVersion = 0,
  FoundWithIncorrectVersion = 1,
  FoundCouldNotBeQueried = 2,
  FoundNoVersion = 3,
  NotFound = 4
};

// The version and file of each dependency found too old, for the popup: a user with the newest release
// installed has an older copy loaded from somewhere else, and only the path tells them where.
std::map<std::wstring, std::wstring> g_tooOld;

EDependencyStatus HasDependency(const wchar_t *name, RED4ext::SemVer minVersion) {
  Query_t query;
  RED4ext::PluginInfo pluginInfo;
  auto handle = GetModuleHandle(name);
  if (!handle) {
    SetDllDirectory((Utils::GetRootDir() / "red4ext" / "plugins" / name).c_str());
    handle = LoadLibrary(name);
  }
  if (handle) {
    if (minVersion > RED4EXT_SEMVER(0, 0, 0)) {
      query = reinterpret_cast<Query_t>(GetProcAddress(handle, "Query"));
      if (query) {
        query(&pluginInfo);
        if (pluginInfo.version >= minVersion) {
          spdlog::info(L"{} found with version: {}", name, std::to_wstring(pluginInfo.version));
          return FoundWithCorrectVersion;
        } else {
          wchar_t path[MAX_PATH] = {};
          GetModuleFileNameW(handle, path, MAX_PATH);
          spdlog::warn(L"{} found, but wrong version: {} ({})", name, std::to_wstring(pluginInfo.version), path);
          g_tooOld[name] = L" (found v" + std::to_wstring(pluginInfo.version) + L": " + path + L")";
          return FoundWithIncorrectVersion;
        }
      } else {
        spdlog::warn(L"{} found, but could not be queried for version", name);
        return FoundCouldNotBeQueried;
      }
    } else {
      spdlog::info(L"{} found", name);
      return FoundNoVersion;
    }
  } else {
    spdlog::warn(L"{} not found", name);
    return NotFound;
  }
}

RED4EXT_C_EXPORT void RED4EXT_CALL RegisterTypes() {
  spdlog::info("Registering classes & types");
  FlightModuleFactory::GetInstance().RegisterTypes();
}

RED4EXT_C_EXPORT void RED4EXT_CALL PostRegisterTypes() {
  spdlog::info("Registering functions");

  FlightModuleFactory::GetInstance().PostRegisterTypes();

  RED4ext::CRTTISystem::Get()->RegisterScriptName("entBaseCameraComponent", "BaseCameraComponent");

  // auto rtti = RED4ext::CRTTISystem::Get();

  // auto gamePSMVehicleEnum = rtti->GetEnum("gamePSMVehicle");
  // gamePSMVehicleEnum->hashList.PushBack("Flight");
  // gamePSMVehicleEnum->valueList.PushBack(8);
  // gamePSMVehicleEnum->hashList.PushBack("FlightDriverCombat");
  // gamePSMVehicleEnum->valueList.PushBack(9);
}

bool loaded = false;
bool builtInArchives = false;
RED4ext::PluginHandle pluginHandle;

// The nav map built into this DLL as resource NAVMAP (RCDATA, from the build's navmap.rc), if it
// has one.
bool LoadEmbeddedNavMap() {
  HMODULE self = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&LoadEmbeddedNavMap), &self)) {
    return false;
  }
  HRSRC info = FindResourceW(self, L"NAVMAP", MAKEINTRESOURCEW(10)); // RT_RCDATA
  HGLOBAL data = info ? LoadResource(self, info) : nullptr;
  const uint8_t *bytes = data ? static_cast<const uint8_t *>(LockResource(data)) : nullptr;
  if (!bytes) {
    return false;
  }
  std::vector<uint8_t> copy(bytes, bytes + SizeofResource(self, info));
  return Navigation::NavMap::Get().Load(std::move(copy), "navmap (embedded)");
}

// After initialization: report whether our archive got mounted (a file only it contains), so logs show
// whether the built-in loader / ArchiveXL actually picked it up
bool OnInitializationExit(RED4ext::CGameApplication *aApp) {
  auto depot = RED4ext::ResourceDepot::Get();
  auto mounted = depot && depot->ResourceExists("user\\jackhumbert\\localization\\let_there_be_flight.en-us.json");
  spdlog::info("Archive mounted: {} (via {})", mounted, builtInArchives ? "built-in mod loader" : "ArchiveXL");
  // other mods' landing pads, now that their archives are mounted: the pads join the list, their decks the nav map
  auto solids = Navigation::Helipads::Get().ActivateExtra(
      [depot](const std::string &aResource) { return depot && depot->ResourceExists(aResource.c_str()); });
  if (!solids.empty()) {
    Navigation::NavMap::Get().SetSolids(std::move(solids));
  }

  // One value per kind of entry the tweaks create: a new typed flat and a field on a cloned record
  // Read the flats directly: calling the static TweakDBInterface natives through ExecuteFunction crashes on 2.5
  auto tweakDB = RED4ext::TweakDB::Get();
  RED4ext::CString typeName;
  tweakDB->TryGetValue(RED4ext::TweakDBID("playerStateMachine.VehicleFlight.typeName"), typeName);
  RED4ext::CName actionName;
  tweakDB->TryGetValue(RED4ext::TweakDBID("DeviceAction.FlightMalfunction.actionName"), actionName);
  spdlog::info("Tweaks applied: typeName='{}' actionName='{}'", typeName.c_str(), actionName.ToString());
  // without a sound backend the mod flies silent (Out logs why); the state's result is not read by RED4ext
  FlightAudio::Load(aApp);
  return true;
}

RED4EXT_C_EXPORT bool RED4EXT_CALL Main(RED4ext::PluginHandle aHandle, RED4ext::EMainReason aReason,
                                        const RED4ext::Sdk *aSdk) {
  switch (aReason) {
  case RED4ext::EMainReason::Load: {
    pluginHandle = aHandle;

    Utils::CreateLogger();
    spdlog::info("Starting up Let There Be Flight {}", MOD_VERSION_STR);
    auto ptr = GetModuleHandle(nullptr);
    spdlog::info("Base address: {}", fmt::ptr(ptr));
    auto modPtr = aHandle;
    spdlog::info("Mod address: {}", fmt::ptr(modPtr));

    auto scriptsFolder = Utils::GetRootDir() / "r6" / "scripts" / "let_there_be_flight";
    if (std::filesystem::exists(scriptsFolder)) {
      spdlog::info("Deleting old scripts folder");
      std::filesystem::remove_all(scriptsFolder);
    }
    auto tweaks = Utils::GetRootDir() / "r6" / "tweaks" / "let_there_be_flight.yaml";
    if (std::filesystem::exists(tweaks)) {
      spdlog::info("Deleting old tweaks");
      std::filesystem::remove_all(tweaks);
    }
    auto archive = Utils::GetRootDir() / "archive" / "pc" / "mod" / "let_there_be_flight.archive";
    if (std::filesystem::exists(archive)) {
      spdlog::info("Deleting old archive");
      std::filesystem::remove_all(archive);
    }
    auto archiveXL = Utils::GetRootDir() / "archive" / "pc" / "mod" / "let_there_be_flight.archive.xl";
    if (std::filesystem::exists(archiveXL)) {
      spdlog::info("Deleting old archive.xl");
      std::filesystem::remove_all(archiveXL);
    }
    auto inputXML = Utils::GetRootDir() / "r6" / "input" / "let_there_be_flight.xml";
    if (std::filesystem::exists(inputXML)) {
      spdlog::info("Deleting old xml");
      std::filesystem::remove_all(inputXML);
    }

    // Input Loader reports its real version from v0.2.4 on (the releases before it all said 0.1.1), and
    // v0.2.4 is the first that reads game 2.5's input xmls
    auto inputLoader_version = RED4EXT_SEMVER(0, 2, 4); // requirements.md, CMakeLists.txt
    // the first ArchiveXL that puts mods' text back after the game's mod.io reload, and the first TweakXL for
    // game 2.51 (requirements.md, CMakeLists.txt)
    auto archiveXL_version = RED4EXT_SEMVER(1, 29, 2);
    auto tweakXL_version = RED4EXT_SEMVER(1, 13, 0);
    // Mod Settings before 0.2.39 closes game 2.51 before the main menu when a mod has key binding settings
    auto modSettings_version = RED4EXT_SEMVER(0, 2, 39);

    auto has_inputLoader = HasDependency(L"input_loader", inputLoader_version) == FoundWithCorrectVersion;
    auto archiveXL_status = HasDependency(L"ArchiveXL", archiveXL_version);
    auto has_archiveXL = archiveXL_status == FoundWithCorrectVersion;
    // Tweaks always go through TweakXL: the 2.5 built-in TweakDB loader can't create the new typed flats
    // LTBF needs ({"$type", "$value"} on a new flat dereferences a failed type lookup and crashes)
    auto has_tweakXL = HasDependency(L"TweakXL", tweakXL_version) == FoundWithCorrectVersion;

    // ArchiveXL when it is installed, otherwise the game's built-in mod loader (2.5+), which mounts the
    // archive and reads let_there_be_flight.archive.json from the plugin folder. Not for an ArchiveXL that is too
    // old: 1.29.0 and 1.29.1 turn the built-in loader off, so the popup asks for the update instead
    if (archiveXL_status == NotFound) {
      builtInArchives =
          GameModFolders::Register(aSdk, aHandle, Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight");
      has_archiveXL = builtInArchives;
    }
    spdlog::info("Archive loaded by {}", builtInArchives ? "the game's built-in mod loader" : "ArchiveXL");
    // optional, so just test for incorrect version
    auto has_modSettings = HasDependency(L"mod_settings", modSettings_version) != FoundWithIncorrectVersion;

    if (!has_inputLoader || !has_archiveXL || !has_tweakXL || !has_modSettings) {
      spdlog::error("Dependencies not met - game will load without Let There Be Flight");
      auto message = fmt::format(
        L"The following Let There Be Flight requirements were not met:\n\n{}{}{}{}\nPlease ensure the mods above are installed/up-to-date.",
                      has_inputLoader ? L"" : L"* Input Loader v" + std::to_wstring(inputLoader_version) + L"+" + g_tooOld[L"input_loader"] + L"\n",
                      has_archiveXL ? L"" : L"* ArchiveXL v" + std::to_wstring(archiveXL_version) + L"+" + g_tooOld[L"ArchiveXL"] + L"\n",
                      has_tweakXL ? L"" : L"* TweakXL v" + std::to_wstring(tweakXL_version) + L"+" + g_tooOld[L"TweakXL"] + L"\n",
                      has_modSettings ? L"" : L"* Mod Settings v" + std::to_wstring(modSettings_version) + L"+" + g_tooOld[L"mod_settings"] + L"\n");
      MessageBoxW(nullptr, message.c_str(), L"Let There Be Flight requirements could not be found",
                  MB_SYSTEMMODAL | MB_ICONERROR);
      if (builtInArchives) {
        GameModFolders::Unregister(aSdk, aHandle);
      }
      return false;
    }

    // developer settings (Flight/DeveloperSettings.hpp); releases ship no developer.ini
    FlightDeveloperSettings::LoadFile(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "developer.ini");
    // the C++ modes' Mod Settings (Flight/Settings.hpp), when Mod Settings is installed
    FlightSettingsLink::Register();

    aSdk->scripts->Add(aHandle, L"packed.reds");
    aSdk->scripts->Add(aHandle, L"module.reds");
    aSdk->scripts->Add(aHandle, L"api.reds");
    InputLoader::Add(aHandle, L"inputs.xml");
    TweakXL::RegisterTweak(aHandle, MOD_PACKED_NATIVE_TWEAKS_FILENAME);
    TweakXL::RegisterTweak(aHandle, MOD_PACKED_YAML_TWEAKS_FILENAME);
    if (!builtInArchives) {
      ArchiveXL::RegisterArchive(aHandle, "let_there_be_flight.archive");
    }

    // the nav map is embedded in the plugin (one file fewer to ship: CMakeLists.txt, LTBF_NAVMAP_EMBED);
    // a navmap.bin next to it is the fallback, for a plugin built without one
    if (!LoadEmbeddedNavMap()) {
      Navigation::NavMap::Get().Load(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "navmap.bin");
    }
    Navigation::Helipads::Get().Load(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "helipads.tsv");
    Navigation::Helipads::Get().LoadExtra(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "pads");
    Navigation::Gates::Get().Load(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "gates.tsv");
    // the areas the game keeps the player out of, laid over the nav map once the player is attached
    // (FlightBoundariesSystem in src/redscript/Navigation/FlightBoundaries.reds)
    Navigation::Boundaries::Get().Load(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "boundaries.tsv");
    Navigation::Blockers::Get().Load(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "blockers.txt");
    Navigation::Roads::Get().Load(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "roads.tsv");
    Navigation::Blockers::Get().LoadHidden(Utils::GetRootDir() / "red4ext" / "plugins" / "let_there_be_flight" / "hidden_nodes.txt");

    RED4ext::RTTIRegistrator::Add(RegisterTypes, PostRegisterTypes);
    Engine::RTTIRegistrar::RegisterPending();
    Red::TypeInfoRegistrar::RegisterDiscovered();

    RED4ext::GameState initState;
    initState.OnEnter = nullptr;
    initState.OnUpdate = nullptr;
    initState.OnExit = &OnInitializationExit;

    aSdk->gameStates->Add(aHandle, RED4ext::EGameStateType::Initialization, &initState);

    RED4ext::GameState shutdownState;
    shutdownState.OnEnter = nullptr;
    shutdownState.OnUpdate = &FlightAudio::Unload;
    shutdownState.OnExit = nullptr;

    aSdk->gameStates->Add(aHandle, RED4ext::EGameStateType::Shutdown, &shutdownState);

    FlightModuleFactory::GetInstance().Load(aSdk, aHandle);

    loaded = true;

    break;
  }
  case RED4ext::EMainReason::Unload: {
    // Free memory, detach hooks.
    // The game's memory is already freed, to not try to do anything with it.
    spdlog::info("Shutting down");
    if (loaded) {
      FlightModuleFactory::GetInstance().Unload(aSdk, aHandle);
      if (builtInArchives) {
        GameModFolders::Unregister(aSdk, aHandle);
      }
    }
    spdlog::shutdown();
    break;
  }
  }

  return true;
}

RED4EXT_C_EXPORT void RED4EXT_CALL Query(RED4ext::PluginInfo *aInfo) {
  aInfo->name = L"Let There Be Flight";
  aInfo->author = L"Jack Humbert";
  aInfo->version = RED4EXT_SEMVER(MOD_VERSION_MAJOR, MOD_VERSION_MINOR, MOD_VERSION_PATCH);
  aInfo->runtime = RED4EXT_RUNTIME_INDEPENDENT;
  aInfo->sdk = RED4EXT_SDK_LATEST;
}

RED4EXT_C_EXPORT uint32_t RED4EXT_CALL Supports() { return RED4EXT_API_VERSION_LATEST; }
