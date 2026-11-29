// freecam_sd_gameplay.cpp - Sleeping Dogs gameplay mod ports for Triad Wars.
//
// Ports compatible gameplay features from sneakyevil/SD-ModMenu, SDmodding/TheoryEngine
// (SDK), and TestingSkybox/tw_teleport.h onto retail TriadWars.exe (x64, SHA-256
// 6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b).
#define WIN32_LEAN_AND_MEAN
#include "freecam_sd_gameplay.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "freecam_game.h"
#include "game_hooks.h"
#include "log.h"

namespace tw {
namespace game {
namespace {

// ---- Verified TriadWars.exe RVAs --------------------------------------------
// Data globals:
constexpr uintptr_t kRvaLocalPlayer        = 0x23f25f8;  // SimObjectCharacter*
constexpr uintptr_t kRvaTodInstance        = 0x22af418;  // TimeOfDayManager*
constexpr uintptr_t kRvaSimTimeScale       = 0x229d258;  // float mSimTimeScaleInGame
constexpr uintptr_t kRvaSimPaused          = 0x229d25c;  // bool mSimPausedInGame
constexpr uintptr_t kRvaSimDeltaStep       = 0x229d270;  // float mSimTimeDeltaStep
constexpr uintptr_t kRvaSimTimeScaleMax    = 0x229d27c;  // float mSimTimeScaleMax
constexpr uintptr_t kRvaHealthCompTypeUid  = 0x22cef48;  // uint32_t HealthComponent type UID
constexpr uintptr_t kRvaGunCompTypeUid     = 0x22ede68;  // uint32_t GunComponent type UID
constexpr uintptr_t kRvaWheeledVehMgr      = 0x22fa480;  // WheeledVehicleManager*
constexpr uintptr_t kRvaTrafficDensity     = 0x22fa060;  // float traffic density scale
constexpr uintptr_t kRvaTrafficCarsEnabled = 0x22fa0ed;  // bool mTrafficCarSpawningEnabled
constexpr uintptr_t kRvaAmbientPedsEnabled = 0x22dd2d8;  // bool ambient peds enabled
constexpr uintptr_t kRvaWaypointMgr        = 0x2605950;  // UITiledMapGPS*
constexpr uintptr_t kRvaRoadNetwork        = 0x23e0e40;  // gpRoadNetworkResource*

// Functions:
constexpr uintptr_t kRvaTodSetTime         = 0x072850;
constexpr uintptr_t kRvaTodSetTimeScale    = 0x072960;
constexpr uintptr_t kRvaTodSetWind         = 0x0729b0;
constexpr uintptr_t kRvaGroundProbe        = 0x0eeae0;
constexpr uintptr_t kRvaGroundSolve        = 0x0eed60;
constexpr uintptr_t kRvaFindComponent      = 0x1c8ae0;
constexpr uintptr_t kRvaAllAiUpdateNow     = 0x378f60;
constexpr uintptr_t kRvaCopInstance        = 0x42a960;
constexpr uintptr_t kRvaCopSetHeatLevel    = 0x42bbb0;
constexpr uintptr_t kRvaAmbientPedsSet     = 0x45f850;
constexpr uintptr_t kRvaGameStatInstance   = 0x531020;
constexpr uintptr_t kRvaGetHealthComp      = 0x5b06f0;
constexpr uintptr_t kRvaGetVehMover        = 0x5b0bb0;
constexpr uintptr_t kRvaOccupantGetVeh     = 0x5c9d60;
constexpr uintptr_t kRvaFindTaggedComp     = 0x5c9330;
constexpr uintptr_t kRvaHealthGetMax       = 0x5cbe50;
constexpr uintptr_t kRvaOccupantInvalid    = 0x5d8fa0;
constexpr uintptr_t kRvaGunReplenishAmmo   = 0x5e80a0;
constexpr uintptr_t kRvaGunSetClipAmmo     = 0x5eb110;
constexpr uintptr_t kRvaHealthSetHealth    = 0x5ec650;
constexpr uintptr_t kRvaHealthSetMax       = 0x5eceb0;
constexpr uintptr_t kRvaSetTransform       = 0x5f5ab0;
constexpr uintptr_t kRvaClearTraffic       = 0x74d300;
constexpr uintptr_t kRvaEnableTraffic      = 0x74ea60;
constexpr uintptr_t kRvaSetTrafficDensity  = 0x75b9b0;
constexpr uintptr_t kRvaVehRepairMover     = 0x78b770;
constexpr uintptr_t kRvaVehResetDamageRig  = 0x78b7a0;

struct Vec3 {
    float x, y, z;
};

struct PrologueSig {
    uintptr_t rva;
    uint8_t bytes[8];
};

const PrologueSig kSignatures[] = {
    { kRvaTodSetTime,        { 0x40, 0x57, 0x48, 0x83, 0xec, 0x60, 0x0f, 0x29 } },
    { kRvaTodSetTimeScale,   { 0xf3, 0x0f, 0x11, 0x49, 0x20, 0xc3, 0xcc, 0xcc } },
    { kRvaTodSetWind,        { 0x40, 0x53, 0x48, 0x83, 0xec, 0x40, 0x0f, 0x29 } },
    { kRvaGroundProbe,       { 0x48, 0x8b, 0xc4, 0x53, 0x56, 0x57, 0x48, 0x81 } },
    { kRvaGroundSolve,       { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83 } },
    { kRvaFindComponent,     { 0x44, 0x8b, 0x49, 0x60, 0x44, 0x8b, 0xda, 0x45 } },
    { kRvaAllAiUpdateNow,    { 0x48, 0x8b, 0x05, 0x19, 0x66, 0xf5, 0x01, 0x48 } },
    { kRvaCopInstance,       { 0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7 } },
    { kRvaCopSetHeatLevel,   { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83 } },
    { kRvaAmbientPedsSet,    { 0x48, 0x83, 0xec, 0x28, 0x80, 0x3d, 0xdd, 0x28 } },
    { kRvaGameStatInstance,  { 0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7 } },
    { kRvaGetHealthComp,     { 0x48, 0x8b, 0x41, 0x68, 0x48, 0x8b, 0x80, 0x40 } },
    { kRvaGetVehMover,       { 0x48, 0x8b, 0x41, 0x68, 0x48, 0x8b, 0x80, 0xd0 } },
    { kRvaOccupantGetVeh,    { 0x48, 0x8b, 0x41, 0x70, 0x48, 0x85, 0xc0, 0x74 } },
    { kRvaFindTaggedComp,    { 0x44, 0x8b, 0x89, 0x80, 0x00, 0x00, 0x00, 0x44 } },
    { kRvaHealthGetMax,      { 0xf3, 0x0f, 0x10, 0x41, 0x60, 0xc3, 0xcc, 0xcc } },
    { kRvaOccupantInvalid,   { 0x48, 0x83, 0xec, 0x28, 0x48, 0x8b, 0x49, 0x28 } },
    { kRvaGunReplenishAmmo,  { 0x48, 0x89, 0x5c, 0x24, 0x18, 0x55, 0x48, 0x83 } },
    { kRvaGunSetClipAmmo,    { 0x4c, 0x8b, 0x91, 0x88, 0x00, 0x00, 0x00, 0x49 } },
    { kRvaHealthSetHealth,   { 0x40, 0x57, 0x48, 0x83, 0xec, 0x40, 0x48, 0xc7 } },
    { kRvaHealthSetMax,      { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83 } },
    { kRvaSetTransform,      { 0x40, 0x57, 0x48, 0x83, 0xec, 0x40, 0x48, 0xc7 } },
    { kRvaClearTraffic,      { 0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x74 } },
    { kRvaEnableTraffic,     { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x80, 0x3d } },
    { kRvaSetTrafficDensity, { 0x0f, 0x57, 0xc9, 0x0f, 0x28, 0xd0, 0x0f, 0x2f } },
    { kRvaVehRepairMover,    { 0x33, 0xc0, 0xc7, 0x81, 0x68, 0x03, 0x00, 0x00 } },
    { kRvaVehResetDamageRig, { 0xc7, 0x81, 0xfc, 0x02, 0x00, 0x00, 0x00, 0x00 } },
};

uintptr_t Base() {
    return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
}

bool Readable(const void* ptr, size_t size) {
    if (!ptr || !size) return false;
    uintptr_t at = reinterpret_cast<uintptr_t>(ptr);
    uintptr_t end = at + size;
    if (end < at) return false;
    while (at < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof mbi)) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= at) return false;
        at = next;
    }
    return true;
}

