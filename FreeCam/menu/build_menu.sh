#!/bin/sh
# Builds the debug menu with the Free Camera entry, from the menu's own sources.
#
#   ./build_menu.sh /path/to/TestingSkybox
#
# Needs zig (https://ziglang.org) - it carries the MinGW headers and libraries, so
# this builds on Linux, macOS or Windows without Visual Studio.
#
# The menu's source repository does not contain spawn_guard.S (the crash-guarded
# trampoline), so the C fallback below stands in for it. Spawning is not reachable
# from the menu any more, so the guarded call is never taken.
set -e
cd "$(dirname "$0")"

SRC=${1:?usage: build_menu.sh /path/to/TestingSkybox}
if [ -z "${ZIG:-}" ]; then
    if command -v zig >/dev/null 2>&1; then
        ZIG=zig
    elif [ -x "$HOME/.local/bin/zig" ]; then
        ZIG="$HOME/.local/bin/zig"
    else
        ZIG=zig
    fi
fi
OUT=build

if [ ! -f "$SRC/menu_core.cpp" ]; then
    echo "$SRC does not look like a TestingSkybox checkout" >&2
    exit 2
fi

echo "== assembling sources"
rm -rf "$OUT"
mkdir -p "$OUT/src" "$OUT/win" "$OUT/lib"

