"""Build the all-in-one drag-and-drop folder (and matching zip) for a fresh,
untouched Triad Wars directory.

    python3 make_drag_and_drop.py

Creates:
    TriadWars-DragAndDrop/        <- open this folder, Ctrl+A, drag into your
                                     untouched Triad Wars folder (next to TriadWars.exe)
    TriadWars-DragAndDrop.zip     <- same files at the zip root ("Extract Here"
                                     inside the Triad Wars folder)

Combines:
  1. LocalServer/ + Play-TriadWars.bat (offline HTTPS backend so the shut-down
     closed-beta client boots, logs in, saves progress, and runs all raids/jobs/shops)
  2. dinput8.dll Build 48 (v1.0.0.48) — redesigned Debug & Mod Suite (Insert / F1),
     Free Camera, 10-category Player & NPC Animation Browser (222 clips + live RAM
     scanner + async bank streaming + Loop/Play/Stop), Invincibility (NPCs ignore
     player), Sleeping Dogs gameplay & RenderTweaker ports, NPC/Prop Spawner,
     Wardrobe Mixer, Weather/Sky overrides, and Unlock All Content
  3. Play-TriadWars-FPS.bat, Change-Look.bat, Player-Model-Changer.bat,
     Restore-Original-Config.bat, SHA256SUMS.txt, and INSTRUCTIONS.txt
"""
import glob
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))
DLL_SRC = os.path.join(ROOT, "FreeCam", "menu", "dist", "dinput8.dll")
OUT_DIR = os.path.join(ROOT, "TriadWars-DragAndDrop")
OUT_ZIP = os.path.join(ROOT, "TriadWars-DragAndDrop.zip")

RESTORE_BAT = "\r\n".join([
    "@echo off",
    "rem Restores the original UserOptions.dat backup created on first launch.",
    "setlocal",
    'set "ROOT=%~dp0"',
    "where python >nul 2>nul",
    "if errorlevel 1 (",
    "    echo Python was not found on PATH.",
    "    pause",
    "    exit /b 1",
    ")",
    'python "%ROOT%LocalServer\\useroptions.py" restore',
    "echo.",
    "echo Original UserOptions.dat restored (if a backup existed).",
    "pause",
    "endlocal",
    "",
])


