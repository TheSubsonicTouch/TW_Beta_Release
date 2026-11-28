# Triad Wars phone restoration research

Status: original phone **not restored**. The build has a custom overlay and
vehicle-spawn shortcut; neither is the Sleeping Dogs phone or valet delivery.
`check_phone_re.py` is read-only.

## Scope and evidence

The checked executable was recovered from the public TestingSkybox repository's
`TriadWarsexe.rar`: SHA-256
`6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b`.
The Sleeping Dogs DE SDK was used only as a source of class names and design
hints. Its function addresses, layouts, assets and scripts must not be assumed
compatible with this Triad Wars build.

- The TW executable contains `EquipUP`, `CellPhone`, `EnablePDA`, `EnableValet`,
  and `STATE_PHONE_CONTACTS` strings. These are clues, not proof that the UI,
  actions, assets or call missions work. The SDK calls its `EquipUP` action
  Phone Up, mapped to Up Arrow, but TW's actual input binding and handling have
  not been verified.
- In the checked TW executable, code at RVA `0x52fdea` references `EnablePDA`
  and eventually calls the boolean stat setter at RVA `0x53ef20` with index 4;
  `0x52fe8e` references `EnableValet` and calls the setter with index 5.
  These calls are in a property-reading routine at `0x52f4b0`, not a confirmed
  phone activation or valet command. The routine obtains a tracker via
  `0x531020`. Its setter writes via a snapshot and notifies listeners; changing
  the flags blindly may affect game progress and is not a demonstrated fix.
- A static string search did not find the literal names `UIHK_PDAWidget`,
  `UIHK_PDAPhoneContactsWidget` or `ValetVehicle` in this TW executable. Their
  absence does **not** prove functionality is missing: names may be stripped,
  differently named or implemented in game assets. It does mean the Sleeping
  Dogs SDK's names/addresses cannot simply be invoked here.
- The local server has Triad Wars informant/favour contacts, not a demonstrated
  Sleeping Dogs phone contact list or valet service. The existing `LastUsedVehicle`
  server field is not proof of a safe vehicle-delivery/spawning API.
- The debug menu also reads Up Arrow for navigation while open; any future phone
  binding must arbitrate input with the menu, typing, free-camera controls and the
  game's own UI. It must only run in-world and release any held inputs on close/F10.

## Verification and next steps

Run `python FreeCam/tools/check_phone_re.py path/to/TriadWars.exe` to check the
executable hash and selected static byte landmarks. Literal-string presence or
absence and matched code bytes are not a behavioral test. Unit-test the checker
with `python FreeCam/tools/test_check_phone_re.py`.

First identify TW's real input-to-UI route and game assets, then the contact
list/call dispatch and owned-vehicle selection/delivery lifecycle. Validate
whether the stat gates are used at all before attempting any runtime change.
Safe activation, cancellation and restoration need in-game verification; never
call SDK addresses from another build, fabricate contacts, or claim that a
successfully allocated vehicle/animation node proves a working call.

## Build 41: opt-in gate experiment

The debug menu now contains **Try phone gates** and **Undo phone gates**. After
checking the current player, exact researched call-site bytes, tracker, snapshot
and allocator, the trial invokes the TW boolean-stat setter for PDA (4) and
valet (5). It verifies changed bytes immediately. It does not inject a key,
construct an overlay, add a contact list, initiate a call or deliver a vehicle;
close the menu and test the game's own Up Arrow behavior. The SDK's binding is
not evidence that TW accepts it. No matching TW UI or contact-call handler has
been identified yet. The game's updater-thread requirement for the setter and
its listeners is not established; exception handling cannot guarantee safety.

Undo requests the previous values only while the exact tracker and snapshot
still match, and only for bytes the trial changed that are still 1. It cannot
reliably distinguish the game's own later changes, recover after profile/snapshot
replacement, crash or exit, or undo a save made during the experiment. Back up
both game saves and the local-server profile before trying it. Do not experiment
during a mission. The new menu actions are opt-in and do not run at startup.

## Build 42: custom overlay (not native PDA)

The game did not respond to the prior native-gate trial. This build adds a
custom ImGui phone-like contacts panel when Up is pressed in-world with the
menu closed and camera/noclip/input holds inactive. The phone takes its own
input-hold bit; Backspace/Esc/F10, loss of focus or player, or entering the debug
menu releases that bit. It does not clear the camera or animation's holds.

The only available service selects a vehicle prefab from the existing prop
catalog and requests the existing spawner 8 m ahead. The vehicle request refuses
an already busy prop queue, and **does not** use the spawner's old fallback of
placing an object on the player. There is no road/traffic/collision clearance
check or ownership check, and success/failure is the existing spawner's report,
not proof of a usable or delivered car. Other contacts are marked unavailable.
No in-hand prop or phone animation, original PDA UI, NPC valet, call dialogue or
call handler has been restored. The optional native stat-gate experiment remains
separate, is not required for this overlay, and can affect saved progress.
In-game behavior and control release remain unverified.

## Build 43: candidate phone-idle request

The Sleeping Dogs reference action tree `GlobalActions.txt` has `LOC_PDA_INTO`,
`LOC_PDA_IDLE`, and `LOC_PDA_OUT` in its phone sequence, with the idle described
as an animation track in the Locomotion group. This is Sleeping Dogs data, not
proof that those assets are in Triad Wars or loaded on its player rig.
Source: https://github.com/SDmodding/Files/tree/master/ActionNodes

The custom phone now attempts one `LOC_PDA_IDLE` request on open via the existing
experimental animation player. Its result appears in the phone panel and log.
It does not attach a phone prop; resolving a node does not prove the selected
animation was displayed. The request has the existing one-second settle and
8-second safety limit and is not repeated. Closing the phone stops only a
phone-owned request; timeout, failure, F10 or rig change clears that ownership.
The phone's separate input hold remains until it is closed. Prior reports say
this playback path can display a wrong clip briefly, so this is an unverified
experiment, not a fixed player-animation path. Test in-world; close with
Backspace, Escape or F10. Animation threading and cleanup remain unresolved.
