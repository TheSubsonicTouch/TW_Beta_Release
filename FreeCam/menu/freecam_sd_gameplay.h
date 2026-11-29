// freecam_sd_gameplay.h - Sleeping Dogs gameplay mod ports for Triad Wars.
//
// Ports compatible gameplay features from sneakyevil/SD-ModMenu, SDmodding/TheoryEngine
// (SDK), and TestingSkybox/tw_teleport.h onto retail TriadWars.exe (x64, SHA-256
// 6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b).
//
// Every RVA, component slot, and prologue signature was statically disassembled and
// verified against TriadWars.exe (see FreeCam/tools/check_sd_mods_re.py). All engine
// mutations run on the game thread inside GameplayModsTick() under SEH protection.
#pragma once

#include <string>

namespace tw {
namespace game {

// True when TriadWars.exe matches all researched function prologues for this module.
bool GameplayModsVerified();

// Per-frame pump called on the game/render thread (hkPresent). Sustains active toggles
// (God mode, Infinite ammo, Never wanted, Vehicle invulnerability) and updates cached
// readouts so UI queries never touch engine pointers directly from ImGui callbacks.
void GameplayModsTick();

// Emergency reset invoked on F10 panic key (unpauses simulation and restores 1.0x speed).
void GameplayPanicReset();

// ---- Player & Combat --------------------------------------------------------
bool GameplayInvincibleIgnore();
std::string GameplaySetInvincibleIgnore(bool on);

bool GameplayGodMode();
std::string GameplaySetGodMode(bool on);

std::string GameplayRefillHealth();
float GameplayMaxHealth();
std::string GameplaySetMaxHealth(float maxHp);

bool GameplayInfiniteAmmo();
std::string GameplaySetInfiniteAmmo(bool on);
std::string GameplayRefillAmmo();

std::string GameplayPlayerHealthSummary();

// ---- World Clock, Wind & Simulation -----------------------------------------
float GameplayClockHour();
std::string GameplaySetClockHour(float hour);

float GameplayClockSpeed();
std::string GameplaySetClockSpeed(float gameSecPerRealSec);

bool GameplayClockFrozen();
std::string GameplaySetClockFrozen(bool frozen);

float GameplayWindSpeed();
float GameplayWindDirectionDeg();
std::string GameplaySetWindSpeed(float speed);
std::string GameplaySetWindDirectionDeg(float degrees);

float GameplaySimSpeed();
std::string GameplaySetSimSpeed(float scale);

bool GameplaySimPaused();
std::string GameplaySetSimPaused(bool paused);

// ---- Police, Pedestrians & Traffic ------------------------------------------
bool GameplayNeverWanted();
std::string GameplaySetNeverWanted(bool on);

bool GameplayCopsEnabled();
std::string GameplaySetCopsEnabled(bool on);

std::string GameplayClearHeat();
int GameplayHeatLevel();
std::string GameplaySetHeatLevel(int level);
std::string GameplayHeatSummary();

bool GameplayAmbientPeds();
std::string GameplaySetAmbientPeds(bool on);

bool GameplayTrafficEnabled();
std::string GameplaySetTrafficEnabled(bool on);

float GameplayTrafficDensity();
std::string GameplaySetTrafficDensity(float scale);

std::string GameplayClearTraffic();

// ---- Vehicle Tools ----------------------------------------------------------
std::string GameplayRepairVehicle();
bool GameplayVehicleGodMode();
std::string GameplaySetVehicleGodMode(bool on);
std::string GameplayFlipVehicle();
std::string GameplayVehicleStatus();

// ---- Fast Travel & Waypoint -------------------------------------------------
std::string GameplayTravelToWaypoint();
std::string GameplayTravelToFreeCam();
std::string GameplaySaveBookmark();
std::string GameplayTravelToBookmark();
bool GameplayHasBookmark();
std::string GameplayStepForward(float metres);
std::string GameplayStepUp(float metres);
std::string GameplayPlayerCoords();

}  // namespace game
}  // namespace tw
