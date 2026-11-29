// freecam_animation.cpp - Categorized Player & NPC animation browser and bank streamer
// for retail TriadWars.exe (x64, SHA-256 6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b).
//
// Why the earlier experimental module failed when playing an animation:
//   1. Its 18 hardcoded clip names ("A_Idle_Stand_01", "M_Combo_Punch_01", "E_Taunt_01", ...)
//      were placeholder strings that do not exist in UFG's AnimationDataBase.
//   2. Unstreamed NPC / combat / ambient animation banks (.abk) were never requested via
//      AnimationDataBaseSystem::LoadAnimBank (0x3e2a90).
//   3. The player's ActionController (ActionTreeComponent + 0xc0) kept mKeepAlive (+0x25)
//      active on \Global\Player\Default\Idle, fighting or overriding Creature::PlayAnimation.
//
// This implementation:
//   - Provides 10 curated Player & NPC categories (222 authentic clips/nodes from UFG's
//     ActionTree & AnimationDataBase) plus a dynamic "Live Loaded (In Memory)" category
//     that walks AnimationDataBase->mAnimations (db + 0x58) and resolves qSymbolUC hashes.
//   - Streams required animation banks non-blockingly via AnimationDataBaseSystem::LoadAnimBank
//     (0x3e2a90) and polls IsStreamedIn (0x3e2950) / mAnimations RB-tree each frame.
//   - Extracts clip qSymbolUC UIDs (+0x9c) directly from ActionNodePlayable AnimationTracks
//     via ActionNode::FindWithOldPath (0x29dcf0) when an entry is backed by an ActionTree path.
//   - Pauses the player's ActionController cleanly (mKeepAlive = 0 + ActionController::Stop
//     0x2a3270) while a custom animation is playing, and restores normal player Idle/control
//     on Stop (mKeepAlive = 1 + ActionController::Play 0x2a0730 OpeningBranch reset).
#define WIN32_LEAN_AND_MEAN
#include "freecam_animation.h"
#include "freecam_animation_catalog.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "game_hooks.h"
#include "log.h"

