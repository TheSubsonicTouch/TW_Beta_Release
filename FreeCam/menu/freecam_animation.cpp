// Experimental player animation requests. Addresses verified against the archived TW exe;
// this is not a Sleeping Dogs DE plugin. No pointer to an animation node is retained.
#include "freecam_animation.h"
#include "input_block.h"
#include "freecam_noclip.h"
#include "log.h"
#include "game_hooks.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>

namespace tw { namespace game {
namespace {
const char* const kNames[] = {
    "LOC_Stand_Idle", "LOC_Stand_Idle_Alert", "LOC_Stand_Idle_BreathHeavy",
    "LOC_Stand_Idle_Look1", "LOC_Stand_Idle_Look2", "LOC_Stand_Tired1",
    "LOC_Stand_LookWatch", "LOC_Stand_Stretch_Neck", "DancingIdle_01",
    "DancingIdle_02", "DancingIdle_03", "PED_Dance_Loop_Male_01"
};
// The later names are candidates from Sleeping Dogs' symbol dictionary, not confirmed
// Triad Wars assets. The actual game's animation tree is queried before use.
constexpr uintptr_t kPlayer = 0x23f25f8, kSymbols = 0x1b8300;
constexpr uintptr_t kAnimComponent = 0x5b0870, kPlay = 0x3e3d30;
constexpr uintptr_t kAnimDatabase = 0x25a1320, kTreeFind = 0x1a63e0;
constexpr ULONGLONG kTimeoutMs = 8000;
uintptr_t g_owner = 0, g_creature = 0;
ULONGLONG g_deadline = 0;
bool g_running = false, g_f10 = false, g_faulted = false;
char g_status[100] = "idle";

uintptr_t base() { return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); }
bool readable(const void* ptr, size_t size) {
    if (!ptr || !size) return false;
    uintptr_t at = reinterpret_cast<uintptr_t>(ptr), end = at + size;
    if (end < at) return false;
    while (at < end) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof m) || m.State != MEM_COMMIT ||
            (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        uintptr_t next = reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize;
        if (next <= at) return false;
        at = next;
    }
    return true;
}
bool verified() {
    const auto b = base(); if (!b) return false;
    const unsigned char play[] = {0x48,0x8b,0xc4,0x57,0x48,0x81,0xec,0xf0,0,0,0};
    const unsigned char component[] = {0x48,0x8b,0x41,0x68,0x48,0x8b,0x80,0xa0,0,0,0};
    const unsigned char hash[] = {0x41,0x83,0xc8,0xff,0x4c,0x8b,0xca,0x4c,0x8b,0xd1};
    const unsigned char tree[] = {0x4c,0x8d,0x49,0x20,0x48,0x8b,0xc1,0x49,0x3b,0xc9};
    return readable((void*)(b+kPlay),sizeof play) && !std::memcmp((void*)(b+kPlay),play,sizeof play) &&
           readable((void*)(b+kAnimComponent),sizeof component) && !std::memcmp((void*)(b+kAnimComponent),component,sizeof component) &&
           readable((void*)(b+kSymbols),sizeof hash) && !std::memcmp((void*)(b+kSymbols),hash,sizeof hash) &&
           readable((void*)(b+kTreeFind),sizeof tree) && !std::memcmp((void*)(b+kTreeFind),tree,sizeof tree);
}
// Resolved every time; the player can change or be deleted during a loading screen.
bool playerCreature(uintptr_t* owner, uintptr_t* creature) {
    const uintptr_t b = base();
    __try {
        if (!b || !readable((void*)(b+kPlayer),8)) return false;
        auto p = *reinterpret_cast<uint8_t**>(b+kPlayer);
        if (!readable(p,0x70) || !(*reinterpret_cast<uint16_t*>(p+0x4c) & 0x4000)) return false;
        uint32_t count = *reinterpret_cast<uint32_t*>(p+0x60);
        auto entries = *reinterpret_cast<uint8_t**>(p+0x68);
        if (count < 11 || count > 1024 || !readable(entries, 0xb0)) return false;
        // Same checked getter used by the game's own animation task.
        using Getter = void* (*)(void*);
        auto component = reinterpret_cast<uint8_t*>(reinterpret_cast<Getter>(b+kAnimComponent)(p));
        if (!readable(component,0xa0)) return false;
        auto c = *reinterpret_cast<uintptr_t*>(component+0x98);
        if (!readable((void*)c,0x290)) return false;
        *owner = reinterpret_cast<uintptr_t>(p); *creature = c; return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Returns 1 on an accepted node with a resolved animation, 0 on a missing name,
// -1 on a fault. A resolved node is not proof of an on-screen result.
int request(uintptr_t creature, const char* name) {
    __try {
        const uintptr_t b = base();
        uint32_t symbol = 0;
        using Hash = uint32_t* (*)(uint32_t*, const char*);
        reinterpret_cast<Hash>(b+kSymbols)(&symbol,name);
        if (!readable((void*)(b+kAnimDatabase),8)) return 0;
        uintptr_t db = *reinterpret_cast<uintptr_t*>(b+kAnimDatabase);
        if (!readable((void*)db,0x80)) return 0;
        using Find = void* (*)(void*,uint32_t);
        if (!reinterpret_cast<Find>(b+kTreeFind)((void*)(db+0x58),symbol)) return 0;
        using Play = void* (*)(void*,const uint32_t*,int,float,float,float,bool,int*);
        int code = 0;
        void* node = reinterpret_cast<Play>(b+kPlay)((void*)creature,&symbol,kAnimationCyclicMode,0.0f,-1.0f,0.0f,false,&code);
        if (!readable(node,0xc8) || !*reinterpret_cast<uintptr_t*>(static_cast<uint8_t*>(node)+0xc0) || code) return 0;
        return 1;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
void releaseControls() {
    InputBlockAnimationSetActive(false); g_running = false; g_deadline = 0;
}
}
std::vector<std::string> AnimationNames() { return std::vector<std::string>(kNames, kNames + sizeof(kNames)/sizeof(kNames[0])); }
std::string AnimationPlay(const std::string& name) {
    if (g_running) return "Animation: stop the current request first";
    if (g_faulted) return "Animation: disabled after fault; restart the game";
    if (NoclipActive()) return "Animation: turn noclip off first";
    if (!verified()) return "Animation: executable does not match researched build";
    uintptr_t p = 0, c = 0;
    if (!playerCreature(&p,&c)) return "Animation: enter the world and wait for player rig";
    if (!EnsureThreadAllocator()) return "Animation: game allocator unavailable on this thread";
    if (!InputBlockReady()) InputBlockInstall(GetModuleHandleW(nullptr));
    if (!InputBlockReady()) return "Animation: input hold unavailable; no animation requested";
    InputBlockAnimationSetActive(true);
    const int result = request(c,name.c_str());
    if (result != 1) {
        if (result < 0) g_faulted = true;
        releaseControls();
        std::snprintf(g_status,sizeof g_status,"%s",result < 0 ? "request faulted" : "animation not available");
        TW_Log("Animation: %s for %s",g_status,name.c_str());
        return std::string("Animation: ")+g_status;
    }
    g_owner=p; g_creature=c; g_running=true; g_deadline=GetTickCount64()+kTimeoutMs;
    std::snprintf(g_status,sizeof g_status,"requested (8s safety limit)");
    TW_Log("Animation: requested %s; node resolved, visual playback not verified",name.c_str());
    return "Animation loop requested: "+name+" (F10 stops; 8s limit)";
}
std::string AnimationStop() {
    bool was = g_running;
    // Releasing controls is unconditional, even if player or rig vanished.
    releaseControls();
    uintptr_t p=0,c=0;
    if (was && verified() && playerCreature(&p,&c) && p==g_owner && c==g_creature) {
        // Blend back to the engine's fallback idle; never reuse a possibly freed node.
        int result=request(c,"LOC_Stand_Idle");
        TW_Log("Animation: stop requested, fallback idle result %d",result);
    }
    g_owner=g_creature=0;
    std::snprintf(g_status,sizeof g_status,"stopped / controls released");
    return was ? "Animation stop requested; controls released" : "Animation: not playing";
}
void AnimationTick() {
    bool key = (GetAsyncKeyState(VK_F10)&0x8000)!=0;
    bool edge = key && !g_f10; g_f10=key;
    if (!g_running) return;
    uintptr_t p=0,c=0;
    if (edge || NoclipActive() || GetTickCount64() >= g_deadline || !playerCreature(&p,&c) || p!=g_owner || c!=g_creature)
        AnimationStop();
}
const char* AnimationStatus() { return g_status; }
} }
