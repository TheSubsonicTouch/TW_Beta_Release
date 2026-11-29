Free camera for the Triad Wars debug menu
========================================

This folder is the patch to TheSubsonicTouch/TestingSkybox (the menu's source) that
adds a Free Camera entry, plus the built dinput8.dll.

WHAT WAS ADDED
--------------

    freecam_game.h / freecam_game.cpp     the camera: find it, hook it, fly it
    ../src/freecam.c, freecam.h           the portable half (poses, matrices, the movement
                                          state machine, world/view pairing and detection)
    freecam_unlock.h / freecam_unlock.cpp the "unlock all content" work on the profile:
                                          rivals off cooldown, the whole job catalogue,
                                          the challenge opted into, the shops' contents
    freecam_unlock_rules.h / .cpp         what that writes into state.json, as plain C++
                                          over the JSON tree - unit tested in tests/
    json_util.h                           the menu's JSON reader/writer (from the menu's
                                          own repository), vendored so the rules build
    freecam_animation.h / .cpp            categorized Player & NPC animation browser,
                                          non-blocking AnimationDataBaseSystem bank streamer,
                                          ActionController override/restore, and live RAM scanner
    freecam_animation_catalog.h           10 curated Player & NPC categories (222 entries) +
                                          4,837 sorted biped qSymbolUC clip hashes
    freecam_wardrobe.h / .cpp             the wardrobe outfit / top / pants mixer
    freecam_sd_gameplay.h / .cpp          Sleeping Dogs gameplay ports (SD-ModMenu /
                                          TheoryEngine): Invincibility (NPCs ignore player),
                                          God mode, health/ammo, daylight clock/wind/sim speed,
                                          police heat & traffic, vehicle repair/flip/invuln,
                                          GPS waypoint & bookmark fast travel
    freecam_render_tweaker.h / .cpp       Sleeping Dogs RenderTweaker & Camera-Mod ports:
                                          Gameplay FOV override, HUD/minimap/health/damage
                                          toggles, 11 RenderFrameFeatures toggles, LOD scale
    patched/menu_core.h                   DebugHooks, collapsible sections, slider precision,
                                          rainbow accent, and Sleeping Dogs menu sections
    patched/menu_core.cpp                 builds the menu model and section hierarchy
    patched/win_menu.cpp                  redesigned ImGui overlay, search filter, interactive
                                          pill/slider/selector controls, input blocking & hooks

Nothing else in the menu changed.

THE MATRIX LAYOUT (build 6)
--------------------------

Builds 1 to 5 wrote the camera basis in the wrong order and the whole flight worked
backwards because of it. The log settles it: at 14:10:09 the same camera prints both
matrices, and they are inverses of each other.

    +0x40 view   [ -0.996 -0.014  0.086 |  0.087 -0.155  0.984 | -0.000  0.988  0.156
                   | 1477.117 -111.211 684.829 ]
    +0x80 world  [ -0.996  0.087 -0.000 | -0.014 -0.155  0.988 |  0.086  0.984  0.156
                   | 1411.382 -819.282 3.070 ]

* In the world matrix the rows ARE the axes: right (-0.996 0.087 0), up
  (-0.014 -0.155 0.988) and backwards (0.086 0.984 0.156), and the translation is the
  eye - which is the player's position, 1411.382 -819.282 3.070.
* In the view matrix the rows hold the COMPONENTS of those axes: row 0 is
  (right.x, up.x, backwards.x). Its translation is minus each axis' dot with the eye,
  so it is 1477.117 ..., not the position.
* The third axis is backwards, not forward: the camera looks down its own -Z, so
  forward = -(third axis). Decoded that way the camera looks 9 degrees down at a
  player standing 3.5 units away, at yaw 175. That is a camera, and the numbers are
  checked in tests/ (test_game_camera_matrix).

Reading the third ROW as forward - builds 1 to 5 - happens to be right only when the
camera faces exactly -Y, which the logged cameras all do; that is why the flight
seemed to work while the picture came out of the back of the camera and the mouse
felt inverted. Writing the world layout into the view slot did the same thing from
the other side. Both are fixed: fc_basis gives a right-handed frame (right = forward
x world up), fc_mat_from_pose writes both layouts, fc_pose_from_view reads the
components out of the third block (m[2], m[6], m[10]) and only falls back to a
forward-only comparison for a rolled camera.

WHY THE PLAYBACK KEY STOPPED WORKING, AND THE FIX
----------------------------------

Hotkey::Pressed() consumed the key's edge: the second call in the same tick always
answered no. Build 8 added a frozen-camera guard that asked it twice

    if (g_playKey.Pressed() && fc_frozen(&g_state)) { ... }
    else if (g_playKey.Pressed()) { ... the playback ... }

