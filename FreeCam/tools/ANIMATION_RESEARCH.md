# Player animation selector: research and experimental implementation

Build 36 adds an experimental menu selector using a subset of these findings.
Build 36 was reported to play briefly before stopping while controls remained
held. Build 37 switched the play mode from 0 (normal) to 1 (cyclic), matching
the game wrapper. The user reports that the animation still plays only a
split second and is not the selected animation. Cyclic mode did not resolve
the issue. The action tree could still interrupt it; the actual animation
resource and bank may also differ from the requested name. Thread safety and individual clips also
remain unverified. The following are static findings in the 64-bit
TriadWars.exe with SHA-256
`6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b`.
Other executables must not use these RVAs without independent verification.

## Candidate playback path

- `0x5a4df0` appears to be `BaseAnimationComponent::PlayAnimation`:
  it reads the creature pointer at component `+0x98`; if non-null it calls
  `0x3e3d30` with the supplied symbol pointer, play mode 1 (cyclic), start
  time from `xmm2`, end time from the game's `0x180aad8` constant, zero blend
  and phase, and a stack-local result code. It returns the resulting node.
- `0x3e3d30` allocates an animation node (`Creature.newActiveBranch`), calls
  its constructor at `0x3d42b0`, and attaches it via `0x3e3f90`. This strongly
  resembles Sleeping Dogs DE SDK's `Creature::PlayAnimation`, but the offsets
  are **Triad Wars findings**, not copied Sleeping Dogs addresses.
- `0x5b0870` loads `[simobject+0x68]`, then the pointer at `+0xa0` in that
  array, and validates its type against the value at `0x22ed1a0`. The game's
  animation task at `0x3451f5` chooses this accessor for character-tagged
  simobjects and then uses the creature at component `+0x98`. Use bounds,
  identity and lifetime checks before ever dereferencing this from a mod.
- `0x1b8300` is a candidate uppercase symbol constructor; the game's own
  `0x41d5e3` uses it before calling the candidate playback function. It is not
  the case-sensitive hash helper `0x1b82a0` used by the spawner.
- The executable contains `LOC_Stand_Idle` as an animation database fallback.
  That is **not** proof of any other animation name or that an individual bank
  is streamed on the player's creature.

The DE SDK is useful for understanding terms and signatures, but it is a
*different executable and build*: https://github.com/SDmodding/SDK. Its RVAs
must not be copied into Triad Wars. The reference character action-node data
at https://github.com/SDmodding/Files is for Sleeping Dogs, and its bank names
are not proof that individual player animations exist in this game.

## Remaining verification

1. Identify a reliable simulation/update-thread execution point. The current
   spawner's worker thread has allocator setup but does not prove it is safe to
   alter the player's animation tree while game animation jobs are running.
2. Discover animations actually loaded for the player's rig and banks, and
   distinguish missing, unstreamed and fallback results. A non-null node does
   not establish the requested animation was displayed.
3. Determine ownership, interruption and cleanup of the returned animation
   node, and how to stop/restore locomotion and player control without leaking,
   fighting the action tree, or leaving the character stuck.
4. Test in the world, including exiting the animation, combat, vehicles, death,
   camera-off and F10. Unit/static checks cannot establish visual playback.

`check_animation_re.py` compares the researched executable hash and exact
function-entry bytes. It only checks static landmarks; it does not execute the
game or validate the function calls, thread-safety, names, or playback.

## Follow-up investigation after the build 37 report

The menu unit test verifies that Play receives the selected string, but not
which animation the engine ultimately displays. The game's node constructor
sets the requested name at `node+0x44`, and `0x3f0fd0` attempts to resolve
that through `0x3e22a0`; the existing check of `node+0xc0` does not establish
that the animation is streamed, visible, or remains in the active blend tree.
`0x3e3d30` attaches the node at priority zero, whereas the game AnimationTask
path at `0x34558a` can attach at a track-supplied priority and maintains node
references. This is a plausible interference point, not proof that changing
priority will fix playback. Repeatedly adding nodes or retaining raw node
pointers without understanding cleanup risks leaks and use-after-free; do not
ship that as a fix.

To diagnose a particular failure, compare the exact chosen menu name, the
on-screen action observed, and the `Animation:` lines from TW_MenuLog.txt.
The current build does not log actual displayed clip, streaming state or node
lifetime. Any fix needs in-game verification of those and Stop/control release.

## Supplied in-game log: build 38

The user's `TW_MenuLog-3.txt` shows the menu requested `LOC_Stand_Idle`,
`PED_Dance_Loop_Male_01`, `LOC_Stand_Stretch_Neck`, `LOC_Stand_LookWatch`,
`LOC_Stand_Tired1`, and others. `DancingIdle_03` was reported unavailable.
`PED_Dance_Loop_Male_01` was marked "node resolved" and then the 8-second
safety stop ran; this confirms neither the actual clip nor visual playback.
The log has no node lifetime, actual sampled animation, streaming, or action
priority information, and cannot distinguish override from fallback. The
user reports the wrong animation and a split-second result.

Static follow-up: `Creature::PlayAnimation` calls `0x3e3f90` with priority 0;
the game's track-based path (`0x34558a` -> `0x3e4170`) uses a track-specific
priority and holds game-managed safe pointers. The native request may thus be
replaced by the action tree, but this remains a hypothesis. Both paths attach
nodes; blindly reissuing them each frame, increasing priority without a known
safe detach, or retaining a raw node across frames would risk memory leaks,
corruption, or a stuck player. An actual fix still needs a verified update
thread, asset-load/fallback check, and game-owned node cleanup; the supplied
log alone cannot prove these.

## Additional animation-task analysis

For this executable, the animation task vtable at RVA `0x18fa048` contains
start `0x3450e0`, update `0x347640`, and end `0x346950`. Update calls
`0x3f0fd0` on its game-owned safe animation pointer and also updates its play
rate through the node vtable at `+0x128` (`0x3e6c30` writes `node+0x128`).
The task creates an `AnimationNode`, registers a safe pointer using
`0x318300`, and attaches through `0x3e4170` with the track's priority.
These observations do not establish a safe standalone replacement: the end
routine is coupled to a real task, track and action context and must not be
called with fabricated ones. A safe custom implementation must establish the
game's update thread, lifetime and detach/cleanup semantics before an
animation can be raised above the locomotion branch without trapping the
player in the override. No playback implementation was changed as a result
of this analysis.

## Build 39 experiment

Playback remains the same one-shot cyclic `0x3e3d30` path. Input is held for
one second before the request so existing movement input can settle. This does
not cancel the action tree, establish that the selected clip streams, or prove
visible playback. Stop/F10 can cancel the pending request; the eight-second
safety limit starts when the request is made. Rig changes and errors release
the animation's input hold. No animation node is retained or inserted per tick.
In-game testing is required, including action interruptions and Stop.