template <typename Fn>
Fn FnAt(uintptr_t rva) {
    return reinterpret_cast<Fn>(Base() + rva);
}

int g_verifiedState = 0;  // 0 = unchecked, 1 = verified, -1 = mismatch

bool Verified() {
    if (g_verifiedState != 0) return g_verifiedState > 0;
    const uintptr_t b = Base();
    if (!b) return false;
    for (const auto& sig : kSignatures) {
        const void* addr = reinterpret_cast<const void*>(b + sig.rva);
        if (!Readable(addr, sizeof sig.bytes) ||
            std::memcmp(addr, sig.bytes, sizeof sig.bytes) != 0) {
            g_verifiedState = -1;
            TW_Log("GameplayMods: signature mismatch at RVA 0x%llX",
                   static_cast<unsigned long long>(sig.rva));
            return false;
        }
    }
    g_verifiedState = 1;
    return true;
}

// ---- Persistent toggle & cached readout state -------------------------------
bool g_invincibleIgnore = false;
bool g_hasSavedStandings = false;
uint32_t g_savedStandings[39 * 39] = {};
bool g_godMode = false;
bool g_infiniteAmmo = false;
bool g_neverWanted = false;
bool g_vehicleGodMode = false;
bool g_clockFrozen = false;
float g_savedClockScale = 30.0f;
float g_windSpeed = 2.0f;
float g_windDirDeg = 0.0f;

bool g_hasBookmark = false;
float g_bookmarkMatrix[16] = {
    1.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f,
};

// Cached readouts refreshed on each game tick:
float g_cachedMaxHealth = 400.0f;
float g_cachedCurHealth = 400.0f;
float g_cachedClockHour = 12.0f;
float g_cachedClockSpeed = 30.0f;
float g_cachedSimSpeed = 1.0f;
bool  g_cachedSimPaused = false;
bool  g_cachedCopsEnabled = true;
int   g_cachedHeatLevel = 0;
bool  g_cachedAmbientPeds = true;
bool  g_cachedTrafficEnabled = true;
float g_cachedTrafficDensity = 1.0f;
char  g_cachedHealthText[64] = "waiting for player";
char  g_cachedHeatText[64] = "Level 0 (clear)";
char  g_cachedVehicleText[64] = "On foot";
char  g_cachedCoordsText[80] = "waiting for world";

// ---- Low-level SEH helpers (no C++ destructors inside __try frames) ---------

uint8_t* ResolveLocalPlayer(uintptr_t b) {
    if (!Readable(reinterpret_cast<const void*>(b + kRvaLocalPlayer), 8)) return nullptr;
    auto* p = *reinterpret_cast<uint8_t**>(b + kRvaLocalPlayer);
    if (!Readable(p, 0x70)) return nullptr;
    if ((*reinterpret_cast<uint16_t*>(p + 0x4c) & 0x4000u) == 0) return nullptr;
    return p;
}

void* ResolveComponentSlot(uint8_t* simObj, uint32_t byteOffset) {
    if (!simObj) return nullptr;
    const uint32_t count = *reinterpret_cast<uint32_t*>(simObj + 0x60);
    auto* table = *reinterpret_cast<uint8_t**>(simObj + 0x68);
    if (count == 0 || count > 1024 || byteOffset + 8 > count * 0x10u) return nullptr;
    if (!Readable(table, byteOffset + 8)) return nullptr;
    return *reinterpret_cast<void**>(table + byteOffset);
}

uint8_t* ResolveCurrentVehicle(uintptr_t b, uint8_t* player) {
    (void)b;
    void* occ = ResolveComponentSlot(player, 0x2d0);
    if (!Readable(occ, 0x80)) return nullptr;
    using InvalidFn = bool(__fastcall*)(void*);
    using GetVehFn  = uint8_t*(__fastcall*)(void*);
    if (FnAt<InvalidFn>(kRvaOccupantInvalid)(occ)) return nullptr;
    uint8_t* veh = FnAt<GetVehFn>(kRvaOccupantGetVeh)(occ);
    if (!Readable(veh, 0x70)) return nullptr;
    return veh;
}

