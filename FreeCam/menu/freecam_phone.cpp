// Experimental native phone/valet stat-gate test for the researched TW build.
// No SDK addresses, fake phone UI, fabricated contacts or vehicle-spawning calls.
#include "freecam_phone.h"
#include "game_hooks.h"
#include "log.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace tw { namespace game {
namespace {
constexpr uintptr_t kPlayer = 0x23f25f8, kTrackerGlobal = 0x25d87f0;
constexpr uintptr_t kSetter = 0x53ef20, kPdaCall = 0x52fe79, kValetCall = 0x52fec0;
uintptr_t savedTracker = 0, savedSnapshot = 0;
unsigned char original[2] = {}, changed[2] = {};
bool active = false, faulted = false;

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
bool matches(uintptr_t b, uintptr_t rva, const unsigned char* bytes, size_t n) {
    return readable(reinterpret_cast<void*>(b+rva), n) &&
           std::memcmp(reinterpret_cast<void*>(b+rva), bytes, n) == 0;
}
bool verified(uintptr_t b) {
    const unsigned char setter[] = {0x40,0x57,0x48,0x83,0xec,0x30,0x48,0xc7,0x44,0x24,0x20,0xfe,0xff,0xff,0xff};
    const unsigned char pda[] = {0x44,0x0f,0xb6,0xc6,0xba,0x04,0,0,0,0x49,0x8b,0xcd,0xe8,0x96,0xf0,0,0};
    const unsigned char valet[] = {0xba,0x05,0,0,0,0x49,0x8b,0xcd,0xe8,0x53,0xf0,0,0};
    return b && matches(b,kSetter,setter,sizeof setter) && matches(b,kPdaCall,pda,sizeof pda) &&
           matches(b,kValetCall,valet,sizeof valet);
}
// Resolves afresh before every operation. No game object is kept alive by this mod.
bool resolve(uintptr_t b, bool requirePlayer, uintptr_t* tracker, uintptr_t* snapshot) {
    __try {
        if (!readable((void*)(b+kTrackerGlobal),8)) return false;
        if (requirePlayer) {
            if (!readable((void*)(b+kPlayer),8)) return false;
            auto player = *reinterpret_cast<uint8_t**>(b+kPlayer);
            if (!readable(player,0x70) || !(*reinterpret_cast<uint16_t*>(player+0x4c) & 0x4000)) return false;
        }
        auto t = *reinterpret_cast<uintptr_t*>(b+kTrackerGlobal);
        if (!readable((void*)t,0x1849) || (*reinterpret_cast<uint8_t*>(t+0x1848)&1)) return false;
        auto s = *reinterpret_cast<uintptr_t*>(t+0x1810);
        if (!readable((void*)s,0x28a)) return false;
        *tracker=t; *snapshot=s; return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// This invokes the game's setter and its listeners; render/window thread safety has
// not been established, and an exception guard cannot catch every possible failure.
bool setStat(uintptr_t b, uintptr_t tracker, int index, bool value) {
    __try {
        using Setter = void (*)(void*, int, bool);
        reinterpret_cast<Setter>(b+kSetter)((void*)tracker,index,value);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { faulted = true; return false; }
}
}

bool PhoneAttemptActive() { return active; }
std::string PhoneTryEnable() {
    if (active) return "Phone trial already active; close menu and try Up";
    if (faulted) return "Phone trial disabled after fault; restart game";
    uintptr_t b = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)), t=0, s=0;
    if (!verified(b)) return "Phone trial: executable does not match";
    if (!resolve(b,true,&t,&s)) return "Phone trial: enter world and wait for player/profile";
    if (!EnsureThreadAllocator()) return "Phone trial: game allocator unavailable";
    __try {
        original[0] = *reinterpret_cast<uint8_t*>(s+0x288);
        original[1] = *reinterpret_cast<uint8_t*>(s+0x289);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return "Phone trial: snapshot unreadable"; }
    if (original[0] > 1 || original[1] > 1) return "Phone trial: unexpected stat layout; no change";
    savedTracker=t; savedSnapshot=s; changed[0]=changed[1]=0; active=true;
    for (int i=0; i<2; ++i) {
        if (original[i]) continue;
        uintptr_t currentT=0,currentS=0;
        if (!resolve(b,true,&currentT,&currentS) || currentT!=t || currentS!=s) {
            TW_Log("Phone trial: tracker changed during enable; undo may be unavailable");
            return "Phone trial interrupted; use Undo and check log";
        }
        changed[i]=1; // remember even if a listener faults after the write
        if (!setStat(b,t,4+i,true)) {
            TW_Log("Phone trial: setter faulted on stat %d; undo may be unavailable",4+i);
            return "Phone trial faulted; use Undo, restart if needed";
        }
        if (!resolve(b,true,&currentT,&currentS) || currentT!=t || currentS!=s) {
            TW_Log("Phone trial: snapshot changed after setting stat %d",4+i);
            return "Phone trial: profile changed; use Undo and check save";
        }
        unsigned char applied = 0;
        __try { applied = *reinterpret_cast<uint8_t*>(s+0x288+i); }
        __except(EXCEPTION_EXECUTE_HANDLER) { return "Phone trial: cannot verify gates; use Undo"; }
        if (applied != 1) return "Phone trial: gate was not set; use Undo and check log";
    }
    TW_Log("Phone trial: requested PDA/valet gates (previous %d/%d); UI/calls not verified",original[0],original[1]);
    return "Phone gates requested: close menu and try Up; UI/calls unverified";
}
std::string PhoneUndo() {
    if (!active) return "Phone trial: nothing to undo";
    uintptr_t b = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)), t=0, s=0;
    if (!verified(b) || !resolve(b,false,&t,&s) || t!=savedTracker || s!=savedSnapshot) {
        // Never write into a newly loaded profile or a potentially recycled object.
        active=false; changed[0]=changed[1]=0;
        TW_Log("Phone trial: cannot undo after tracker/snapshot changed; inspect saved progress");
        return "Phone trial: profile changed; undo skipped, check saved progress";
    }
    if (faulted || !EnsureThreadAllocator()) return "Phone trial: undo unavailable; restart and check save";
    for (int i=0; i<2; ++i) {
        if (!changed[i]) continue;
        uintptr_t currentT=0,currentS=0;
        if (!resolve(b,false,&currentT,&currentS) || currentT!=t || currentS!=s)
            return "Phone trial: profile changed during undo; check save";
        unsigned char value=0;
        __try { value = *reinterpret_cast<uint8_t*>(s+0x288+i); }
        __except(EXCEPTION_EXECUTE_HANDLER) { return "Phone trial: undo read failed"; }
        if (value > 1) return "Phone trial: unexpected value; undo skipped, check save";
        if (value == 1) {
            if (!setStat(b,t,4+i,original[i]!=0)) return "Phone trial: undo faulted; restart and check save";
            if (!resolve(b,false,&currentT,&currentS) || currentT!=t || currentS!=s)
                return "Phone trial: profile changed during undo; check save";
            __try { value = *reinterpret_cast<uint8_t*>(s+0x288+i); }
            __except(EXCEPTION_EXECUTE_HANDLER) { return "Phone trial: undo verification failed"; }
            if (value != original[i]) return "Phone trial: undo not applied; check save";
        }
        changed[i]=0;
    }
    active=false;
    TW_Log("Phone trial: undo requested for changed flags; saved progress may have changed");
    return "Phone trial: previous gates restored in current profile; check saved progress";
}
} }