namespace tw {
namespace game {
namespace {

// ---- Verified TriadWars.exe RVAs --------------------------------------------
constexpr uintptr_t kRvaLocalPlayer       = 0x23f25f8;  // SimObjectCharacter*
constexpr uintptr_t kRvaActionRoot        = 0x257f8c0;  // ActionNode::smRoot
constexpr uintptr_t kRvaAnimDatabase      = 0x25a1320;  // AnimationDataBase::sAnimationDataBase

constexpr uintptr_t kRvaTreeFind          = 0x1a63e0;   // qTreeRB::Get(tree, uid)
constexpr uintptr_t kRvaSymbolCase        = 0x1b82a0;   // qSymbol::create_from_string(&sym, str)
constexpr uintptr_t kRvaSymbolUpper       = 0x1b8300;   // qSymbolUC::create_from_string(&sym, str)
constexpr uintptr_t kRvaActionFindPath    = 0x29dcf0;   // ActionNode::FindWithOldPath(unused, path)
constexpr uintptr_t kRvaActionPlayNode    = 0x2a0130;   // ActionController::Play(ac, playable, force)
constexpr uintptr_t kRvaActionPlayReset   = 0x2a0730;   // ActionController::Play(ac) -> OpeningBranch
constexpr uintptr_t kRvaActionStop        = 0x2a3270;   // ActionController::Stop(ac)
constexpr uintptr_t kRvaAnimGroupAddRef   = 0x3d86f0;   // AnimationGroup::AddRefCount(group)
constexpr uintptr_t kRvaFindAnimBank      = 0x3df230;   // AnimationDataBase::FindAnimBank(db, name)
constexpr uintptr_t kRvaAnimDbInstance    = 0x3e0850;   // AnimationDataBase::GetInstance()
constexpr uintptr_t kRvaAnimDbSysInstance = 0x3e0860;   // AnimationDataBaseSystem::GetInstance()
constexpr uintptr_t kRvaAnimIsStreamed    = 0x3e2950;   // AnimationDataBase::IsStreamedIn(db, name)
constexpr uintptr_t kRvaAnimDbSysLoadBank = 0x3e2a90;   // AnimationDataBaseSystem::LoadAnimBank(sys, name)
constexpr uintptr_t kRvaCreaturePlay      = 0x3e3d30;   // Creature::PlayAnimation(...)
constexpr uintptr_t kRvaAnimGroupSubRef   = 0x3e5500;   // AnimationGroup::SubRefCount(group)
constexpr uintptr_t kRvaAnimUnloadBank    = 0x3e7c00;   // AnimationDataBase::UnloadAnimBank(db, name)
constexpr uintptr_t kRvaCharAnimComp      = 0x5b0870;   // CharacterAnimationComponent getter

// ---- Verified struct offsets in TriadWars.exe -------------------------------
constexpr size_t kOffSimFlags             = 0x4c;       // uint16_t m_Flags (0x4000 / 0x8000 fast table)
constexpr size_t kOffSimComponents        = 0x68;       // m_Components.p
constexpr size_t kOffActionTreeSlot       = 0x80;       // m_Components.p[8] -> ActionTreeComponent*
constexpr size_t kOffActionController     = 0xc0;       // ActionTreeComponent + 0xc0 -> mActionController
constexpr size_t kOffAcCurrentNode        = 0x10;       // ActionController::m_currentNode
constexpr size_t kOffAcContext            = 0x18;       // ActionController::m_Context
constexpr size_t kOffAcKeepAlive          = 0x25;       // ActionController::mKeepAlive (uint8_t)
constexpr size_t kOffAnimCompCreature     = 0x98;       // CharacterAnimationComponent + 0x98 -> Creature*
constexpr size_t kOffDbAnimationsTree     = 0x58;       // AnimationDataBase + 0x58 -> mAnimations qTreeRB
constexpr size_t kOffTrackClassUid        = 0x10;       // ITrack::m_TrackClassNameUID
constexpr size_t kOffAnimTrackClipSym     = 0x9c;       // AnimationTrack::mAnimSymbol (uint32_t mUID)

constexpr ULONGLONG kStreamTimeoutMs      = 4000;
constexpr int kLiveCategoryIndex          = static_cast<int>(anim_data::kCuratedCategoryCount);
constexpr const char* kLiveCategoryName   = "Live Loaded (In Memory)";

struct PrologueSig {
    uintptr_t rva;
    uint8_t bytes[8];
};

const PrologueSig kSignatures[] = {
    { kRvaTreeFind,          { 0x4c, 0x8d, 0x49, 0x20, 0x48, 0x8b, 0xc1, 0x49 } },
    { kRvaSymbolCase,        { 0x83, 0xc8, 0xff, 0x4c, 0x8b, 0xc2, 0x4c, 0x8b } },
    { kRvaSymbolUpper,       { 0x41, 0x83, 0xc8, 0xff, 0x4c, 0x8b, 0xca, 0x4c } },
    { kRvaActionFindPath,    { 0x48, 0x8b, 0xc4, 0x41, 0x56, 0x48, 0x83, 0xec } },
    { kRvaActionPlayNode,    { 0x48, 0x85, 0xd2, 0x0f, 0x84, 0x6e, 0x01, 0x00 } },
    { kRvaActionPlayReset,   { 0x48, 0x8b, 0x51, 0x18, 0x45, 0x33, 0xc0, 0x48 } },
    { kRvaActionStop,        { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x80, 0x3d } },
    { kRvaAnimGroupAddRef,   { 0xff, 0x81, 0xb4, 0x00, 0x00, 0x00, 0xff, 0x81 } },
    { kRvaFindAnimBank,      { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b } },
    { kRvaAnimDbInstance,    { 0x48, 0x8b, 0x05, 0xc9, 0x0a, 0x1c, 0x02, 0xc3 } },
    { kRvaAnimDbSysInstance, { 0x48, 0x8b, 0x05, 0x51, 0x0a, 0x1c, 0x02, 0xc3 } },
    { kRvaAnimIsStreamed,    { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83 } },
    { kRvaAnimDbSysLoadBank, { 0x40, 0x53, 0x48, 0x81, 0xec, 0x80, 0x00, 0x00 } },
    { kRvaCreaturePlay,      { 0x48, 0x8b, 0xc4, 0x57, 0x48, 0x81, 0xec, 0xf0 } },
    { kRvaAnimGroupSubRef,   { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83 } },
    { kRvaAnimUnloadBank,    { 0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74 } },
    { kRvaCharAnimComp,      { 0x48, 0x8b, 0x41, 0x68, 0x48, 0x8b, 0x80, 0xa0 } },
};

using TreeFindFn      = void* (__fastcall*)(void* tree, uint32_t uid);
using SymFn           = uint32_t* (__fastcall*)(uint32_t* out, const char* str);
using FindPathFn      = uint8_t* (__fastcall*)(void* unused, const char* path);
using AcPlayNodeFn    = void (__fastcall*)(void* ac, void* playable, bool forcePlay);
using AcPlayResetFn   = void (__fastcall*)(void* ac);
using AcStopFn        = void (__fastcall*)(void* ac);
using GroupRefFn      = void (__fastcall*)(void* group);
using FindBankFn      = void* (__fastcall*)(void* db, const char* bankName);
using DbInstFn        = uint8_t* (__fastcall*)();
using IsStreamedFn    = bool (__fastcall*)(void* db, const char* bankName);
using LoadBankFn      = void* (__fastcall*)(void* sys, const char* bankName);
using UnloadBankFn    = void (__fastcall*)(void* db, const char* bankName);
using CharAnimCompFn  = uint8_t* (__fastcall*)(void* player);
using CreaturePlayFn  = void* (__fastcall*)(void* creature,
                                            const uint32_t* symUid,
                                            int playMode,
                                            float startTime,
                                            float endTime,
                                            float blendInTime,
                                            bool phaseIn,
                                            int* returnCode);

uintptr_t Base() {
    return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
}

template <typename Fn>
Fn FnAt(uintptr_t rva) {
    return reinterpret_cast<Fn>(Base() + rva);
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

bool Verified() {
    static int state = 0;
    if (state != 0) return state > 0;
    const uintptr_t b = Base();
    if (!b) { state = -1; return false; }
    for (const auto& s : kSignatures) {
        const void* addr = reinterpret_cast<const void*>(b + s.rva);
        if (!Readable(addr, sizeof s.bytes) ||
            std::memcmp(addr, s.bytes, sizeof s.bytes) != 0) {
            TW_Log("anim: signature mismatch at RVA 0x%llx",
                   static_cast<unsigned long long>(s.rva));
            state = -1;
            return false;
        }
    }
    state = 1;
    return true;
}

const char* LookupClipHashName(uint32_t uid) {
    const auto* begin = anim_data::kKnownBipedClipHashes;
    const auto* end = begin + anim_data::kKnownBipedClipHashCount;
    const auto* it = std::lower_bound(
        begin, end, uid,
        [](const anim_data::ClipHashEntry& e, uint32_t target) { return e.uid < target; });
    if (it != end && it->uid == uid) return it->name;
    return nullptr;
}

struct LiveClipEntry {
    std::string label;
    std::string clip;
    uint32_t uid = 0;
};

struct ActiveBankLease {
    char name[96] = {};
    bool weLoaded = false;
    bool weAddedRef = false;
};

struct PendingStreamRequest {
    bool active = false;
    char label[128] = {};
    char clip[96] = {};
    char bank[96] = {};
    char actionPath[256] = {};
    uint32_t clipUid = 0;
    bool weLoadedBank = false;
    bool loop = true;
    ULONGLONG startTick = 0;
};

int g_categoryIndex = 0;
bool g_loopEnabled = true;
bool g_playingOverride = false;
bool g_prevF10Down = false;
uintptr_t g_activePlayerPtr = 0;
char g_statusBuf[160] = "idle";
std::vector<LiveClipEntry> g_liveClips;
ActiveBankLease g_bankLease;
PendingStreamRequest g_pending;

void SetStatusText(const char* text) {
    std::snprintf(g_statusBuf, sizeof g_statusBuf, "%s", text ? text : "idle");
}

uint8_t* ResolvePlayer(uintptr_t b) {
    if (!Readable(reinterpret_cast<const void*>(b + kRvaLocalPlayer), 8)) return nullptr;
    auto* player = *reinterpret_cast<uint8_t**>(b + kRvaLocalPlayer);
    if (!Readable(player, 0x80)) return nullptr;
    const uintptr_t vt = *reinterpret_cast<uintptr_t*>(player);
    if (vt < b || vt >= b + 0x03000000u) return nullptr;
    return player;
}

uint8_t* ResolveActionController(uint8_t* player) {
    if (!player) return nullptr;
    const uint16_t flags = *reinterpret_cast<uint16_t*>(player + kOffSimFlags);
    if ((flags & 0xc000u) == 0) return nullptr;
    auto* entries = *reinterpret_cast<uint8_t**>(player + kOffSimComponents);
    if (!Readable(entries, kOffActionTreeSlot + 0x10)) return nullptr;
    auto* atComp = *reinterpret_cast<uint8_t**>(entries + kOffActionTreeSlot);
    if (!Readable(atComp, kOffActionController + 0x80)) return nullptr;
    return atComp + kOffActionController;
}

uint8_t* ResolveAnimDatabase(uintptr_t b) {
    if (!Readable(reinterpret_cast<const void*>(b + kRvaAnimDatabase), 8)) return nullptr;
    auto* db = *reinterpret_cast<uint8_t**>(b + kRvaAnimDatabase);
    if (!Readable(db, 0xa0)) return nullptr;
    return db;
}

uint32_t GetAnimationTrackClassUid() {
    static uint32_t cached = 0;
    if (cached != 0) return cached;
    uint32_t tmp = 0;
    FnAt<SymFn>(kRvaSymbolCase)(&tmp, "AnimationTrack");
    cached = tmp;
    return cached;
}

// Extracts mAnimSymbol (+0x9c) from the first AnimationTrack inside an ActionNodePlayable
// resolved from ActionNode::FindWithOldPath(nullptr, actionPath).
uint32_t SehExtractClipUidFromActionPath(const char* actionPath, void* actionContext) {
    if (!actionPath || !*actionPath) return 0;
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaActionRoot), 8)) return 0;
        if (!*reinterpret_cast<void**>(b + kRvaActionRoot)) return 0;