bool SehApplyGodMode(bool on, bool forceHeal) {
    const uintptr_t b = Base();
    __try {
        uint8_t* player = ResolveLocalPlayer(b);
        if (!player) return false;
        using GetHealthFn = uint8_t*(__fastcall*)(void*);
        using GetMaxFn    = float(__fastcall*)(void*);
        using SetHealthFn = void(__fastcall*)(void*, float, void*);
        uint8_t* hc = FnAt<GetHealthFn>(kRvaGetHealthComp)(player);
        if (!Readable(hc, 0x90)) return false;
        hc[0x79] = on ? 1 : 0;   // m_bIsInvulnerable
        hc[0x7a] = on ? 0 : 1;   // m_bTakeDamage
        if (void* sec = ResolveComponentSlot(player, 0x270)) {
            if (Readable(sec, 0x58)) static_cast<uint8_t*>(sec)[0x50] = on ? 1 : 0;
        }
        if (on || forceHeal) {
            float maxHp = FnAt<GetMaxFn>(kRvaHealthGetMax)(hc);
            if (!(maxHp > 1.0f)) maxHp = 400.0f;
            const float curHp = *reinterpret_cast<float*>(hc + 0x54);
            if (forceHeal || curHp < maxHp) {
                FnAt<SetHealthFn>(kRvaHealthSetHealth)(hc, maxHp, nullptr);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetMaxHealth(float maxHp) {
    const uintptr_t b = Base();
    __try {
        uint8_t* player = ResolveLocalPlayer(b);
        if (!player) return false;
        using GetHealthFn = uint8_t*(__fastcall*)(void*);
        using SetMaxFn    = void(__fastcall*)(void*, int);
        using SetHealthFn = void(__fastcall*)(void*, float, void*);
        uint8_t* hc = FnAt<GetHealthFn>(kRvaGetHealthComp)(player);
        if (!Readable(hc, 0x90)) return false;
        const int clamped = static_cast<int>(std::clamp(maxHp, 100.0f, 2000.0f) + 0.5f);
        if (*reinterpret_cast<float*>(hc + 0x64) < static_cast<float>(clamped))
            *reinterpret_cast<float*>(hc + 0x64) = static_cast<float>(clamped);
        FnAt<SetMaxFn>(kRvaHealthSetMax)(hc, clamped);
        FnAt<SetHealthFn>(kRvaHealthSetHealth)(hc, static_cast<float>(clamped), nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int SehApplyAmmo(bool unlimitedFlag, bool setUnlimited, bool refillNow) {
    const uintptr_t b = Base();
    __try {
        uint8_t* player = ResolveLocalPlayer(b);
        if (!player) return 0;
        int touched = 0;
        if (setUnlimited) {
            void* inv = ResolveComponentSlot(player, 0x280);
            if (Readable(inv, 0xb0)) {
                static_cast<uint8_t*>(inv)[0xa5] = unlimitedFlag ? 1 : 0;
                touched = 1;
            }
        }
        if (refillNow) {
            if (Readable(reinterpret_cast<const void*>(b + kRvaGunCompTypeUid), 4)) {
                const uint32_t gunUid = *reinterpret_cast<uint32_t*>(b + kRvaGunCompTypeUid);
                using FindTaggedFn = void*(__fastcall*)(void*, uint32_t);
                using ReplenishFn  = void(__fastcall*)(void*);
                using SetClipFn    = void(__fastcall*)(void*, int);
                void* gun = FnAt<FindTaggedFn>(kRvaFindTaggedComp)(player, gunUid);
                if (Readable(gun, 0x100)) {
                    const auto* gunBytes = static_cast<const uint8_t*>(gun);
                    const void* weaponProp = *reinterpret_cast<const void* const*>(gunBytes + 0x88);
                    const void* ownerLink = *reinterpret_cast<const void* const*>(gunBytes + 0xb8);
                    if (Readable(weaponProp, 0xb8)) {
                        const void* ammoTable = *reinterpret_cast<const void* const*>(
                            static_cast<const uint8_t*>(weaponProp) + 0xb0);
                        if (Readable(ammoTable, 0x30)) {
                            if (Readable(ownerLink, 0x68)) {
                                FnAt<ReplenishFn>(kRvaGunReplenishAmmo)(gun);
                            }
                            FnAt<SetClipFn>(kRvaGunSetClipAmmo)(gun, 999);
                            touched = 2;
                        }
                    }
                }
            }
        }
        return touched;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool SehSetTodTime(float seconds) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaTodInstance), 8)) return false;
        void* tod = *reinterpret_cast<void**>(b + kRvaTodInstance);
        if (!Readable(tod, 0x80)) return false;
        using SetTimeFn = void(__fastcall*)(void*, float, bool);
        FnAt<SetTimeFn>(kRvaTodSetTime)(tod, seconds, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetTodScale(float scale) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaTodInstance), 8)) return false;
        void* tod = *reinterpret_cast<void**>(b + kRvaTodInstance);
        if (!Readable(tod, 0x40)) return false;
        using SetScaleFn = void(__fastcall*)(void*, float);
        FnAt<SetScaleFn>(kRvaTodSetTimeScale)(tod, scale);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetWind(float dirRad, float speed) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaTodInstance), 8)) return false;
        void* tod = *reinterpret_cast<void**>(b + kRvaTodInstance);
        if (!Readable(tod, 0x80)) return false;
        using SetWindFn = void(__fastcall*)(void*, float, float);
        FnAt<SetWindFn>(kRvaTodSetWind)(tod, dirRad, speed);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetSimSpeed(float scale) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaSimTimeScale), 0x28)) return false;
        float* cur = reinterpret_cast<float*>(b + kRvaSimTimeScale);
        float* step = reinterpret_cast<float*>(b + kRvaSimDeltaStep);
        float* maxScale = reinterpret_cast<float*>(b + kRvaSimTimeScaleMax);
        if (*maxScale < scale) *maxScale = std::max(scale, 10.0f);
        *cur = scale;
        *step = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetSimPaused(bool paused) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaSimPaused), 0x18)) return false;
        *reinterpret_cast<uint8_t*>(b + kRvaSimPaused) = paused ? 1 : 0;
        *reinterpret_cast<float*>(b + kRvaSimDeltaStep) = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehCopSetNeverWanted(bool on) {
    __try {
        using InstFn = uint8_t*(__fastcall*)();
        uint8_t* cop = FnAt<InstFn>(kRvaCopInstance)();
        if (!Readable(cop, 0x60)) return false;
        void** vtbl = *reinterpret_cast<void***>(cop);
        if (!Readable(vtbl, 0x348)) return false;
        using VFn = void(__fastcall*)(void*);
        using SetHeatFn = void(__fastcall*)(void*, int, int);
        if (on) {
            reinterpret_cast<VFn>(vtbl[0x330 / 8])(cop);  // ExcludePlayerForRestOfChase(true)
            FnAt<SetHeatFn>(kRvaCopSetHeatLevel)(cop, 0, 0);
            reinterpret_cast<VFn>(vtbl[0x48 / 8])(cop);   // TriggerInstantCooldown()
        } else {
            reinterpret_cast<VFn>(vtbl[0x338 / 8])(cop);  // ExcludePlayerForRestOfChase(false)
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehCopSetEnabled(bool on) {
    __try {
        using InstFn = uint8_t*(__fastcall*)();
        uint8_t* cop = FnAt<InstFn>(kRvaCopInstance)();
        if (!Readable(cop, 0xd00)) return false;
        void** vtbl = *reinterpret_cast<void***>(cop);
        if (!Readable(vtbl, 0x2e0)) return false;
        using GetHeatFn = int(__fastcall*)(void*);
        using SetEnFn   = void(__fastcall*)(void*, bool);
        if (!on && reinterpret_cast<GetHeatFn>(vtbl[0x2c8 / 8])(cop) > 0) {
            *reinterpret_cast<uint32_t*>(cop + 0xcdc) = 4;  // matches cops_enable(false)
        }
        reinterpret_cast<SetEnFn>(vtbl[0x20 / 8])(cop, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehCopSetHeat(int level) {
    __try {
        using InstFn = uint8_t*(__fastcall*)();
        uint8_t* cop = FnAt<InstFn>(kRvaCopInstance)();
        if (!Readable(cop, 0xd00)) return false;
        void** vtbl = *reinterpret_cast<void***>(cop);
        if (!Readable(vtbl, 0x2e0)) return false;
        const int clamped = std::clamp(level, 0, 5);
        if (clamped == 0) *reinterpret_cast<uint32_t*>(cop + 0xcdc) = 4;
        using SetHeatFn = void(__fastcall*)(void*, int, int);
        FnAt<SetHeatFn>(kRvaCopSetHeatLevel)(cop, clamped, 0);
        if (clamped == 0) {
            using CooldownFn = void(__fastcall*)(void*);
            reinterpret_cast<CooldownFn>(vtbl[0x48 / 8])(cop);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Applies or restores full Invincibility + NPC Ignore mode:
//   1. HealthComponent (+0x79/+0x7a) + SimObjectCharacterProperties (+0x50) invulnerability.
//   2. AIScriptInterfaceComponent::m_IsOutOfFight ([aiScript + 0x830] bit 0x20), checked by
//      AttackRightsComponent::CanBeEngagedShared (0x382d70) so NO NPC can target/engage player.
//   3. GameStatTracker::Instance() (0x531020) mFactionInterface.mStandings[39][39] (+0x0):
//      converts HOSTILE (2) cells against FACTION_PLAYER (2 / player's actual faction) to
//      INDIFFERENT (1) while preserving any newly triggered hostilities in g_savedStandings,
//      and restores the full 39x39 faction matrix on OFF so hostiles immediately notice again.
//   4. CopSystem ExcludePlayerForRestOfChase + heat clear while ON, restored on OFF.
//   5. ActiveAIEntityComponent::AllAIUpdateAttackTargetsNow (0x378f60) to force immediate
//      re-evaluation across every active NPC in the world on toggle ON and toggle OFF.
bool SehApplyInvincibleIgnore(bool on, bool forceImmediate) {
    const uintptr_t b = Base();
    __try {
        EnsureThreadAllocator();
        uint8_t* player = ResolveLocalPlayer(b);
        bool touched = false;
        bool needAiRetarget = forceImmediate;

        // 1. Faction standings matrix on GameStatTracker::Instance() (+0x0, 39x39 uint32_t)
        int actualPlayerFaction = 2;  // FACTION_PLAYER
        uint8_t* aiScriptComp = nullptr;
        if (player) {
            void* attackRights = ResolveComponentSlot(player, 0x2f0);
            if (Readable(attackRights, 0x2790)) {
                auto* arBytes = static_cast<uint8_t*>(attackRights);
                auto* aiEntity = *reinterpret_cast<uint8_t**>(arBytes + 0x2660);
                aiScriptComp = *reinterpret_cast<uint8_t**>(arBytes + 0x2780);
                if (Readable(aiEntity, 0x120)) {
                    auto* props = *reinterpret_cast<uint8_t**>(aiEntity + 0x118);
                    if (Readable(props, 0xd0)) {
                        const int f = *reinterpret_cast<int32_t*>(props + 0xc8);
                        if (f >= 0 && f < 39) actualPlayerFaction = f;
                    }
                }
            }
        }

        using GameStatFn = uint8_t*(__fastcall*)();
        uint8_t* gs = FnAt<GameStatFn>(kRvaGameStatInstance)();
        if (Readable(gs, sizeof g_savedStandings)) {
            auto* live = reinterpret_cast<uint32_t*>(gs);
            if (on) {
                if (!g_hasSavedStandings) {
                    std::memcpy(g_savedStandings, live, sizeof g_savedStandings);
                    g_hasSavedStandings = true;
                }
                const int playerFactions[2] = { 2, actualPlayerFaction };
                for (int pfIdx = 0; pfIdx < 2; ++pfIdx) {
                    const int pf = playerFactions[pfIdx];
                    if (pfIdx == 1 && pf == 2) continue;
                    for (int f = 0; f < 39; ++f) {
                        const size_t idxA = static_cast<size_t>(f) * 39u + static_cast<size_t>(pf);
                        const size_t idxB = static_cast<size_t>(pf) * 39u + static_cast<size_t>(f);
                        if (live[idxA] == 2u) {  // FACTIONSTANDING_HOSTILE -> INDIFFERENT (1)
                            g_savedStandings[idxA] = 2u;
                            live[idxA] = 1u;
                            needAiRetarget = true;
                        }
                        if (live[idxB] == 2u) {
                            g_savedStandings[idxB] = 2u;
                            live[idxB] = 1u;
                            needAiRetarget = true;
                        }
                    }
                }
                touched = true;
            } else if (g_hasSavedStandings) {
                std::memcpy(live, g_savedStandings, sizeof g_savedStandings);
                g_hasSavedStandings = false;
                needAiRetarget = true;
                touched = true;
            }
        }

        // 2. AIScriptInterfaceComponent::m_IsOutOfFight ([aiScript + 0x830] bit 0x20)
        if (Readable(aiScriptComp, 0x838)) {
            if (on) {
                if ((aiScriptComp[0x830] & 0x20u) == 0) {
                    aiScriptComp[0x830] |= 0x20u;
                    needAiRetarget = true;
                }
            } else {
                if ((aiScriptComp[0x830] & 0x20u) != 0) {
                    aiScriptComp[0x830] &= static_cast<uint8_t>(~0x20u);
                    needAiRetarget = true;
                }
            }
            touched = true;
        }

        // 3. Player health invulnerability + police pursuit suppression
        if (player) {
            if (SehApplyGodMode(on ? true : g_godMode, on && forceImmediate)) {
                touched = true;
            }
        }
        if (forceImmediate) {
            SehCopSetNeverWanted(on ? true : g_neverWanted);
        } else if (on && g_cachedHeatLevel > 0) {
            SehCopSetHeat(0);
        }

        // 4. Force every active AI entity to drop/re-acquire attack targets immediately
        if (needAiRetarget && player) {
            using AllAiFn = void(__fastcall*)();
            FnAt<AllAiFn>(kRvaAllAiUpdateNow)();
        }
        return touched && player != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TW_Log("GameplayMods: SEH in SehApplyInvincibleIgnore(%d)", on ? 1 : 0);
        return false;
    }
}

bool SehSetAmbientPeds(bool on) {
    __try {
        EnsureThreadAllocator();
        using Fn = void(__fastcall*)(bool);
        FnAt<Fn>(kRvaAmbientPedsSet)(on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetTrafficEnabled(bool on) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaWheeledVehMgr), 8)) return false;
        void* mgr = *reinterpret_cast<void**>(b + kRvaWheeledVehMgr);
        if (!Readable(mgr, 0x40)) return false;
        using Fn = void(__fastcall*)(void*, bool);
        FnAt<Fn>(kRvaEnableTraffic)(mgr, on);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehSetTrafficDensity(float scale) {
    __try {
        using Fn = void(__fastcall*)(float);
        FnAt<Fn>(kRvaSetTrafficDensity)(std::clamp(scale, 0.0f, 4.0f));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehClearTraffic() {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaWheeledVehMgr), 8)) return false;
        void* mgr = *reinterpret_cast<void**>(b + kRvaWheeledVehMgr);
        if (!Readable(mgr, 0x40)) return false;
        EnsureThreadAllocator();
        using Fn = void(__fastcall*)(void*);
        FnAt<Fn>(kRvaClearTraffic)(mgr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int SehMaintainVehicle(bool repairNow, bool setInvuln, bool invulnFlag) {
    const uintptr_t b = Base();
    __try {
        uint8_t* player = ResolveLocalPlayer(b);
        if (!player) return 0;
        uint8_t* veh = ResolveCurrentVehicle(b, player);
        if (!veh) return 0;

        using GetMoverFn = uint8_t*(__fastcall*)(void*);
        using RepairFn   = void(__fastcall*)(void*);
        uint8_t* mover = FnAt<GetMoverFn>(kRvaGetVehMover)(veh);
        if (Readable(mover, 0x370) && repairNow) {
            FnAt<RepairFn>(kRvaVehRepairMover)(mover);
            FnAt<RepairFn>(kRvaVehResetDamageRig)(mover);
        }

        if (Readable(reinterpret_cast<const void*>(b + kRvaHealthCompTypeUid), 4)) {
            const uint32_t hcUid = *reinterpret_cast<uint32_t*>(b + kRvaHealthCompTypeUid);
            using FindFn      = uint8_t*(__fastcall*)(void*, uint32_t);
            using GetMaxFn    = float(__fastcall*)(void*);
            using SetHealthFn = void(__fastcall*)(void*, float, void*);
            uint8_t* vhc = FnAt<FindFn>(kRvaFindComponent)(veh, hcUid);
            if (Readable(vhc, 0x90)) {
                if (setInvuln) {
                    vhc[0x79] = invulnFlag ? 1 : 0;
                    vhc[0x7a] = invulnFlag ? 0 : 1;
                }
                if (repairNow || invulnFlag) {
                    float maxHp = FnAt<GetMaxFn>(kRvaHealthGetMax)(vhc);
                    if (!(maxHp > 1.0f)) maxHp = 1000.0f;
                    const float curHp = *reinterpret_cast<float*>(vhc + 0x54);
                    if (repairNow || curHp < maxHp) {
                        FnAt<SetHealthFn>(kRvaHealthSetHealth)(vhc, maxHp, nullptr);
                    }
                }
            }
        }
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool SehResolveGround(const Vec3& in, Vec3* out) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaRoadNetwork), 8)) return false;
        void* world = *reinterpret_cast<void**>(b + kRvaRoadNetwork);
        if (!Readable(world, 0x20)) return false;
        Vec3 query = in;
        using ProbeFn = void*(__fastcall*)(void*, const Vec3*, uintptr_t, uintptr_t, uintptr_t);
        using SolveFn = void(__fastcall*)(void*, Vec3*, const Vec3*, uintptr_t);
        void* seg = FnAt<ProbeFn>(kRvaGroundProbe)(world, &query, 0, 0, 0);
        if (!Readable(seg, 0x30)) return false;
        Vec3 solved{ query.x, query.y, query.z };
        FnAt<SolveFn>(kRvaGroundSolve)(seg, &solved, &query, 0);
        if (!std::isfinite(solved.x) || !std::isfinite(solved.y) || !std::isfinite(solved.z))
            return false;
        *out = solved;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint8_t* ResolveMoveTarget(uintptr_t b, bool* outIsVeh) {
    uint8_t* player = ResolveLocalPlayer(b);
    if (!player) return nullptr;
    uint8_t* veh = ResolveCurrentVehicle(b, player);
    if (outIsVeh) *outIsVeh = (veh != nullptr);
    return veh ? veh : player;
}

bool SehReadTargetMatrix(float outM[16], bool* outIsVeh) {
    const uintptr_t b = Base();
    __try {
        uint8_t* target = ResolveMoveTarget(b, outIsVeh);
        if (!target) return false;
        void* node = *reinterpret_cast<void**>(target + 0x58);
        if (!Readable(node, 0xc0)) return false;
        std::memcpy(outM, static_cast<const uint8_t*>(node) + 0x80, 64);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehTeleportMatrix(const float m[16]) {
    const uintptr_t b = Base();
    __try {
        EnsureThreadAllocator();
        bool isVeh = false;
        uint8_t* target = ResolveMoveTarget(b, &isVeh);
        if (!target) return false;
        alignas(16) float aligned[16];
        std::memcpy(aligned, m, sizeof aligned);
        using SetXformFn = void(__fastcall*)(void*, const float*, bool);
        FnAt<SetXformFn>(kRvaSetTransform)(target, aligned, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehFlipCurrentVehicle() {
    const uintptr_t b = Base();
    __try {
        EnsureThreadAllocator();
        uint8_t* player = ResolveLocalPlayer(b);
        if (!player) return false;
        uint8_t* veh = ResolveCurrentVehicle(b, player);
        if (!veh) return false;
        void* node = *reinterpret_cast<void**>(veh + 0x58);
        if (!Readable(node, 0xc0)) return false;

        alignas(16) float cur[16];
        std::memcpy(cur, static_cast<const uint8_t*>(node) + 0x80, sizeof cur);
        // Row 0 in UFG qMatrix44 is forward (v0), row 1 is left/side (v1), row 2 is up (v2),
        // row 3 is position (v3). Preserve horizontal heading and build upright basis.
        float fx = cur[0], fy = cur[1];
        float len = std::sqrt(fx * fx + fy * fy);
        if (len < 0.001f) { fx = 1.0f; fy = 0.0f; } else { fx /= len; fy /= len; }
        // Keep handedness of original XxY -> +Z:
        const float detSign = (cur[0] * cur[5] - cur[1] * cur[4]) >= 0.0f ? 1.0f : -1.0f;
        const float sx = -fy * detSign;
        const float sy =  fx * detSign;

        alignas(16) float upright[16] = {
            fx,      fy,      0.0f,         0.0f,
            sx,      sy,      0.0f,         0.0f,
            0.0f,    0.0f,    1.0f,         0.0f,
            cur[12], cur[13], cur[14] + 0.85f, 1.0f,
        };
        using SetXformFn = void(__fastcall*)(void*, const float*, bool);
        FnAt<SetXformFn>(kRvaSetTransform)(veh, upright, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int SehReadWaypoint(Vec3* outWp) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaWaypointMgr), 8)) return 0;
        auto* gps = *reinterpret_cast<uint8_t**>(b + kRvaWaypointMgr);
        if (!Readable(gps, 0x40)) return 0;
        if (gps[0x07] == 0) return -1;  // GPS exists, no active waypoint placed
        const Vec3 wp = *reinterpret_cast<const Vec3*>(gps + 0x30);
        if (!std::isfinite(wp.x) || !std::isfinite(wp.y) ||
            (std::fabs(wp.x) < 0.01f && std::fabs(wp.y) < 0.01f)) {
            return -1;
        }
        *outWp = wp;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void SehRefreshReadouts() {
    const uintptr_t b = Base();
    __try {
        // TimeOfDayManager
        if (Readable(reinterpret_cast<const void*>(b + kRvaTodInstance), 8)) {
            auto* tod = *reinterpret_cast<uint8_t**>(b + kRvaTodInstance);
            if (Readable(tod, 0x40)) {
                const float sec = *reinterpret_cast<float*>(tod + 0x24);
                const float scale = *reinterpret_cast<float*>(tod + 0x20);
                if (std::isfinite(sec))
                    g_cachedClockHour = std::clamp(sec / 3600.0f, 0.0f, 23.98f);
                if (std::isfinite(scale)) {
                    g_cachedClockSpeed = std::clamp(scale, 0.0f, 240.0f);
                    g_clockFrozen = (scale == 0.0f);
                }
            }
        }
        // Simulation speed / pause
        if (Readable(reinterpret_cast<const void*>(b + kRvaSimTimeScale), 0x28)) {
            const float sim = *reinterpret_cast<float*>(b + kRvaSimTimeScale);
            if (std::isfinite(sim) && sim > 0.0f) g_cachedSimSpeed = sim;
            g_cachedSimPaused = (*reinterpret_cast<uint8_t*>(b + kRvaSimPaused) != 0);
        }
        // Traffic & Ambient Peds
        if (Readable(reinterpret_cast<const void*>(b + kRvaTrafficDensity), 4)) {
            const float dens = *reinterpret_cast<float*>(b + kRvaTrafficDensity);
            if (std::isfinite(dens)) g_cachedTrafficDensity = std::clamp(dens, 0.0f, 4.0f);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaTrafficCarsEnabled), 1)) {
            g_cachedTrafficEnabled = (*reinterpret_cast<uint8_t*>(b + kRvaTrafficCarsEnabled) != 0);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaAmbientPedsEnabled), 1)) {
            g_cachedAmbientPeds = (*reinterpret_cast<uint8_t*>(b + kRvaAmbientPedsEnabled) != 0);
        }
        // CopSystem
        using InstFn = uint8_t*(__fastcall*)();
        uint8_t* cop = FnAt<InstFn>(kRvaCopInstance)();
        if (Readable(cop, 0x60)) {
            void** vtbl = *reinterpret_cast<void***>(cop);
            if (Readable(vtbl, 0x2e0)) {
                using IsEnFn    = bool(__fastcall*)(void*);
                using GetHeatFn = int(__fastcall*)(void*);
                g_cachedCopsEnabled = reinterpret_cast<IsEnFn>(vtbl[0x38 / 8])(cop);
                g_cachedHeatLevel = std::clamp(reinterpret_cast<GetHeatFn>(vtbl[0x2c8 / 8])(cop), 0, 5);
                if (!g_cachedCopsEnabled) {
                    std::snprintf(g_cachedHeatText, sizeof g_cachedHeatText, "Police disabled");
                } else if (g_neverWanted) {
                    std::snprintf(g_cachedHeatText, sizeof g_cachedHeatText, "Ignored (Level 0)");
                } else {
                    std::snprintf(g_cachedHeatText, sizeof g_cachedHeatText,
                                  g_cachedHeatLevel > 0 ? "Heat Level %d / 5" : "Level 0 (clear)",
                                  g_cachedHeatLevel);
                }
            }
        }
        // Player, Health, Vehicle, Coordinates
        uint8_t* player = ResolveLocalPlayer(b);
        if (!player) {
            std::snprintf(g_cachedHealthText, sizeof g_cachedHealthText, "not in world");
            std::snprintf(g_cachedVehicleText, sizeof g_cachedVehicleText, "not in world");
            std::snprintf(g_cachedCoordsText, sizeof g_cachedCoordsText, "not in world");
            return;
        }
        using GetHealthFn = uint8_t*(__fastcall*)(void*);
        using GetMaxFn    = float(__fastcall*)(void*);
        if (uint8_t* hc = FnAt<GetHealthFn>(kRvaGetHealthComp)(player)) {
            if (Readable(hc, 0x90)) {
                g_cachedCurHealth = *reinterpret_cast<float*>(hc + 0x54);
                const float maxHp = FnAt<GetMaxFn>(kRvaHealthGetMax)(hc);
                if (maxHp > 1.0f) g_cachedMaxHealth = maxHp;
                std::snprintf(g_cachedHealthText, sizeof g_cachedHealthText, "%.0f / %.0f HP%s",
                              static_cast<double>(g_cachedCurHealth),
                              static_cast<double>(g_cachedMaxHealth),
                              hc[0x79] ? " (God)" : "");
            }
        }
        uint8_t* veh = ResolveCurrentVehicle(b, player);
        if (veh) {
            const uint32_t uid = *reinterpret_cast<uint32_t*>(veh + 0x40);
            std::snprintf(g_cachedVehicleText, sizeof g_cachedVehicleText,
                          "In vehicle (0x%08X)%s", uid, g_vehicleGodMode ? " [God]" : "");
        } else {
            std::snprintf(g_cachedVehicleText, sizeof g_cachedVehicleText, "On foot");
        }
        uint8_t* posOwner = veh ? veh : player;
        void* node = *reinterpret_cast<void**>(posOwner + 0x58);
        if (Readable(node, 0xc0)) {
            const float* m = reinterpret_cast<const float*>(static_cast<const uint8_t*>(node) + 0x80);
            std::snprintf(g_cachedCoordsText, sizeof g_cachedCoordsText,
                          "X %.1f   Y %.1f   Z %.1f",
                          static_cast<double>(m[12]), static_cast<double>(m[13]),
                          static_cast<double>(m[14]));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

}  // namespace

bool GameplayModsVerified() { return Verified(); }

void GameplayModsTick() {
    if (!Verified()) return;
    if (g_invincibleIgnore) {
        SehApplyInvincibleIgnore(true, false);
    } else if (g_godMode) {
        SehApplyGodMode(true, false);
    }
    if (g_infiniteAmmo) SehApplyAmmo(true, true, true);
    if (g_neverWanted) {
        if (g_cachedHeatLevel > 0) SehCopSetHeat(0);
    }
    if (g_vehicleGodMode) SehMaintainVehicle(false, true, true);
    SehRefreshReadouts();
}

void GameplayPanicReset() {
    if (!Verified()) return;
    if (g_cachedSimPaused) {
        SehSetSimPaused(false);
        g_cachedSimPaused = false;
    }
    if (g_cachedSimSpeed != 1.0f) {
        SehSetSimSpeed(1.0f);
        g_cachedSimSpeed = 1.0f;
    }
}

// ---- Player & Combat --------------------------------------------------------

bool GameplayInvincibleIgnore() { return g_invincibleIgnore; }

std::string GameplaySetInvincibleIgnore(bool on) {
    if (!Verified()) return "Invincibility: executable mismatch";
    g_invincibleIgnore = on;
    if (!SehApplyInvincibleIgnore(on, true)) {
        return on ? "Invincibility (NPCs ignore): armed (waiting for player)"
                  : "Invincibility (NPCs ignore): OFF";
    }
    return on ? "Invincibility ON - invulnerable & all NPCs ignore player"
              : "Invincibility OFF - NPCs & hostiles aware of player again";
}

bool GameplayGodMode() { return g_godMode; }

std::string GameplaySetGodMode(bool on) {
    if (!Verified()) return "God mode: executable mismatch";
    g_godMode = on;
    const bool effectiveInvuln = on || g_invincibleIgnore;
    if (!SehApplyGodMode(effectiveInvuln, on))
        return on ? "God mode: armed (waiting for player)" : "God mode: off";
    if (!on && g_invincibleIgnore)
        return "God mode: OFF (Invincibility mode still keeping player invulnerable)";
    return on ? "God mode: ON - player is invulnerable" : "God mode: OFF - normal damage restored";
}

std::string GameplayRefillHealth() {
    if (!Verified()) return "Health: executable mismatch";
    if (!SehApplyGodMode(g_godMode || g_invincibleIgnore, true)) return "Health: enter the world first";
    return "Health: refilled to 100%";
}

float GameplayMaxHealth() { return g_cachedMaxHealth; }

std::string GameplaySetMaxHealth(float maxHp) {
    if (!Verified()) return "Max health: executable mismatch";
    const float clamped = std::clamp(maxHp, 100.0f, 1000.0f);
    if (!SehSetMaxHealth(clamped)) return "Max health: enter the world first";
    g_cachedMaxHealth = clamped;
    char buf[80];
    std::snprintf(buf, sizeof buf, "Max health: set to %.0f HP", static_cast<double>(clamped));
    return buf;
}

bool GameplayInfiniteAmmo() { return g_infiniteAmmo; }

std::string GameplaySetInfiniteAmmo(bool on) {
    if (!Verified()) return "Infinite ammo: executable mismatch";
    g_infiniteAmmo = on;
    const int res = SehApplyAmmo(on, true, on);
    if (res <= 0)
        return on ? "Infinite ammo: armed (waiting for player)" : "Infinite ammo: off";
    return on ? "Infinite ammo: ON - bottomless reserve & clip" : "Infinite ammo: OFF";
}

std::string GameplayRefillAmmo() {
    if (!Verified()) return "Ammo: executable mismatch";
    const int res = SehApplyAmmo(g_infiniteAmmo, false, true);
    if (res < 2) return "Ammo: equip a firearm in the world first";
    return "Ammo: equipped weapon replenished";
}

std::string GameplayPlayerHealthSummary() { return g_cachedHealthText; }

// ---- World Clock, Wind & Simulation -----------------------------------------

float GameplayClockHour() { return g_cachedClockHour; }

std::string GameplaySetClockHour(float hour) {
    if (!Verified()) return "Daylight clock: executable mismatch";
    const float clamped = std::clamp(hour, 0.0f, 23.9f);
    if (!SehSetTodTime(clamped * 3600.0f)) return "Daylight clock: enter the world first";
    g_cachedClockHour = clamped;
    const int hh = static_cast<int>(clamped);
    const int mm = static_cast<int>((clamped - static_cast<float>(hh)) * 60.0f + 0.5f) % 60;
    char buf[80];
    std::snprintf(buf, sizeof buf, "Daylight clock: %02d:%02d", hh, mm);
    return buf;
}

float GameplayClockSpeed() { return g_cachedClockSpeed; }

std::string GameplaySetClockSpeed(float gameSecPerRealSec) {
    if (!Verified()) return "Clock speed: executable mismatch";
    const float clamped = std::clamp(gameSecPerRealSec, 0.0f, 240.0f);
    if (!SehSetTodScale(clamped)) return "Clock speed: enter the world first";
    g_cachedClockSpeed = clamped;
    g_clockFrozen = (clamped == 0.0f);
    if (clamped > 0.0f) g_savedClockScale = clamped;
    char buf[80];
    std::snprintf(buf, sizeof buf, "Clock speed: %.0f game sec/s", static_cast<double>(clamped));
    return buf;
}

bool GameplayClockFrozen() { return g_clockFrozen; }

std::string GameplaySetClockFrozen(bool frozen) {
    if (!Verified()) return "Freeze clock: executable mismatch";
    if (frozen && g_cachedClockSpeed > 0.0f) g_savedClockScale = g_cachedClockSpeed;
    const float target = frozen ? 0.0f : (g_savedClockScale > 0.0f ? g_savedClockScale : 30.0f);
    if (!SehSetTodScale(target)) return "Freeze clock: enter the world first";
    g_clockFrozen = frozen;
    g_cachedClockSpeed = target;
    return frozen ? "Daylight clock: frozen" : "Daylight clock: advancing again";
}

float GameplayWindSpeed() { return g_windSpeed; }
float GameplayWindDirectionDeg() { return g_windDirDeg; }

std::string GameplaySetWindSpeed(float speed) {
    if (!Verified()) return "Wind: executable mismatch";
    g_windSpeed = std::clamp(speed, 0.0f, 30.0f);
    const float rad = g_windDirDeg * (3.14159265f / 180.0f);
    if (!SehSetWind(rad, g_windSpeed)) return "Wind: enter the world first";
    char buf[80];
    std::snprintf(buf, sizeof buf, "Wind speed: %.1f m/s", static_cast<double>(g_windSpeed));
    return buf;
}

std::string GameplaySetWindDirectionDeg(float degrees) {
    if (!Verified()) return "Wind: executable mismatch";
    g_windDirDeg = std::clamp(degrees, 0.0f, 360.0f);
    const float rad = g_windDirDeg * (3.14159265f / 180.0f);
    if (!SehSetWind(rad, g_windSpeed)) return "Wind: enter the world first";
    char buf[80];
    std::snprintf(buf, sizeof buf, "Wind direction: %.0f deg", static_cast<double>(g_windDirDeg));
    return buf;
}

float GameplaySimSpeed() { return g_cachedSimSpeed; }

std::string GameplaySetSimSpeed(float scale) {
    if (!Verified()) return "Game speed: executable mismatch";
    const float clamped = std::clamp(scale, 0.10f, 2.50f);
    if (!SehSetSimSpeed(clamped)) return "Game speed: unavailable";
    g_cachedSimSpeed = clamped;
    char buf[80];
    std::snprintf(buf, sizeof buf, "Game simulation speed: %.2fx", static_cast<double>(clamped));
    return buf;
}

bool GameplaySimPaused() { return g_cachedSimPaused; }

std::string GameplaySetSimPaused(bool paused) {
    if (!Verified()) return "Simulation pause: executable mismatch";
    if (!SehSetSimPaused(paused)) return "Simulation pause: unavailable";
    g_cachedSimPaused = paused;
    return paused ? "Simulation: paused (F10 also unpauses)" : "Simulation: resumed";
}

// ---- Police, Pedestrians & Traffic ------------------------------------------

bool GameplayNeverWanted() { return g_neverWanted; }

std::string GameplaySetNeverWanted(bool on) {
    if (!Verified()) return "Police: executable mismatch";
    g_neverWanted = on;
    if (!SehCopSetNeverWanted(on || g_invincibleIgnore))
        return on ? "Never wanted: armed" : "Never wanted: off";
    return on ? "Never wanted: ON - police ignore player" : "Never wanted: OFF - normal police response";
}

bool GameplayCopsEnabled() { return g_cachedCopsEnabled; }

std::string GameplaySetCopsEnabled(bool on) {
    if (!Verified()) return "Police: executable mismatch";
    if (!SehCopSetEnabled(on)) return "Police: CopSystem not ready";
    g_cachedCopsEnabled = on;
    return on ? "Police system: enabled" : "Police system: disabled";
}

std::string GameplayClearHeat() {
    if (!Verified()) return "Police: executable mismatch";
    if (!SehCopSetHeat(0)) return "Police: CopSystem not ready";
    g_cachedHeatLevel = 0;
    return "Police: heat cleared and chase cooled down";
}

int GameplayHeatLevel() { return g_cachedHeatLevel; }

std::string GameplaySetHeatLevel(int level) {
    if (!Verified()) return "Police: executable mismatch";
    const int clamped = std::clamp(level, 0, 5);
    if (clamped > 0 && g_neverWanted) {
        g_neverWanted = false;
        SehCopSetNeverWanted(false);
    }
    if (!SehCopSetHeat(clamped)) return "Police: CopSystem not ready";
    g_cachedHeatLevel = clamped;
    char buf[80];
    std::snprintf(buf, sizeof buf, "Police heat level: %d / 5", clamped);
    return buf;
}

std::string GameplayHeatSummary() { return g_cachedHeatText; }

bool GameplayAmbientPeds() { return g_cachedAmbientPeds; }

std::string GameplaySetAmbientPeds(bool on) {
    if (!Verified()) return "Ambient peds: executable mismatch";
    if (!SehSetAmbientPeds(on)) return "Ambient peds: PedSpawnManager not ready";
    g_cachedAmbientPeds = on;
    return on ? "Ambient pedestrians: enabled" : "Ambient pedestrians: cleared and disabled";
}

bool GameplayTrafficEnabled() { return g_cachedTrafficEnabled; }

std::string GameplaySetTrafficEnabled(bool on) {
    if (!Verified()) return "Traffic: executable mismatch";
    if (!SehSetTrafficEnabled(on)) return "Traffic: WheeledVehicleManager not ready";
    g_cachedTrafficEnabled = on;
    return on ? "Street traffic: enabled" : "Street traffic: disabled";
}

float GameplayTrafficDensity() { return g_cachedTrafficDensity; }

std::string GameplaySetTrafficDensity(float scale) {
    if (!Verified()) return "Traffic density: executable mismatch";
    const float clamped = std::clamp(scale, 0.0f, 4.0f);
    if (!SehSetTrafficDensity(clamped)) return "Traffic density: unavailable";
    g_cachedTrafficDensity = clamped;
    char buf[80];
    std::snprintf(buf, sizeof buf, "Traffic density: %.2fx", static_cast<double>(clamped));
    return buf;
}

std::string GameplayClearTraffic() {
    if (!Verified()) return "Traffic: executable mismatch";
    if (!SehClearTraffic()) return "Traffic: WheeledVehicleManager not ready";
    return "Traffic: cleared nearby vehicles";
}

// ---- Vehicle Tools ----------------------------------------------------------

std::string GameplayRepairVehicle() {
    if (!Verified()) return "Vehicle: executable mismatch";
    const int res = SehMaintainVehicle(true, false, false);
    if (res <= 0) return "Vehicle: enter a car, bike, or boat first";
    return "Vehicle: chassis, damage rig, and engine fully repaired";
}

bool GameplayVehicleGodMode() { return g_vehicleGodMode; }

std::string GameplaySetVehicleGodMode(bool on) {
    if (!Verified()) return "Vehicle: executable mismatch";
    g_vehicleGodMode = on;
    SehMaintainVehicle(on, true, on);
    return on ? "Indestructible vehicle: ON" : "Indestructible vehicle: OFF";
}

std::string GameplayFlipVehicle() {
    if (!Verified()) return "Vehicle: executable mismatch";
    if (!SehFlipCurrentVehicle()) return "Vehicle: enter a vehicle first";
    return "Vehicle: flipped upright";
}

std::string GameplayVehicleStatus() { return g_cachedVehicleText; }

// ---- Fast Travel & Waypoint -------------------------------------------------

std::string GameplayTravelToWaypoint() {
    if (!Verified()) return "Fast travel: executable mismatch";
    Vec3 wp{};
    const int st = SehReadWaypoint(&wp);
    if (st == 0) return "Waypoint: enter the world first";
    if (st < 0) return "Waypoint: place a GPS marker on the map first";

    float m[16];
    bool isVeh = false;
    if (!SehReadTargetMatrix(m, &isVeh)) return "Waypoint: player transform not ready";

    Vec3 dest = wp;
    Vec3 ground{};
    if (SehResolveGround(wp, &ground)) {
        dest = ground;
        dest.z += isVeh ? 0.6f : 0.35f;
    } else {
        dest.z += 1.0f;
    }
    m[12] = dest.x;
    m[13] = dest.y;
    m[14] = dest.z;
    m[15] = 1.0f;
    if (!SehTeleportMatrix(m)) return "Waypoint: travel dispatch failed";

    char buf[112];
    std::snprintf(buf, sizeof buf, "Moved %s to GPS waypoint (%.0f, %.0f, %.0f)",
                  isVeh ? "vehicle" : "player",
                  static_cast<double>(dest.x), static_cast<double>(dest.y),
                  static_cast<double>(dest.z));
    return buf;
}

std::string GameplayTravelToFreeCam() {
    if (!Verified()) return "Fast travel: executable mismatch";
    float camPos[3] = {};
    if (!FreeCamCurrentPosition(camPos))
        return "Drop at free camera: switch Free Camera on first";

    float m[16];
    bool isVeh = false;
    if (!SehReadTargetMatrix(m, &isVeh)) return "Drop at free camera: player not in world";
    m[12] = camPos[0];
    m[13] = camPos[1];
    m[14] = camPos[2];
    m[15] = 1.0f;
    if (!SehTeleportMatrix(m)) return "Drop at free camera: travel dispatch failed";

    char buf[112];
    std::snprintf(buf, sizeof buf, "Dropped %s at camera (%.0f, %.0f, %.0f)",
                  isVeh ? "vehicle" : "player",
                  static_cast<double>(camPos[0]), static_cast<double>(camPos[1]),
                  static_cast<double>(camPos[2]));
    return buf;
}

std::string GameplaySaveBookmark() {
    if (!Verified()) return "Bookmark: executable mismatch";
    bool isVeh = false;
    if (!SehReadTargetMatrix(g_bookmarkMatrix, &isVeh))
        return "Bookmark: enter the world first";
    g_hasBookmark = true;
    char buf[112];
    std::snprintf(buf, sizeof buf, "Saved position (%.1f, %.1f, %.1f)",
                  static_cast<double>(g_bookmarkMatrix[12]),
                  static_cast<double>(g_bookmarkMatrix[13]),
                  static_cast<double>(g_bookmarkMatrix[14]));
    return buf;
}

bool GameplayHasBookmark() { return g_hasBookmark; }

std::string GameplayTravelToBookmark() {
    if (!Verified()) return "Bookmark: executable mismatch";
    if (!g_hasBookmark) return "Bookmark: save a position first";
    if (!SehTeleportMatrix(g_bookmarkMatrix)) return "Bookmark: enter the world first";
    char buf[112];
    std::snprintf(buf, sizeof buf, "Returned to saved position (%.1f, %.1f, %.1f)",
                  static_cast<double>(g_bookmarkMatrix[12]),
                  static_cast<double>(g_bookmarkMatrix[13]),
                  static_cast<double>(g_bookmarkMatrix[14]));
    return buf;
}

std::string GameplayStepForward(float metres) {
    if (!Verified()) return "Step forward: executable mismatch";
    float m[16];
    bool isVeh = false;
    if (!SehReadTargetMatrix(m, &isVeh)) return "Step forward: enter the world first";
    float fx = m[0], fy = m[1];
    const float len = std::sqrt(fx * fx + fy * fy);
    if (len > 0.001f) { fx /= len; fy /= len; } else { fx = 1.0f; fy = 0.0f; }
    m[12] += fx * metres;
    m[13] += fy * metres;
    m[14] += 0.25f;
    if (!SehTeleportMatrix(m)) return "Step forward: dispatch failed";
    char buf[80];
    std::snprintf(buf, sizeof buf, "Stepped %.0f m forward", static_cast<double>(metres));
    return buf;
}

std::string GameplayStepUp(float metres) {
    if (!Verified()) return "Step up: executable mismatch";
    float m[16];
    bool isVeh = false;
    if (!SehReadTargetMatrix(m, &isVeh)) return "Step up: enter the world first";
    m[14] += metres;
    if (!SehTeleportMatrix(m)) return "Step up: dispatch failed";
    char buf[80];
    std::snprintf(buf, sizeof buf, "Lifted %.0f m upward", static_cast<double>(metres));
    return buf;
}

std::string GameplayPlayerCoords() { return g_cachedCoordsText; }

}  // namespace game
}  // namespace tw
