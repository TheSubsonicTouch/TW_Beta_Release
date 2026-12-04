# Triad Wars — Fix for Frozen Mission / Job Boards

## What this fixes

The offline game freezes on certain **"Mission Complete"** and **"Job
Completed"** boards: the screen appears, but **clicking anywhere does nothing**
and **Continue / Enter is dead**. This happens because the local server
shipped in the `TriadWars-LocalServer-Share.zip` is a **trimmed/stubbed build**.
Its endpoint handlers for errands, export missions, operations, and world
encounters return incomplete replies — they omit fields the client waits for
(`mReturnCode`, `mErrand`, `mState`, `mReward`, `mRewardType`, …). The client
never gets the signal that a board is complete, so it never unlocks the
Continue prompt and the screen stays unclickable.

This package replaces that stubbed server with the **full, tested
implementation** from the game's own git history (commit `8017b18` of
`TW_Beta_Release`), plus the `TriadLevel` profile field needed by the Debug
Menu's unlock logic.

## What is inside

A complete `LocalServer` folder — the same structure the original share zip
uses, but with the full handler set:

- `handlers.py` — full endpoint handlers for errands (board/history/end/claim/
  change), export missions, operations, world encounters, trial, crime scenes,
  raids, shops, favours, looks, etc.
- `state.py` — full player/world model with `refresh_errands`, `end_errand`,
  `claim_errand`, `pay_errand_reward`, `pay_export_mission`,
  `pay_operation_reward`, `pay_world_encounter_reward`, and more.
- `schema.py` — reply-shape validation (`schema.conform`) the full handlers use.
- `data/errands.json`, `data/challenges.json`, `data/looks.json` — data the
  stubbed build omitted.
- `server.py`, `useroptions.py`, `cert.pem`, `key.pem` — unchanged from the
  original (these are identical).
- `tools/patch_exe.py` — optional **shadow-crash patch** for `TriadWars.exe`
  (see below). This is the one remaining crash source, and it is **client-side**,
  not the server.

## Install

> **Back up first.** If you already have a working offline setup, copy your
> current `LocalServer` folder somewhere safe before replacing it.

1. Locate the game folder containing `TriadWars.exe`.
2. **Delete or rename** the existing `LocalServer` folder there
   (e.g. rename to `LocalServer_old`).
3. **Copy this entire `LocalServer` folder** into the game folder, so the
   game folder contains `LocalServer\server.py`, `LocalServer\handlers.py`,
   `LocalServer\state.py`, `LocalServer\data\…`, etc.
4. Make sure the folder lands at `<game folder>\LocalServer\` — **not** nested
   inside another `LocalServer`.
5. If you use the **Debug Menu** (`dinput8.dll`):
   - The unlock entry rewrites `LocalServer\state.json` and sets `UnlockBag.All`,
     then calls `ReloadServer()`. The `TriadLevel: 1` field added to `state.py`
     keeps the mod menu's profile writes compatible.
   - No change needed to `dinput8.dll` itself — input blocking only activates
     while the menu is visible, so it is not the cause of the freeze.
6. Start the game with **`Play-TriadWars.bat`** (or run
   `python LocalServer\server.py` first, then `TriadWars.exe`).

## Optional: fix the launch-crash (shadow pass)

About **one launch in seven** the client crashes a few seconds after the world
loads (access violation at `TriadWars.exe+0x548a`; Windows reports offset
`0x1b81b7`). This is a race **inside the client**, not a server reply: the
spot-shadow pass draws a character whose model has not finished loading.
`tools\patch_exe.py` adds the missing null check.

From the game folder (the folder with `TriadWars.exe`):

    python LocalServer\tools\patch_exe.py status      # report the exe's state
    python LocalServer\tools\patch_exe.py apply       # patches it; keeps TriadWars.exe.orig
    python LocalServer\tools\patch_exe.py restore     # game must be closed

It changes 30 bytes, refuses to touch any executable other than the original
1.6.0.0 build, and can be applied while the game is running (takes effect on
the next launch). This patch is the **only** remaining crash source and is
independent of the server fix — apply it if you still see a launch crash.

The server listens on **https://127.0.0.1:443** (port 443). Requires
**Python 3.9+** on `PATH` (standard library only).

## Verification

The full server passes its own test suite (run from the `LocalServer` folder):

    python LocalServer\tools\test_jobs.py
    python LocalServer\tools\test_exports.py
    python LocalServer\tools\test_activities.py
    python LocalServer\tools\test_raids.py
    python LocalServer\tools\test_shops.py
    python LocalServer\tools\test_unlock.py
    python LocalServer\tools\test_looks.py

All report **"all checks passed"**. The stubbed server fails `test_jobs`
(`KeyError: 'mReturnCode'`) and `test_exports`
(`AttributeError: module 'state' has no attribute 'EXPORT_MONEY'`) — exactly
the missing-field class of bug that froze the boards.

## If the boards still seem stuck

1. Check the server actually started: open
   `https://localhost/` in a browser — it should answer.
2. Make sure **only one** `LocalServer` is running. Kill any old `python
   server.py` process before restarting; `server.py` auto-reloads
   `handlers.py`/`state.py` when their files change, so edits apply without a
   restart.
3. Confirm `UserOptions.dat` points at `localhost`
   (`python LocalServer\useroptions.py set Environment localhost`).
4. Re-read `LocalServer\README.md` — it documents other known hang/crash
   causes (bag-root mismatches, unsigned decimal strings for 64-bit values).