def build_instructions(dll_sha256: str) -> str:
    lines = [
        "==============================================================================",
        "  TRIAD WARS - ALL-IN-ONE OFFLINE SERVER + DEBUG & MOD SUITE (BUILD 48)",
        "  Single Drag-and-Drop Pack for a Fresh, Untouched Triad Wars Directory",
        "==============================================================================",
        "",
        "WHAT THIS PACK DOES",
        "-------------------",
        "Triad Wars' official servers shut down in 2016, so an untouched copy of the",
        "game cannot get past the title/login screen on its own. Dropping the contents",
        "of this folder into a clean Triad Wars game directory gives you EVERYTHING in",
        "one go without modifying TriadWars.exe:",
        "",
        "  1. Offline Local Server (LocalServer\\ + Play-TriadWars.bat)",
        "     Emulates the entire Triad Wars backend locally on your PC (tutorials,",
        "     turf, raids, rackets, 114 open-world/errand jobs, challenges, XP/ranks,",
        "     all 792 wardrobe pieces, 28 outfits, and 247 vehicles).",
        "",
        "  2. In-Game Debug & Mod Suite (dinput8.dll v1.0.0.48)",
        "     Press INSERT or F1 in-game to open the crimson/gold overlay menu with:",
        "       * PLAYER ANIMATION   - 10 browsable Player & NPC categories (222 clips",
        "                              including Martial Arts, Karate/Boxing/Kung Fu,",
        "                              Weapon Poses, NPC Gang Taunts, Club Dance,",
        "                              Vendors, Smoking/Drinking/Drunk, Sitting/Idle,",
        "                              Reactions) + Live Loaded (In Memory) scanner,",
        "                              searchable dropdowns, Loop toggle, Play & Stop.",
        "       * PLAYER & COMBAT    - Invincibility (NPCs ignore player: makes you",
        "                              invulnerable AND makes all NPCs, rival triads,",
        "                              and cops ignore you while ON, and restores full",
        "                              NPC awareness immediately when turned OFF),",
        "                              God Mode, Refill/Max Health, Infinite Ammo.",
        "       * CAMERA             - Smooth Free Camera (no FOV jolt), Keyframe Path",
        "                              Recorder, FreeCam FOV & Gameplay FOV override.",
        "       * SPAWN & PROPS      - Spawn rival triads, civilians, bodyguards, cars,",
        "                              weapons & props with 3D wireframe preview.",
        "       * POLICE & TRAFFIC   - Never Wanted, Heat 0-5, Cops/Peds/Traffic toggle",
        "                              & Traffic Density slider.",
        "       * WORLD & SKY        - Weather presets & rain/wetness sliders, Daylight",
        "                              Clock hour/speed/freeze, Wind, Slow-Mo / Sim",
        "                              Speed & Pause, Sky Override & Custom RGB Tint.",
        "       * VEHICLE            - Repair Vehicle, Indestructible Vehicle, Flip.",
        "       * FAST TRAVEL        - Teleport to Map GPS Waypoint, Drop at FreeCam,",
        "                              Save/Load Position Bookmarks, Step/Unstick.",
        "       * RENDER & HUD       - Toggle HUD, Minimap, Health Meter, PostFX, DOF,",
        "                              AO, Motion Blur, Lights, Wireframe, Water, LOD.",
        "       * WARDROBE & UNLOCKS - Mix any Top/Pants/Look & Unlock All Content.",
        "       * APPEARANCE         - Menu themes, dragon backdrops & Rainbow Accent.",
        "",
        "",
        "BEFORE YOU START (ONE-TIME REQUIREMENT)",
        "---------------------------------------",
        "- Windows PC with a clean/untouched Triad Wars folder (containing TriadWars.exe).",
        "- Python 3.9 or newer installed from https://www.python.org/downloads/",
        '  IMPORTANT: Tick "Add python.exe to PATH" in the Python installer!',
        "- TCP port 443 free on localhost (close Skype/IIS/VPN if port 443 is busy).",
        "",
        "",
        "HOW TO INSTALL (DRAG & DROP - 3 STEPS)",
        "--------------------------------------",
        "1. Open this TriadWars-DragAndDrop folder.",
        "2. Press Ctrl+A to select ALL files and folders inside it, then drag & drop",
        "   them directly into your Triad Wars folder (the folder with TriadWars.exe).",
        "   NOTE: Drag the CONTENTS inside this folder, not the outer wrapper folder!",
        "",
        "   Your game folder should now contain these right next to TriadWars.exe:",
        "       TriadWars.exe                 (your untouched game executable)",
        "       dinput8.dll                   (Build 48 Debug & Mod Suite)",
        "       LocalServer\\                  (offline server + game database)",
        "       Play-TriadWars.bat            (main launcher - double-click to play!)",
        "       Play-TriadWars-FPS.bat        (optional 30-120 FPS capped launcher)",
        "       Change-Look.bat               (optional out-of-game outfit picker)",
        "       Player-Model-Changer.bat      (optional Tk GUI preset outfit tool)",
        "       Restore-Original-Config.bat   (restores original UserOptions.dat)",
        "       INSTRUCTIONS.txt              (this guide)",
        "",
        "3. Double-click Play-TriadWars.bat to play!",
        "   - It automatically backs up UserOptions.dat -> UserOptions.dat.orig,",
        "     points the client at localhost, starts LocalServer minimized, and",
        "     launches TriadWars.exe with the Debug Menu loaded.",
        "   - Leave the minimized Python server window open while playing.",
        "",
        "",
        "IN-GAME CONTROLS & QUICK HOTKEYS",
        "--------------------------------",
        "Once you are loaded into Hong Kong (past the title/loading screen):",
        "",
        "  Insert or F1        Open / Close the Debug & Mod Suite",
        "  Mouse               Click toggles, drag sliders, click middle selector box",
        "                      to open a searchable popup list, click [+] / [-] headers",
        "  Up / Down / Enter   Keyboard navigation (D-Pad + A/B on controller)",
        "  Left / Right        Adjust sliders or step < / > options",
        "  PageUp / PageDown   Jump between menu sections",
        "  F10                 Emergency Stop / Panic Reset (stops active player",
        "                      animation, unpauses simulation, resets 1.0x sim speed)",
        "",
        "  Free Camera & Spawner Hotkeys (when Free Camera / Spawner active):",
        "  W A S D             Fly camera horizontally (Shift = faster, Ctrl = slower)",
        "  Space / C           Fly camera Up / Down",
        "  Right Mouse (hold)  Aim camera",
        "  U                   Toggle player control while Free Camera stays parked",
        "  O / P               Freeze camera / Follow or Look-at player",
        "  L / J / M           Record keyframe / Play camera path / Clear path",
        "  V / [ / ]           Toggle Noclip / Decrease or Increase Noclip speed",
        "  B / N / H           Spawn selected NPC / Next NPC model / Toggle Hostile",
        "  G / T               Spawn selected Prop / Next Prop model",
        "  R                   Reset spawner if fault-blocked",
        "",
        "",
        "HOW TO USE ANIMATIONS & INVINCIBILITY",
        "-------------------------------------",
        "  Playing Player & NPC Animations:",
        "    1. Press Insert (or F1) -> go to PLAYER ANIMATION.",
        "    2. Pick an 'Animation category' (e.g. NPC Gang Taunts, NPC Social & Dance,",
        "       Karate/Boxing/Kung Fu, Smoking/Drinking/Drunk, or Live Loaded).",
        "    3. Pick an 'Animation' (click the middle box to search by keyword!).",
        "    4. Set 'Loop animation' ON (repeat) or OFF (play once), then click",
        "       'Play animation'. Unloaded banks stream in automatically.",
        "    5. Click 'Stop animation (F10)' or press F10 anytime to return to normal",
        "       player movement. You can freely enter/exit Free Camera to take shots",
        "       without interrupting your animation!",
        "",
        "  Using Invincibility (NPCs Ignore Player):",
        "    1. Press Insert (or F1) -> go to PLAYER & COMBAT.",
        "    2. Toggle 'Invincibility (NPCs ignore)' ON:",
        "       - You cannot take damage, police drop heat/chases, and ALL NPCs",
        "         (including hostile rival triads) immediately ignore you.",
        "    3. Toggle 'Invincibility (NPCs ignore)' OFF:",
        "       - Normal faction hostility and AI target awareness are restored right",
        "         away so nearby enemies and cops react to you again.",
        "",
        "",
        "SAVE DATA & OPTIONAL TOOLS",
        "--------------------------",
        "- Your save profile is stored at: LocalServer\\state.json",
        "  Back it up anytime, or delete it (with game & server closed) to start fresh.",
        "- Optional Vanilla Crash Fix (1-in-7 launch spot-shadow bug in TriadWars.exe):",
        "  Open Command Prompt in the game folder and run:",
        "      python LocalServer\\tools\\patch_exe.py apply",
        "  (Saves TriadWars.exe.orig backup; run 'restore' anytime to undo.)",
        "- Optional Frame Rate Cap (30 / 45 / 60 / 90 / 120 FPS):",
        "  Launch via Play-TriadWars-FPS.bat instead of Play-TriadWars.bat.",
        "",
        "",
        "CLEAN UNINSTALL (RESTORING AN UNTOUCHED FOLDER)",
        "-----------------------------------------------",
        "1. Close Triad Wars and the minimized LocalServer window.",
        "2. Double-click Restore-Original-Config.bat (puts back UserOptions.dat.orig).",
        "3. Delete dinput8.dll, LocalServer\\, Play-TriadWars*.bat, Change-Look.bat,",
        "   Player-Model-Changer.bat, model_manager.py, Mods\\, Restore-Original-Config.bat,",
        "   INSTRUCTIONS.txt, SHA256SUMS.txt, and TW_MenuLog.txt.",
        "   Your TriadWars.exe and game archives remain 100% original.",
        "",
        "",
        "FILE VERIFICATION",
        "-----------------",
        f"dinput8.dll (v1.0.0.48) SHA-256: {dll_sha256}",
        "Verify on Windows with:  certutil -hashfile dinput8.dll SHA256",
        "",
    ]
    return "\r\n".join(lines)


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def copy_into(src: str, rel_dst: str) -> str:
    dst = os.path.join(OUT_DIR, *rel_dst.split("/"))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)
    return dst


