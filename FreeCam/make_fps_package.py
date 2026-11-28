"""Make the optional launcher + menu DLL package; run after building the DLL."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import hashlib

root = Path(__file__).resolve().parent.parent
dll = (root / 'FreeCam/menu/dist/dinput8.dll').read_bytes()
launcher = (root / 'Play-TriadWars-FPS.bat').read_bytes().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n')
readme = '''Triad Wars - optional FPS cap (Build 45)

1. Close the game. Find the folder containing TriadWars.exe and Play-TriadWars.bat.
2. Back up any existing dinput8.dll before replacing it. If it is a different
   mod, this package replaces it: do not overwrite it without a backup.
   ReShade must remain dxgi.dll, not dinput8.dll.
3. Extract dinput8.dll and Play-TriadWars-FPS.bat into that folder.
4. Run Play-TriadWars-FPS.bat and choose a cap; it calls your existing
   Play-TriadWars.bat, which starts the local server and the game.
   For an A/B comparison, exit the game and use the normal Play-TriadWars.bat.

This is an experimental, per-launch frame limiter inside the debug-menu DLL.
It sleeps after Present to avoid running faster than the selected frame rate.
It may reduce CPU/GPU load when the game would otherwise exceed the cap, but it
can also increase input latency or make pacing worse, especially with VSync or
other limiters. It does not fix all stutter, slow hardware, streaming, or game
engine bottlenecks. Performance has not been measured or tested in-game.
Try one limiter at a time; compare in the same location and conditions.

Undo: use Play-TriadWars.bat for no cap. To remove the DLL, delete dinput8.dll
and restore your backed-up one if you had one. This also removes the debug menu.
Delete Play-TriadWars-FPS.bat if no longer wanted. No game settings, executable,
registry, Windows power plans, priority or global timer settings are modified.

DLL SHA256: ''' + hashlib.sha256(dll).hexdigest() + '\n'
out = root / 'FreeCam/TriadWars-FPS-Launcher.zip'
with ZipFile(out, 'w', ZIP_DEFLATED, compresslevel=9) as z:
    z.writestr('dinput8.dll', dll)
    z.writestr('Play-TriadWars-FPS.bat', launcher)
    z.writestr('START-HERE.txt', readme.replace('\n', '\r\n').encode('utf-8'))
print(out, out.stat().st_size)
