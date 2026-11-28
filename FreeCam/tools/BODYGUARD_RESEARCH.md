# Bodyguard investigation (experimental partial implementation)

Build 38 attempts a random-triad spawn, faction match, and native group join.
Weapon synchronization and dismissal are not implemented; following, combat,
and join execution are unverified in-game. The NPC can remain if joining fails.

Static analysis of TriadWars.exe SHA-256
`6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b`.
Addresses below are RVAs for that build only, not validated runtime hooks.

## Existing spawner

`freecam_spawn.cpp` queues a character property-set spawn and attempts to set
its faction to the player's faction. This is useful infrastructure but does
not establish following, hostility to the player's enemies, combat assistance,
or persistence. The current `SpawnRequest` does not expose a lifetime-safe
handle for the resulting NPC. Faction identity alone is not proof of AI
relationship or protection. The triad-style property names in
`freecam_spawn_models.h` come from reference asset lists; their availability
and suitability in this game still require in-world verification.

## Native group join candidate

The script registration at RVA `0x559654` names `join_group`, and registers a
script callback at `0x56d050`. Its disassembly resolves two script entity
arguments to simulation objects via `+0xd0`, resolves a third symbol through
the tree rooted at `0x2592370`, and calls `0x3a37b0` with all three. That
function rejects a null third argument and gets group-related components from
both objects using `0x396880`. It calls `0x3a3730` or (after removing an
existing relationship) `0x3a3fe0`.

The Sleeping Dogs DE SDK names the arguments leader, follower, profile; its
reference manifest lists `default-formation-GroupOf2` (UID `0x07f92e1d`).
Build 38 checks the Triad Wars live formation tree for that UID before joining.
Still unverified: whether this profile is loaded and appropriate, whether the spawned NPC and player have the required
components, thread affinity, and how to maintain and release a safe reference
across streaming, death, world transitions and respawns. Following on foot,
teleportation, vehicles, combat and hostility to enemies are unverified.
`group_leave` callback at `0x583a30` calls `0x3a4160` with the character
simulation object; this too needs identity and thread validation.

**Do not use script `add_follower` as a group-join shortcut.** Registration at
`0x5522bd` points to callback `0x577410`, which calls `0x377d90` on an object
at script context `+0x180`; that callee updates a small pointer array and does
not establish that it creates an AI group. The names alone are insufficient.

## Weapon synchronization candidates

The script callbacks `equip` (`0x57ca60`), `unequip` (`0x592540`), and
`inventory_create_and_equip` (`0x5840f0`) are registered near `0x5522ee`.
The equip callback resolves a weapon entity and invokes `0x5c3fa0` on the
character inventory component (character component array `+0x280` in the
character-tagged case); unequip calls `0x5f73c0`. Inventory creation involves
property-set resolution. These are findings, not safe direct-call signatures.
The player's equipped-state query, weapon ownership, safe spawned-weapon
lifetime, holster behavior, and observed equip/unequip synchronization have
not been established.

## Required work before claiming the feature works

1. Obtain valid group formation data and confirm leader/follower argument order;
   execute group operations on a proven safe simulation thread.
2. Add a lifetime-safe NPC handle with deletion/streaming detection and cleanup;
   use it to join and leave, not a persistent raw NPC pointer.
3. Resolve a player weapon-state query, create and own a bodyguard weapon, and
   synchronize state changes without duplicating or leaking weapons.
4. Verify friendly and enemy relations and protection in combat, plus on-foot,
   vehicles, long distances, transitions, death and respawn in the actual game.
5. Validate the explicitly experimental menu entry before claiming a working
   bodyguard; it currently reports its missing features.