so when the camera was not frozen the first test ate the press and the second test saw
nothing: the playback key did nothing at all. Pressed() now latches its answer until
NewFrame(), which
the camera thread calls once per tick (BeginHotkeyFrame), so a key can be asked as often
as the code likes. The same bug had already been fixed once by hand for P; latching
means it cannot come back for any of them.

It also thaws a frozen camera before playing, rather than refusing: a playback is the
camera moving, so the key means "show me the shot".

The key itself is J since build 11 (K up to build 10), so it sits next to L and is out of
the way of the WASD hand.

WHAT BUILD 40 CHANGED ABOUT THE PLAYBACK
Playback now uses a time-aware, shape-preserving curve through the recorded keys.
It reaches each key at its recorded time, keeps two-key paths straight, and smooths
velocity at intermediate keys without overshooting their coordinates. FOV and
rotation follow the same approach; yaw still takes the short route. The camera
selector is less eager to swap to a secondary camera, a reacquired camera keeps
the current playback pose, and the view hook reads a coherent pose snapshot.
These are stability improvements, not proof that every game camera switch is
covered. Please test in-game; F10 still releases the camera and controls.

WHAT BUILD 12 CHANGED ABOUT THE PLAYBACK
----------------------------------------

The spline from build 9 is gone. It read as a slide show's opposite - it cut corners (a
right-angle path dipped 0.7 units off the route before the corner) - so the playback is
key to key again, which is what worked and what was asked for.

Two timing faults that could make a playback finish in a few milliseconds (which looks
exactly like a playback that does nothing) are fixed in the core:

  * play_times() checks the recorded key times and, when they are unusable - two keys in
    one instant, or times that do not increase - spaces the keys out at 0.6 s each so the
    path still plays. fc_key_add() enforces the 0.02 s minimum, but a path restored from
    an earlier flight could still end up with keys all but simultaneous.
  * fc_path_resume(st, now) resets the clock fc_key_add() subtracts from, so a key added
    after a restore follows the last key by the real time taken rather than 0.02 s later.
    StartFlying() calls it when it restores the kept path.

While a path is playing the camera thread logs where it has got to every two seconds,
and PeekGameCameraAngles() is skipped during a playback so the game's own camera cannot
compete with the path for the angles.

WHAT BUILD 9 ADDED (playback curve; reverted in build 12)
------------------

K plays the path back as a camera move (fc_play_pose, used by fc_play_step):

  * a cubic Hermite spline through the keys, with the slopes taken from each key's
    neighbours (slope_of), so the camera passes every key with a continuous velocity
    instead of the corner a straight-line lerp produced;
  * the yaw is unwound along the path first, so a pair that crosses +-180 degrees is a
    small turn instead of a full spin;
  * the clock runs straight (the easing was removed in build 10: over a long path the
    first second of an eased shot looked like the playback had not started), so the shot
    lasts exactly as long as the flight did and moves from the first frame;
  * the two ends are the keys themselves, so a playback always begins and finishes on a
    recorded pose, and the pitch stays inside +-89 degrees.

fc_play_pose is public so the tests can sample the curve directly: test_cinematic_
playback checks the corner (velocity continuous through the middle key), the ease at
the start, the short way round at 180 degrees, and the landing on the last key.

WHAT BUILD 8 ADDED
------------------