def main() -> int:
    if not os.path.isfile(DLL_SRC):
        sys.stderr.write(f"ERROR: missing {DLL_SRC} — run FreeCam/menu/build_menu.sh first.\n")
        return 1

    if os.path.exists(OUT_DIR):
        shutil.rmtree(OUT_DIR)
    os.makedirs(OUT_DIR, exist_ok=True)

    # 1. Core DLL & top-level launchers
    copy_into(DLL_SRC, "dinput8.dll")
    copy_into(os.path.join(ROOT, "Play-TriadWars.bat"), "Play-TriadWars.bat")
    copy_into(os.path.join(ROOT, "Play-TriadWars-FPS.bat"), "Play-TriadWars-FPS.bat")
    copy_into(os.path.join(ROOT, "Change-Look.bat"), "Change-Look.bat")

    # 2. Optional out-of-game PlayerModelChanger tools
    copy_into(os.path.join(ROOT, "PlayerModelChanger", "Player-Model-Changer.bat"),
              "Player-Model-Changer.bat")
    copy_into(os.path.join(ROOT, "PlayerModelChanger", "model_manager.py"),
              "model_manager.py")
    copy_into(os.path.join(ROOT, "PlayerModelChanger", "Mods", "Example-Swat", "model.json"),
              "Mods/Example-Swat/model.json")

    # 3. Restore helper bat
    restore_path = os.path.join(OUT_DIR, "Restore-Original-Config.bat")
    with open(restore_path, "wb") as f:
        f.write(RESTORE_BAT.encode("utf-8"))

    # 4. Full LocalServer folder (excluding any runtime state.json / logs / __pycache__)
    local_patterns = [
        "LocalServer/README.md",
        "LocalServer/cert.pem",
        "LocalServer/key.pem",
        "LocalServer/server.py",
        "LocalServer/handlers.py",
        "LocalServer/state.py",
        "LocalServer/schema.py",
        "LocalServer/useroptions.py",
        "LocalServer/start.ps1",
        "LocalServer/data/*.json",
        "LocalServer/tools/*.py",
        "LocalServer/devdata/*",
    ]
    skip_names = {"state.json", "player-model-backup.json"}
    for pat in local_patterns:
        matches = sorted(glob.glob(os.path.join(ROOT, *pat.split("/"))))
        if not matches:
            sys.stderr.write(f"ERROR: missing LocalServer pattern: {pat}\n")
            return 1
        for src in matches:
            if os.path.isfile(src) and os.path.basename(src) not in skip_names:
                rel = os.path.relpath(src, ROOT).replace(os.sep, "/")
                copy_into(src, rel)

    # 5. Detailed FreeCam & LocalServer reference manual inside Docs/
    copy_into(os.path.join(ROOT, "FreeCam", "DropIn-Ready", "README.txt"),
              "Docs/DebugMenu-Full-Reference.txt")

    # 6. Top-level INSTRUCTIONS.txt & SHA256SUMS.txt
    dll_hash = sha256_file(os.path.join(OUT_DIR, "dinput8.dll"))
    instructions_path = os.path.join(OUT_DIR, "INSTRUCTIONS.txt")
    with open(instructions_path, "wb") as f:
        f.write(build_instructions(dll_hash).encode("utf-8"))

    checksum_targets = [
        "dinput8.dll",
        "Play-TriadWars.bat",
        "Play-TriadWars-FPS.bat",
        "Change-Look.bat",
        "Player-Model-Changer.bat",
        "Restore-Original-Config.bat",
        "LocalServer/server.py",
        "LocalServer/handlers.py",
        "LocalServer/state.py",
    ]
    sum_lines = []
    for rel in checksum_targets:
        win_rel = rel.replace("/", "\\")
        digest = sha256_file(os.path.join(OUT_DIR, *rel.split("/")))
        sum_lines.append(f"{digest}  {win_rel}")
    with open(os.path.join(OUT_DIR, "SHA256SUMS.txt"), "wb") as f:
        f.write(("\r\n".join(sum_lines) + "\r\n").encode("utf-8"))

    # 7. Also create TriadWars-DragAndDrop.zip with identical root-relative layout
    all_files = []
    for base, _, files in os.walk(OUT_DIR):
        for name in sorted(files):
            full = os.path.join(base, name)
            rel = os.path.relpath(full, OUT_DIR).replace(os.sep, "/")
            all_files.append((full, rel))
    all_files.sort(key=lambda pair: pair[1])

    with zipfile.ZipFile(OUT_ZIP, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for full, rel in all_files:
            zf.write(full, rel)

    total_bytes = sum(os.path.getsize(full) for full, _ in all_files)
    print(f"Built folder: {OUT_DIR} ({len(all_files)} files, {total_bytes / 1e6:.2f} MB)")
    print(f"Built zip:    {OUT_ZIP} ({os.path.getsize(OUT_ZIP) / 1e6:.2f} MB, sha256 {sha256_file(OUT_ZIP)})")
    print(f"dinput8.dll:  {dll_hash}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