        uint8_t* node = FnAt<FindPathFn>(kRvaActionFindPath)(nullptr, actionPath);
        if (!Readable(node, 0x30)) return 0;

        // First try Match(m_Context) at vtable + 0xc8 so ConditionGroups resolve to their
        // playable leaf; if Match returns null (e.g. NPC-only condition), fall back to node
        // itself in case actionPath already names the leaf ActionNodePlayable.
        uint8_t* playable = node;
        const uintptr_t vt = *reinterpret_cast<uintptr_t*>(node);
        if (Readable(reinterpret_cast<const void*>(vt + 0x120), 8) && actionContext) {
            using MatchFn = uint8_t* (__fastcall*)(void*, void*);
            auto matchFn = *reinterpret_cast<MatchFn*>(vt + 0xc8);
            if (matchFn) {
                uint8_t* matched = matchFn(node, actionContext);
                if (Readable(matched, 0x30)) playable = matched;
            }
        }

        const uintptr_t pvt = *reinterpret_cast<uintptr_t*>(playable);
        if (!Readable(reinterpret_cast<const void*>(pvt + 0x120), 8)) return 0;
        using GetTracksFn = uint8_t* (__fastcall*)(void*);
        auto getTracks = *reinterpret_cast<GetTracksFn*>(pvt + 0x118);
        if (!getTracks) return 0;
        uint8_t* trackGroup = getTracks(playable);
        if (!Readable(trackGroup, 0x20)) return 0;