A frozen camera can aim. This is the second of the three states the camera has:

  flying           the player's controls are held back, the camera flies
  frozen (O)       the player's controls come back, the camera is pinned
  frozen + P       the pinned camera turns to keep the player in frame - fc_look_at /
                   fc_aim_at, exponential smoothing with a 0.14 s time constant, short
                   way round at +-180 degrees, aimed one metre above the player
                   transform (which sits at the character's feet)

fc_freeze() now also drops a move-follow (a follow would carry the frozen camera along)
and thawing clears the aiming. The playback key while frozen thaws the camera first: a
playback would not be seen behind a freeze.

WHAT BUILD 7 ADDED
------------------

    input_block.h / input_block.cpp       holds the game's own controls back while the
                                          camera flies (details below)
    freecam_spawn.h / freecam_spawn.cpp   spawns an NPC three metres in front of the
                                          player, and picks its side
    fc_follow_update_angles(st, y, p)     P turns the camera with the player's own camera
    fc_play_set_speed / _shift / _speed   the arrow keys' playback speed, 0.1x to 4x
                                          (fc_play_step multiplies dt by it)
    M                                     fc_path_clear, which was already there

WHY INPUT BLOCKING LOOKS THE WAY IT DOES
----------------------------------------

TriadWars.exe's import table says how it reads the controls: one GUID for DirectInput
(GUID_SysKeyboard, at 0x1cc0480), one RegisterRawInputDevices call registering usage
page 1 usage 2 (mouse) and nothing else, plus GetAsyncKeyState/GetKeyboardState.

So input_block.cpp stands in front of all three:

  * DirectInput keyboard. A throwaway keyboard device is created (on a hidden window,
    background and non-exclusive) only to find its class's vtable; slot 9 of that vtable
    is GetDeviceState and slot 10 GetDeviceData. Both are swapped for ours, which empty
    every key except the camera's own. The vtable belongs to dinput8.dll and is shared by
    every device of that class, so the game's own keyboard is covered even though it made
    it before us. Nothing is guessed: the slot is only patched if the function lives in
    dinput8.dll and answers a 256-byte keyboard request.
  * Raw input. WM_INPUT is swallowed in the window procedure after ImGui has seen it, so
    the mouse cannot turn the player, aim or fire. Key and button messages go too.
  * The polling functions. Only the game module's import table entries for
    GetAsyncKeyState and GetKeyboardState are redirected; this DLL's own calls still reach
    the real ones, which is what lets the camera read W A S D and the hotkeys.

All three are off unless a camera is flying, and O or P switch them off while it is - and
so does U, which hands the controls to the player without changing the camera
(FreeCamPlayerFree / FreeCamSetPlayerFree, g_playerFree in freecam_game.cpp). While it
is set, PlayerHasControl() is true, so the block comes off entirely and the camera stops
reading its own WASD: the character moves, fights and interacts and the camera holds the
angle it had. U again clears it, and so do O, P, F10 and switching the camera off.
The keys a player needs while flying (P, O, L, J, M, F10, Insert, arrows, Enter,
Backspace, Escape, Tab) are passed through.

FOLLOW THAT PANS
----------------

The camera turns with the player's camera by reading the camera component's world matrix
whenever it is not the pose we last wrote - a value that is not ours is the game's own,
so the turn it has made since the last one is the pan to copy (fc_follow_update_angles,
short way round at +-180 degrees). While following, the mouse and WASD are not read for
the camera: the player is driving.

RESTORING WITHOUT A JUMP
------------------------

RestoreMatrices() now only writes the matrices saved when the flight started if the
camera still holds ours. If the game has written its own pose since, that one is newer
than the saved copy, and overwriting it is what made switching back and forth jump.

WHAT BUILD 6 ADDED
------------------

    fc_freeze(st, on) / fc_frozen(st)     hold the pose: fc_step ignores keys and mouse
                                          and returns the same matrix. Freezing also
                                          stops a playback and a follow (the follow is
                                          cleared by the hotkey), and switching free
                                          cam off clears the freeze.
    O                                     the freeze key, in HandleHotkeys.
    FreeCamHudLines / Hud()               eight slots of key + text, each with its own
                                          fade; drawn by renderFrame() in the top-right
                                          corner even when the menu is closed, and not
                                          drawn at all when every line has faded.

HOW THIS FINDS THE CAMERA
-------------------------

Guessing where the camera lives did not work. Build 2 scanned the heap for a camera
near the player. Build 3 walked the camera manager at 0x23e0150 and took what its
+0x50 pointed at - the log from the retail build says that object is not a camera:

    FreeCam: the engine's camera at 00007FF436CD96A0 did not look like a camera
    FreeCam: its first matrix [ 0.000 0.000 0.000 0.000 | ... ]

So build 4 stops guessing and asks the renderer instead.

The engine draws with a small leaf function, the camera's view accessor:

    0xcfc30   80 b9 00 01 00 00 00    cmp byte ptr [rcx+0x100], 0
              48 8d 81 10 01 00 00    lea rax, [rcx+0x110]
              75 04                   jne +4
              48 8d 41 40             lea rax, [rcx+0x40]
              f3 c3                   ret

It is called directly - 17 call sites, none through a vtable - so patching the body
catches every one of them, the renderer included. The patch is an absolute jump:

    FF 25 00 00 00 00      jmp qword ptr [rip+0]
    <8-byte address>

Why absolute: build 4 used `E9 rel32`, and the distance from this DLL to the game does
not fit in 32 bits. The truncated displacement sent the game somewhere arbitrary and
froze it the instant the toggle was clicked. A 64-bit address cannot overflow.

The original function is copied into executable memory first (only after checking that
nothing in it is position dependent), every other call runs that copy, and the write is
made with every other thread suspended - and skipped, retried, if any of them is
actually inside the function at the time.

That hook is also the answer to "which object is the camera": the renderer calls it
with the component in rcx, every frame. The hook records the object and how often it
was asked about, and the camera thread picks the object that is asked about most, that
stands near the player, and whose matrix really is a view matrix (a rigid, orthonormal
3x3 with a row-3 translation, checked by rebuilding the pose and comparing).

Nothing about the layout is assumed either: the view matrix sits at

    view = (pointer the accessor returned) - (object)

and the world matrix is 0x40 after it, because that is where the sibling accessor
0xcfc10 reads. Both come out of the game at run time.

WHAT THE FLIGHT DOES
--------------------

   * while free cam is on, a call to the view accessor for that object returns a view
     matrix built from our pose at the moment of the call. That is the whole trick:
     the game rewrites its own camera every frame, so a stored matrix would be
     overwritten before the frame that follows, but an answer cannot be;
   * the same matrices are written into the object as well, for code that reads the
     memory directly, and put back when the flight ends;
   * if the game switches cameras (car, cutscene) a different object starts being asked
     about and the flight carries on with it;
   * if the renderer stops asking about the camera we picked, it was the wrong one:
     it is put on a short ban list and another is chosen;
   * if the engine keeps its matrices column-major, the transposed form is recognised
     and written back the same way round;
   * F10 puts the original accessor bytes back as well as the camera, so there is a
     way out if the picture ever looks wrong.

BUILD 5: FOLLOWING AND KEYFRAMES
--------------------------------

Three additions, all in the portable half so they can be tested without Windows:

    fc_follow(st, player, on)       P. The camera keeps its offset from the player and
                                    moves by however far the player moved each tick
                                    (fc_follow_update), so flying by hand while
                                    following adds to the follow instead of fighting it.

    fc_key_add(st, now)             L. Appends the current pose and the time since the
                                    first keyframe. 64 keys, 0.02 s minimum spacing so
                                    no segment can divide by zero.

    fc_play_start/step/stop         K. Advances a clock by dt, finds the segment whose
                                    two keys bracket it, and eases position, yaw (the
                                    short way round, so a path through +-180 degrees
                                    does not spin) and pitch. The last key is played
                                    and playback stops there; pressing the key again
                                    replays from the start.

The mouse is natural: Windows reports screen y downwards, so the pitch takes the
movement off, and a mouse moving right lowers the yaw (which turns the camera right).
This was already true in build 5 - what was still wrong was the matrix layout above.
The existing invert_y setting flips the pitch back for anyone who prefers it.

Everything is guarded: VirtualQuery before every read, SEH around the scan and the
writes, the accessor located by RVA *and* by searching .text for its exact bytes (so a
game build with a different layout is survived rather than patched blind), a unique
match required before anything is patched, and the hook skipped - not forced - when no
match is found.

THE TWO BUGS THAT MADE EARLIER BUILDS DO NOTHING
------------------------------------------------

    fc_config_defaults(&g_state.cfg);
    fc_init(&g_state, &g_state.cfg);     /* wrong */

fc_init() memsets the whole state, cfg included, and then copies cfg in from the
pointer - which points into the state that was just zeroed. Speed, sprint, sensitivity
and max_distance all ended up 0, so even a camera that was found could never move or
look. fc_init() now copies the config first, and the menu keeps its config in a
separate object. The test suite has a case for exactly this.

The second was the jump overflow described above, which is what froze the game.

WHY IT DOES NOT FREEZE ANY MORE
-------------------------------

The menu calls its hooks from hkPresent, on the render thread, so nothing there may
walk the heap. FreeCamSetActive() only sets a flag and returns; the searching, the
flying and the restoring happen on a thread of its own, two milliseconds at a time.
The proxy hook only does a few pointer tests and a counter increment.

FALSE VIRUS WARNINGS, AND WHAT IS DONE ABOUT THEM
-------------------------------------------------

An unsigned DLL that hooks a running game and is shipped in an archive gets flagged, and
there is no way to make that impossible without a code-signing certificate. What can be
done honestly is take the malware-shaped parts out of the delivery and describe the rest:

  * FreeCam-Inject.exe is no longer shipped in TriadWars-FreeCam.zip. Its imports are
    OpenProcess, VirtualAllocEx, WriteProcessMemory and CreateRemoteThread, which is the
    signature of every DLL injector, and engines score it as a hack tool. (The menu DLL
    imports none of those; the only "process" calls it makes are Toolhelp32/Thread32 and
    SuspendThread, for stopping the game's threads while an accessor is patched.)
  * the menu DLL is packed as FreeCam/menu-plugin.dll and Install-FreeCam.bat copies it to
    dinput8.dll: a proxy DLL named after a system DLL, inside a downloaded archive, is a
    thing heuristics look for by name. Once installed, the name is required by the game.
  * both binaries now embed VERSIONINFO and an assembly manifest (menu/freecam_menu.rc,
    src/freecam_standalone.rc, built with `zig rc`). Anonymous PEs score worse.
  * the trampoline for the accessor hook is allocated PAGE_READWRITE and then made
    PAGE_EXECUTE_READ, instead of being pages that are writable and executable at once
    (InstallDetour in freecam_game.cpp).
  * SHA256SUMS.txt is generated into the zip by make_zip.py, and the zip's own hash is
    printed when it is built.

What is deliberately not done: nothing is packed, encrypted or renamed to look like
something else beyond the one install-time copy above, because a mod that hides from
scanners is indistinguishable from the malware it is trying not to look like.

BUILDING
--------

    ./build_menu.sh /path/to/TestingSkybox

Needs zig (https://ziglang.org) - no Visual Studio, no Windows. zig ships the MinGW
headers and libraries, and the script generates the one import library MinGW is
missing (D3DCOMPILER_47.dll) so the rebuilt DLL imports the same things the original
did:

    D3DCOMPILER_47.dll!D3DCompile, d3d11.dll!D3D11CreateDeviceAndSwapChain,
    XINPUT1_3.dll!XInputGetState, WINMM.dll, and the three dinput8 exports.

freecam_game.cpp is compiled with -fms-extensions so it can use __try/__except.

The build needs spawn_guard.S from the menu project, which is not in the TestingSkybox
repository; the script uses a C fallback instead. The menu's own spawn items (vehicle,
weapon) are still removed, so the guarded call is only reached by the NPC spawn below,
which calls the spawn functions directly and checks every pointer before using it.

SPAWNING AN NPC
---------------

B puts a character three metres in front of the player; N walks the model list and H
switches hostile/friendly. The menu offers the same three choices. The spawn itself runs
on the camera thread, never on the render thread: the game's spawn path allocates through
a per-thread allocator that lives in TLS, and the render thread does not have it, which is
the fault that made the menu's original spawn items get removed. The camera thread runs
the game's own initialiser for that allocator (0x4ba220) before it spawns.

The chain is the one the game's encounters use at 0x431d9d for an on-foot unit:

    hash = 0x1b82a0(&hash, "object-physical-character-police")
    id   = 0x1c8a60(&table@0x23f2510, &id, "FreeCamNPCSpawn<n>")
    obj  = 0x63deb0(&id, &hash, matrix, 0, NULL, NULL)

The name hash is a table-driven CRC over the name (poly 0x04c11db7, init 0xffffffff), so
it can be computed offline: hash("FactionClass") is 0x6384ec9a, which is exactly the
constant the executable feeds to its member lookup, and that is how the table was
confirmed rather than guessed.

The matrix comes from fc_spawn_matrix() in freecam.c: the player's own transform, moved
three metres along its facing with the pitch dropped, so the NPC stands upright at the
player's height. That function is unit tested (a quarter turn, a pitched look, and garbage
in / nothing out).

Hostile or friendly is the faction field. The game's own script bindings give it away:

    0x3960e0  get_faction(entity)  resolves the entity by the tag bits in word[+0x4c]
                                   and returns the int at object+0xC8
    0x5ebbc0  the end of set_faction: writes object+0xC8 (the id) and object+0xCC (the
                                   name hash it looks up for that id)

so friendly writes the player's own faction and hostile writes a different one. The write
only happens when the resolved object still reads back the faction the game just reported
for it - if the resolve does not land on that object, nothing is written at all. The ids
are clamped to the range the game's name table actually has (0..38, and it does not
range-check its own index).

The model list is short because the character prefabs are not in the executable: it names
only a handful of them, and the rest live in the game's data bundles. FreeCam.npc.txt next
to TriadWars.exe replaces the list with any property-set names you want to try, one per
line. A name the game does not know fails with a message in the log; it does not crash.

ADDRESSES (this build of TriadWars.exe)
---------------------------------------

    view accessor 0xcfc30    world accessor 0xcfc10   projection accessor 0xcfbf0
    manager 0x23e0150 (+0x50)                        player 0x23f25f8 -> +0x58 -> +0x80

    camera vtables  0x0182a800 Base     0x0182a9a0 Debug    0x01936140 Game
                    0x01936430 Chase    0x01936590 Follow   0x01936ed0 Animated
                    0x01937030 Script   0x01937300 Progress 0x01937da0 Turf

The accessors are found by their bytes, not only by these numbers; the vtables are
used for naming a camera in the log and for the last-resort heap scan.