cp "$SRC"/*.h "$SRC"/*.cpp "$OUT/src/"
mv "$OUT/src/game_hooks.h" "$OUT/src/menu_core.h" "$OUT/" 2>/dev/null || true
cp "$OUT/src/spawn_guard.h" "$OUT/win/"
cp "$OUT/src/log.h" "$OUT/win/" 2>/dev/null || true

# the patched files and the new module, over the top of the checkout's copies
cp patched/menu_core.h "$OUT/menu_core.h"
cp patched/menu_core.h "$OUT/src/menu_core.h"
cp patched/menu_core.cpp "$OUT/src/menu_core.cpp"
cp patched/win_menu.cpp "$OUT/src/win_menu.cpp"
cp patched/dinput8_proxy.cpp "$OUT/src/dinput8_proxy.cpp"
cp freecam_menu.rc freecam_menu.manifest "$OUT/src/"
mkdir -p "$OUT/src/assets"
cp assets/triadmenu_bg.png assets/triadmenu_dragon.png "$OUT/src/assets/"
cp freecam_game.h freecam_game.cpp freecam_spawn.h freecam_spawn.cpp \
   freecam_spawn_models.h \
   freecam_animation.h freecam_animation.cpp \
   freecam_phone.h freecam_phone.cpp phone_ui.h phone_ui.cpp menu_repeat.h frame_pacer.h \
   freecam_noclip.h freecam_noclip.cpp freecam_weather.h freecam_weather.cpp \
   freecam_sky.h freecam_sky.cpp \
   freecam_hologram.h freecam_hologram.cpp \
   freecam_unlock.h freecam_unlock.cpp \
   freecam_unlock_rules.h freecam_unlock_rules.cpp json_util.h \
   freecam_wardrobe.h freecam_wardrobe.cpp freecam_wardrobe_data.h \
   freecam_sd_gameplay.h freecam_sd_gameplay.cpp \
   freecam_render_tweaker.h freecam_render_tweaker.cpp \
   input_block.h input_block.cpp "$OUT/src/"
cp ../src/freecam.h ../src/freecam.c "$OUT/src/"

echo "== spawn guard fallback"
cat > "$OUT/src/spawn_guard_stub.cpp" <<'EOF'
// Stand-in for spawn_guard.S, which is not in the menu's public repository.
#include "../win/spawn_guard.h"
extern "C" {
volatile long g_spawnFaulted = 0;
volatile long g_spawnTries = 0;
volatile int tw_in_spawn = 0;
void* tw_spawn_target = nullptr;
void tw_spawn_fail(void) {}
void tw_spawn_guarded(void* idOut, void* hashPtr, const void* matrix, int flags) {
    typedef void (*Fn)(void*, void*, const void*, int, void*, void*);
    Fn fn = (Fn)tw_spawn_target;
    if (!fn) return;
    tw_in_spawn = 1;
    fn(idOut, hashPtr, matrix, flags, nullptr, nullptr);
    tw_in_spawn = 0;
}
// Same guarded call, but it hands back what the game function returned. The spawn call's
// whole point is the object it creates, so a caller that needs it cannot use the void one.
void* tw_spawn_call(void* target, void* a1, void* a2, const void* a3, int flags) {
    typedef void* (*Fn)(void*, void*, const void*, int, void*, void*);
    Fn fn = (Fn)target;
    if (!fn) return nullptr;
    tw_spawn_target = target;
    tw_in_spawn = 1;
    void* result = fn(a1, a2, a3, flags, nullptr, nullptr);
    tw_in_spawn = 0;
    return result;
}
}
EOF

echo "== import library for D3DCOMPILER_47.dll (MinGW ships 46 and below)"
printf 'LIBRARY D3DCOMPILER_47.dll\nEXPORTS\n    D3DCompile\n' > "$OUT/lib/d3dcompiler_47.def"
printf 'void D3DCompile(void) {}\n' > "$OUT/lib/stub.c"
$ZIG cc -target x86_64-windows-gnu -shared -o "$OUT/lib/fake.dll" "$OUT/lib/stub.c" \
    "$OUT/lib/d3dcompiler_47.def" -Wl,/implib:"$OUT/lib/d3dcompiler_47.lib"

echo "== compiling"
cd "$OUT"
JOBS=$(nproc 2>/dev/null || echo 4)
RUNNING=0
PIDS=""

compile_cpp() {
    echo "   $1"
    $ZIG c++ -target x86_64-windows-gnu -std=c++17 -fms-extensions -c -O2 -w -I. -Iwin -Isrc \
        -o "$(basename "$1" .cpp).o" "$1"
}

for f in src/dinput8_proxy.cpp src/win_menu.cpp src/menu_core.cpp src/log.cpp \
         src/game_hooks.cpp src/asset_names.cpp src/spawn_guard_stub.cpp \
         src/freecam_game.cpp src/freecam_spawn.cpp src/freecam_noclip.cpp \
         src/freecam_animation.cpp src/freecam_phone.cpp src/phone_ui.cpp \
         src/freecam_weather.cpp src/freecam_sky.cpp src/freecam_hologram.cpp \
         src/freecam_unlock.cpp src/freecam_unlock_rules.cpp \
         src/freecam_wardrobe.cpp src/freecam_sd_gameplay.cpp \
         src/freecam_render_tweaker.cpp src/input_block.cpp \
         src/imgui.cpp src/imgui_draw.cpp \
         src/imgui_tables.cpp src/imgui_widgets.cpp src/imgui_impl_win32.cpp \
         src/imgui_impl_dx11.cpp; do
    compile_cpp "$f" &
    PIDS="$PIDS $!"
    RUNNING=$((RUNNING + 1))
    if [ "$RUNNING" -ge "$JOBS" ]; then
        for pid in $PIDS; do
            wait "$pid" || exit 1
        done
        PIDS=""
        RUNNING=0
    fi
done
echo "   src/freecam.c"
$ZIG cc -target x86_64-windows-gnu -std=c99 -c -O2 -w -Isrc -o freecam.o src/freecam.c &
PIDS="$PIDS $!"
for pid in $PIDS; do
    wait "$pid" || exit 1
done

echo "== resources (version information and a manifest, for the scanners)"
$ZIG rc -- src/freecam_menu.rc freecam_menu.res.o

echo "== linking"
$ZIG c++ -target x86_64-windows-gnu -shared -O2 -o dinput8.dll \
    ./*.o lib/d3dcompiler_47.lib \
    -ld3d11 -ldxgi -ldwmapi -lgdi32 -luser32 -lshell32 -lole32 -lxinput1_3 \
    -lwindowscodecs \
    -ldinput8 -lversion -lwinmm

mkdir -p ../dist
cp dinput8.dll ../dist/dinput8.dll
rm -f ./*.pdb ./*.lib
echo "== done: dist/dinput8.dll"
ls -l ../dist/dinput8.dll