        const uint32_t rawCount = *reinterpret_cast<uint32_t*>(trackGroup + 0x10) & 0x7fffffffu;
        if (rawCount == 0 || rawCount > 64) return 0;
        const int64_t arrOff = *reinterpret_cast<int64_t*>(trackGroup + 0x18);
        uint8_t* table = trackGroup + 0x18 + arrOff;
        if (!Readable(table, static_cast<size_t>(rawCount) * 8u)) return 0;

        const uint32_t animTrackClass = GetAnimationTrackClassUid();
        for (uint32_t i = 0; i < rawCount; ++i) {
            uint8_t* slot = table + static_cast<size_t>(i) * 8u;
            const int64_t rel = *reinterpret_cast<int64_t*>(slot);
            if (!rel) continue;
            uint8_t* track = slot + rel;
            if (!Readable(track, kOffAnimTrackClipSym + 8)) continue;
            const uint32_t cls = *reinterpret_cast<uint32_t*>(track + kOffTrackClassUid);
            if (cls == animTrackClass) {
                const uint32_t uid = *reinterpret_cast<uint32_t*>(track + kOffAnimTrackClipSym);
                if (uid != 0 && uid != 0xffffffffu) return uid;
            }
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void SehUnloadBankByName(const char* bankName) {
    if (!bankName || !*bankName) return;
    __try {
        EnsureThreadAllocator();
        uint8_t* db = FnAt<DbInstFn>(kRvaAnimDbInstance)();
        if (Readable(db, 0xa0)) {
            FnAt<UnloadBankFn>(kRvaAnimUnloadBank)(db, bankName);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TW_Log("anim: SEH unloading bank '%s'", bankName);
    }
}

void SehAddRefBankByName(const char* bankName, bool* outAdded) {
    if (outAdded) *outAdded = false;
    if (!bankName || !*bankName) return;
    __try {
        uint8_t* db = FnAt<DbInstFn>(kRvaAnimDbInstance)();
        void* grp = Readable(db, 0xa0) ? FnAt<FindBankFn>(kRvaFindAnimBank)(db, bankName) : nullptr;
        if (Readable(grp, 0xc0)) {
            FnAt<GroupRefFn>(kRvaAnimGroupAddRef)(grp);
            if (outAdded) *outAdded = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SehReleaseBankLease() {
    if (!g_bankLease.name[0]) return;
    __try {
        EnsureThreadAllocator();
        uint8_t* db = FnAt<DbInstFn>(kRvaAnimDbInstance)();
        if (Readable(db, 0xa0)) {
            if (g_bankLease.weAddedRef) {
                void* grp = FnAt<FindBankFn>(kRvaFindAnimBank)(db, g_bankLease.name);
                if (Readable(grp, 0xc0)) {
                    FnAt<GroupRefFn>(kRvaAnimGroupSubRef)(grp);
                }
            } else if (g_bankLease.weLoaded) {
                FnAt<UnloadBankFn>(kRvaAnimUnloadBank)(db, g_bankLease.name);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TW_Log("anim: SEH while releasing bank '%s'", g_bankLease.name);
    }
    g_bankLease = ActiveBankLease{};
}

void SehAcquireExistingBankRef(const char* bankName) {
    if (!bankName || !*bankName) return;
    if (std::strcmp(g_bankLease.name, bankName) == 0) return;
    SehReleaseBankLease();
    __try {
        uint8_t* db = FnAt<DbInstFn>(kRvaAnimDbInstance)();
        if (!Readable(db, 0xa0)) return;
        void* grp = FnAt<FindBankFn>(kRvaFindAnimBank)(db, bankName);
        if (Readable(grp, 0xc0)) {
            FnAt<GroupRefFn>(kRvaAnimGroupAddRef)(grp);
            std::snprintf(g_bankLease.name, sizeof g_bankLease.name, "%s", bankName);
            g_bankLease.weAddedRef = true;
            g_bankLease.weLoaded = false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool SehBeginBankStream(const char* bankName, bool* outWeLoaded) {
    if (outWeLoaded) *outWeLoaded = false;
    if (!bankName || !*bankName) return false;
    __try {
        EnsureThreadAllocator();
        uint8_t* db = FnAt<DbInstFn>(kRvaAnimDbInstance)();
        if (!Readable(db, 0xa0)) return false;
        void* existing = FnAt<FindBankFn>(kRvaFindAnimBank)(db, bankName);
        if (existing) {
            if (outWeLoaded) *outWeLoaded = false;
            return true;
        }
        uint8_t* sys = FnAt<DbInstFn>(kRvaAnimDbSysInstance)();
        if (!Readable(sys, 0x20)) return false;
        FnAt<LoadBankFn>(kRvaAnimDbSysLoadBank)(sys, bankName);
        if (outWeLoaded) *outWeLoaded = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TW_Log("anim: SEH starting bank stream '%s'", bankName);
        return false;
    }
}

bool SehIsClipLoaded(uint32_t clipUid) {
    if (clipUid == 0 || clipUid == 0xffffffffu) return false;
    const uintptr_t b = Base();
    __try {
        uint8_t* db = ResolveAnimDatabase(b);
        if (!db) return false;
        void* node = FnAt<TreeFindFn>(kRvaTreeFind)(db + kOffDbAnimationsTree, clipUid);
        return node != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehIsBankStreamed(const char* bankName) {
    if (!bankName || !*bankName) return false;
    __try {
        uint8_t* db = FnAt<DbInstFn>(kRvaAnimDbInstance)();
        if (!Readable(db, 0xa0)) return false;
        return FnAt<IsStreamedFn>(kRvaAnimIsStreamed)(db, bankName);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int SehPlayClipUid(uint32_t clipUid, bool loop, const char* actionPathFallback) {
    const uintptr_t b = Base();
    __try {
        EnsureThreadAllocator();
        uint8_t* player = ResolvePlayer(b);
        if (!player) return -1;  // player not in world
        uint8_t* animComp = FnAt<CharAnimCompFn>(kRvaCharAnimComp)(player);
        if (!Readable(animComp, kOffAnimCompCreature + 8)) return -2;
        void* creature = *reinterpret_cast<void**>(animComp + kOffAnimCompCreature);
        if (!Readable(creature, 0x80)) return -2;

        uint8_t* ac = ResolveActionController(player);

        if (clipUid != 0 && clipUid != 0xffffffffu && SehIsClipLoaded(clipUid)) {
            if (ac) {
                ac[kOffAcKeepAlive] = 0;  // pause OpeningBranch auto-reentry while clip runs
                FnAt<AcStopFn>(kRvaActionStop)(ac);
            }
            int rc = 0;
            const int mode = loop ? kAnimationCyclicMode : kAnimationNormalMode;
            void* poseNode = FnAt<CreaturePlayFn>(kRvaCreaturePlay)(
                creature, &clipUid, mode, 0.0f, -1.0f, 0.15f, false, &rc);
            if (poseNode != nullptr) {
                g_playingOverride = true;
                g_activePlayerPtr = reinterpret_cast<uintptr_t>(player);
                return 1;
            }
            // Restore keep-alive if PlayAnimation unexpectedly returned null
            if (ac) {
                ac[kOffAcKeepAlive] = 1;
                FnAt<AcPlayResetFn>(kRvaActionPlayReset)(ac);
            }
        }

        // Fallback: play ActionNode directly on ActionController if path is available
        if (ac && actionPathFallback && *actionPathFallback) {
            uint8_t* node = FnAt<FindPathFn>(kRvaActionFindPath)(nullptr, actionPathFallback);
            if (Readable(node, 0x30)) {
                ac[kOffAcKeepAlive] = 1;
                FnAt<AcPlayNodeFn>(kRvaActionPlayNode)(ac, node, true);
                g_playingOverride = true;
                g_activePlayerPtr = reinterpret_cast<uintptr_t>(player);
                return 2;
            }
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TW_Log("anim: SEH in SehPlayClipUid(0x%08x)", clipUid);
        return -3;
    }
}

bool SehRestorePlayerIdle() {
    const uintptr_t b = Base();
    __try {
        EnsureThreadAllocator();
        uint8_t* player = ResolvePlayer(b);
        if (!player) return false;
        uint8_t* ac = ResolveActionController(player);
        if (!ac) return false;
        ac[kOffAcKeepAlive] = 1;
        void* ctx = *reinterpret_cast<void**>(ac + kOffAcContext);
        if (Readable(ctx, 0x20) && *reinterpret_cast<void**>(static_cast<uint8_t*>(ctx) + 0x18)) {
            FnAt<AcPlayResetFn>(kRvaActionPlayReset)(ac);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        TW_Log("anim: SEH restoring player ActionController");
        return false;
    }
}

int SehCollectLiveAnimationUids(uint32_t* outUids, int maxUids) {
    if (!outUids || maxUids <= 0) return 0;
    const uintptr_t b = Base();
    int count = 0;
    __try {
        uint8_t* db = ResolveAnimDatabase(b);
        if (!db) return 0;
        uint8_t* tree = db + kOffDbAnimationsTree;
        uint8_t* nullNode = tree + 0x20;
        uint8_t* rootParent = *reinterpret_cast<uint8_t**>(tree + 0x00);
        if (!Readable(rootParent, 0x28)) return 0;

        uint8_t* stack[256];
        int sp = 0;
        auto pushNode = [&](uint8_t* n) {
            if (!n || n == nullNode || n == tree || sp >= 256) return;
            const uintptr_t addr = reinterpret_cast<uintptr_t>(n) & ~uintptr_t(1);
            if (!addr || reinterpret_cast<uint8_t*>(addr) == nullNode ||
                reinterpret_cast<uint8_t*>(addr) == tree) return;
            if (!Readable(reinterpret_cast<const void*>(addr), 0x28)) return;
            stack[sp++] = reinterpret_cast<uint8_t*>(addr);
        };

        pushNode(*reinterpret_cast<uint8_t**>(tree + 0x08));
        pushNode(*reinterpret_cast<uint8_t**>(tree + 0x10));

        int visited = 0;
        while (sp > 0 && visited < 8192 && count < maxUids) {
            uint8_t* cur = stack[--sp];
            ++visited;
            const uint32_t uid = *reinterpret_cast<uint32_t*>(cur + 0x18);
            if (uid != 0 && uid != 0xffffffffu) {
                outUids[count++] = uid;
            }
            pushNode(*reinterpret_cast<uint8_t**>(cur + 0x08));
            pushNode(*reinterpret_cast<uint8_t**>(cur + 0x10));
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void ScanLiveAnimations(std::vector<LiveClipEntry>* out) {
    out->clear();
    static uint32_t s_uidBuf[4096];
    const int n = SehCollectLiveAnimationUids(s_uidBuf, 4096);
    for (int i = 0; i < n; ++i) {
        const uint32_t uid = s_uidBuf[i];
        if (const char* name = LookupClipHashName(uid)) {
            LiveClipEntry e;
            e.label = name;
            e.clip = name;
            e.uid = uid;
            out->push_back(std::move(e));
        }
    }
    std::sort(out->begin(), out->end(),
              [](const LiveClipEntry& a, const LiveClipEntry& b2) { return a.label < b2.label; });
    out->erase(std::unique(out->begin(), out->end(),
                           [](const LiveClipEntry& a, const LiveClipEntry& b2) {
                               return a.uid == b2.uid;
                           }),
               out->end());
}

uint32_t ResolveEntryUid(const char* clip, const char* actionPath, void* actionContext) {
    if (clip && *clip) {
        uint32_t uid = 0;
        FnAt<SymFn>(kRvaSymbolUpper)(&uid, clip);
        if (uid != 0 && uid != 0xffffffffu) return uid;
    }
    if (actionPath && *actionPath) {
        return SehExtractClipUidFromActionPath(actionPath, actionContext);
    }
    return 0;
}

const anim_data::CatalogEntry* FindCatalogEntry(const std::string& key) {
    if (key.empty()) return nullptr;
    // 1. Prefer active category first so duplicate labels across categories stay exact.
    if (g_categoryIndex >= 0 && g_categoryIndex < kLiveCategoryIndex) {
        const auto& cat = anim_data::kCuratedCategories[g_categoryIndex];
        for (size_t i = 0; i < cat.count; ++i) {
            if (key == cat.entries[i].label || key == cat.entries[i].clip) {
                return &cat.entries[i];
            }
        }
    }
    // 2. Search all curated categories by label, then by clip name.
    for (size_t c = 0; c < anim_data::kCuratedCategoryCount; ++c) {
        const auto& cat = anim_data::kCuratedCategories[c];
        for (size_t i = 0; i < cat.count; ++i) {
            if (key == cat.entries[i].label) return &cat.entries[i];
        }
    }
    for (size_t c = 0; c < anim_data::kCuratedCategoryCount; ++c) {
        const auto& cat = anim_data::kCuratedCategories[c];
        for (size_t i = 0; i < cat.count; ++i) {
            if (cat.entries[i].clip[0] && key == cat.entries[i].clip) return &cat.entries[i];
        }
    }
    return nullptr;
}

}  // namespace

std::vector<std::string> AnimationCategoryNames() {
    std::vector<std::string> out;
    out.reserve(anim_data::kCuratedCategoryCount + 1);
    for (size_t i = 0; i < anim_data::kCuratedCategoryCount; ++i) {
        out.emplace_back(anim_data::kCuratedCategories[i].name);
    }
    out.emplace_back(kLiveCategoryName);
    return out;
}

int AnimationCategoryIndex() {
    return g_categoryIndex;
}

std::vector<std::string> AnimationSetCategory(int index) {
    const int maxIdx = kLiveCategoryIndex;
    g_categoryIndex = std::clamp(index, 0, maxIdx);
    if (g_categoryIndex == kLiveCategoryIndex && Verified()) {
        ScanLiveAnimations(&g_liveClips);
    }
    return AnimationNames();
}

std::vector<std::string> AnimationNames() {
    std::vector<std::string> out;
    if (g_categoryIndex >= 0 && g_categoryIndex < kLiveCategoryIndex) {
        const auto& cat = anim_data::kCuratedCategories[g_categoryIndex];
        out.reserve(cat.count);
        for (size_t i = 0; i < cat.count; ++i) {
            out.emplace_back(cat.entries[i].label);
        }
        return out;
    }

    // Live Loaded (In Memory) category
    if (g_liveClips.empty() && Verified()) {
        ScanLiveAnimations(&g_liveClips);
    }
    if (g_liveClips.empty()) {
        out.emplace_back("(Click 'Refresh loaded animations' in world)");
        return out;
    }
    out.reserve(g_liveClips.size());
    for (const auto& e : g_liveClips) {
        out.push_back(e.label);
    }
    return out;
}

bool AnimationLoop() {
    return g_loopEnabled;
}

std::string AnimationSetLoop(bool loop) {
    g_loopEnabled = loop;
    return loop ? "Animation loop: ON (repeats until stopped)"
                : "Animation loop: OFF (plays once)";
}

std::string AnimationRefreshLive() {
    if (!Verified()) return "Animations: executable signature mismatch";
    ScanLiveAnimations(&g_liveClips);
    char buf[112];
    std::snprintf(buf, sizeof buf, "Scanned memory: %zu loaded character clips ready",
                  g_liveClips.size());
    SetStatusText(buf);
    return buf;
}

std::string AnimationPlay(const std::string& labelOrClip) {
    if (!Verified()) {
        SetStatusText("unavailable (exe mismatch)");
        return "Animation: TriadWars.exe signature mismatch";
    }
    if (labelOrClip.empty() || labelOrClip[0] == '(') {
        return "Animation: enter the world and refresh loaded clips first";
    }

    const uintptr_t b = Base();
    uint8_t* player = ResolvePlayer(b);
    if (!player) {
        SetStatusText("waiting for player in world");
        return "Animation: enter the world first";
    }

    // Cancel any previous pending stream before starting a new request.
    if (g_pending.active && g_pending.weLoadedBank && g_pending.bank[0]) {
        SehUnloadBankByName(g_pending.bank);
    }
    g_pending = PendingStreamRequest{};

    void* actionCtx = nullptr;
    if (uint8_t* ac = ResolveActionController(player)) {
        if (Readable(ac + kOffAcContext, 8)) actionCtx = *reinterpret_cast<void**>(ac + kOffAcContext);
    }

    // 1. Check Live Loaded category match first when browsing Live Loaded.
    if (g_categoryIndex == kLiveCategoryIndex) {
        for (const auto& live : g_liveClips) {
            if (live.label == labelOrClip || live.clip == labelOrClip) {
                SehReleaseBankLease();
                const int res = SehPlayClipUid(live.uid, g_loopEnabled, nullptr);
                if (res > 0) {
                    char msg[144];
                    std::snprintf(msg, sizeof msg, "Playing: %s [%s]",
                                  live.label.c_str(), g_loopEnabled ? "Loop" : "Once");
                    SetStatusText(msg);
                    return msg;
                }
            }
        }
    }

    // 2. Resolve curated catalog entry (or raw clip name fallback).
    const anim_data::CatalogEntry* entry = FindCatalogEntry(labelOrClip);
    const char* dispLabel  = entry ? entry->label      : labelOrClip.c_str();
    const char* clipName   = entry ? entry->clip       : labelOrClip.c_str();
    const char* bankName   = entry ? entry->bank       : "";
    const char* actionPath = entry ? entry->actionPath : "";

    uint32_t clipUid = ResolveEntryUid(clipName, actionPath, actionCtx);

    // 3. Fast path: clip is already resident in AnimationDataBase->mAnimations!
    if (clipUid != 0 && SehIsClipLoaded(clipUid)) {
        SehAcquireExistingBankRef(bankName);
        const int res = SehPlayClipUid(clipUid, g_loopEnabled, actionPath);
        if (res > 0) {
            char msg[144];
            std::snprintf(msg, sizeof msg, "Playing: %s [%s]",
                          dispLabel, g_loopEnabled ? "Loop" : "Once");
            SetStatusText(msg);
            return msg;
        }
    }

    // 4. Stream required animation bank asynchronously via AnimationDataBaseSystem::LoadAnimBank.
    if (bankName && *bankName) {
        bool weLoaded = false;
        if (SehBeginBankStream(bankName, &weLoaded)) {
            g_pending.active = true;
            std::snprintf(g_pending.label, sizeof g_pending.label, "%s", dispLabel);
            std::snprintf(g_pending.clip, sizeof g_pending.clip, "%s", clipName ? clipName : "");
            std::snprintf(g_pending.bank, sizeof g_pending.bank, "%s", bankName);
            std::snprintf(g_pending.actionPath, sizeof g_pending.actionPath, "%s",
                          actionPath ? actionPath : "");
            g_pending.clipUid = clipUid;
            g_pending.weLoadedBank = weLoaded;
            g_pending.loop = g_loopEnabled;
            g_pending.startTick = GetTickCount64();

            char msg[160];
            std::snprintf(msg, sizeof msg, "Streaming '%s' for %s...", bankName, dispLabel);
            SetStatusText(msg);
            return msg;
        }
    }

    // 5. Direct ActionTree path fallback when no bank stream is needed/available.
    if (actionPath && *actionPath) {
        const int res = SehPlayClipUid(clipUid, g_loopEnabled, actionPath);
        if (res > 0) {
            char msg[144];
            std::snprintf(msg, sizeof msg, "Playing: %s [ActionTree]", dispLabel);
            SetStatusText(msg);
            return msg;
        }
    }

    char err[160];
    std::snprintf(err, sizeof err, "Clip '%s' is not packed in this scene — try another or Live Loaded",
                  dispLabel);
    SetStatusText("clip bank unavailable here");
    return err;
}

std::string AnimationStop() {
    if (!Verified()) return "Animation: executable mismatch";

    // Cancel any in-flight bank stream.
    if (g_pending.active) {
        if (g_pending.weLoadedBank && g_pending.bank[0]) {
            SehUnloadBankByName(g_pending.bank);
        }
        g_pending = PendingStreamRequest{};
    }

    const bool restored = SehRestorePlayerIdle();
    SehReleaseBankLease();
    g_playingOverride = false;
    g_activePlayerPtr = 0;

    SetStatusText("idle");
    return restored ? "Animation stopped - player control restored"
                    : "Animation stopped";
}

void AnimationTick() {
    if (!Verified()) return;

    // F10 emergency stop support.
    const bool f10Down = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (f10Down && !g_prevF10Down && (g_playingOverride || g_pending.active)) {
        AnimationStop();
    }
    g_prevF10Down = f10Down;

    // Clear override state if player entity despawned / respawned during loading.
    const uintptr_t b = Base();
    uint8_t* player = ResolvePlayer(b);
    if (g_playingOverride &&
        (!player || reinterpret_cast<uintptr_t>(player) != g_activePlayerPtr)) {
        g_playingOverride = false;
        g_activePlayerPtr = 0;
        SehReleaseBankLease();
        SetStatusText("idle");
    }

    if (!g_pending.active) return;
    if (!player) {
        g_pending = PendingStreamRequest{};
        SetStatusText("idle");
        return;
    }

    // Re-attempt UID extraction once bank/nodes are ready if needed.
    if (g_pending.clipUid == 0) {
        void* actionCtx = nullptr;
        if (uint8_t* ac = ResolveActionController(player)) {
            if (Readable(ac + kOffAcContext, 8)) actionCtx = *reinterpret_cast<void**>(ac + kOffAcContext);
        }
        g_pending.clipUid = ResolveEntryUid(g_pending.clip, g_pending.actionPath, actionCtx);
    }

    const bool clipReady = (g_pending.clipUid != 0 && SehIsClipLoaded(g_pending.clipUid));
    const bool bankReady = SehIsBankStreamed(g_pending.bank);

    if (clipReady || bankReady) {
        if (g_pending.clipUid == 0 && g_pending.actionPath[0]) {
            void* actionCtx = nullptr;
            if (uint8_t* ac = ResolveActionController(player)) {
                if (Readable(ac + kOffAcContext, 8))
                    actionCtx = *reinterpret_cast<void**>(ac + kOffAcContext);
            }
            g_pending.clipUid = SehExtractClipUidFromActionPath(g_pending.actionPath, actionCtx);
        }

        // Transfer bank ownership into g_bankLease before playing.
        SehReleaseBankLease();
        std::snprintf(g_bankLease.name, sizeof g_bankLease.name, "%s", g_pending.bank);
        g_bankLease.weLoaded = g_pending.weLoadedBank;
        g_bankLease.weAddedRef = false;
        if (!g_bankLease.weLoaded) {
            SehAddRefBankByName(g_bankLease.name, &g_bankLease.weAddedRef);
        }

        const int res = SehPlayClipUid(g_pending.clipUid, g_pending.loop, g_pending.actionPath);
        if (res > 0) {
            char msg[144];
            std::snprintf(msg, sizeof msg, "Playing: %s [%s]",
                          g_pending.label, g_pending.loop ? "Loop" : "Once");
            SetStatusText(msg);
            g_pending = PendingStreamRequest{};
            return;
        }

        // Bank streamed in, but specific clip was stripped from Triad Wars archive.
        if (bankReady) {
            SehReleaseBankLease();
            char msg[144];
            std::snprintf(msg, sizeof msg, "Unavailable in TW archive: %s", g_pending.label);
            SetStatusText(msg);
            g_pending = PendingStreamRequest{};
            return;
        }
    }

    if (GetTickCount64() - g_pending.startTick > kStreamTimeoutMs) {
        if (g_pending.weLoadedBank && g_pending.bank[0]) {
            SehUnloadBankByName(g_pending.bank);
        }
        char msg[144];
        std::snprintf(msg, sizeof msg, "Bank '%s' not found in TW data", g_pending.bank);
        SetStatusText(msg);
        g_pending = PendingStreamRequest{};
    }
}

const char* AnimationStatus() {
    return g_statusBuf;
}

bool AnimationActive() {
    return g_playingOverride || g_pending.active;
}

}  // namespace game
}  // namespace tw
