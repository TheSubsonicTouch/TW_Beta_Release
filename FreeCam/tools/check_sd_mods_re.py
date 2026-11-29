"""Verify Sleeping Dogs gameplay & render-tweaker RVAs and prologues in TriadWars.exe.

Usage: python3 FreeCam/tools/check_sd_mods_re.py path/to/TriadWars.exe
Parses kPrologues directly from freecam_sd_gameplay.cpp and freecam_render_tweaker.cpp
and verifies that every 8-byte prologue and global RVA matches retail TriadWars.exe.
"""
import argparse
import hashlib
import re
import struct
from pathlib import Path

from check_animation_re import EXPECTED_SHA256, rva_to_offset

REPO_ROOT = Path(__file__).resolve().parents[2]
CPP_SOURCES = (
    REPO_ROOT / "FreeCam" / "menu" / "freecam_sd_gameplay.cpp",
    REPO_ROOT / "FreeCam" / "menu" / "freecam_render_tweaker.cpp",
    REPO_ROOT / "FreeCam" / "menu" / "freecam_animation.cpp",
)

# Static initial values in .data that must match in retail TriadWars.exe:
STATIC_FLOATS = {
    "LOD distance scale default (0x2282944)": (0x2282944, 30.0),
    "Camera near plane sanity (0x2282940)": (0x2282940, 0.02),
}

STATIC_BYTES = {
    "RenderFrameFeatures default block (0x2282d90..+11)": (
        0x2282D90,
        bytes([1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0]),
    ),
    "Water surface enable default (0x228293e)": (0x228293E, bytes([1])),
    "Exterior world enable default (0x228294c)": (0x228294C, bytes([1])),
    "UFG::Camera::GetProjectionMatrix accessor (0xcfbf0, 25B)": (
        0xCFBF0,
        b"\x80\xb9\x00\x01\x00\x00\x00\x48\x8d\x81\x90\x01\x00\x00\x75\x07"
        b"\x48\x8d\x81\xc0\x00\x00\x00\xf3\xc3",
    ),
    "UFG::Camera::GetViewMatrix accessor (0xcfc30, 22B)": (
        0xCFC30,
        b"\x80\xb9\x00\x01\x00\x00\x00\x48\x8d\x81\x10\x01\x00\x00\x75\x04"
        b"\x48\x8d\x41\x40\xf3\xc3",
    ),
    "AttackRightsComponent::CanBeEngagedShared m_IsOutOfFight check (0x382e04)": (
        0x382E04,
        bytes.fromhex("41 f6 86 30 08 00 00 20"),
    ),
}

CONST_RVAS_RE = re.compile(
    r"constexpr\s+uintptr_t\s+(kRva\w+)\s*=\s*(0x[0-9a-fA-F]+)u?\s*;"
)
PROLOGUE_RE = re.compile(
    r"\{\s*(kRva\w+|0x[0-9a-fA-F]+u?)\s*,\s*\{([^}]+)\}\s*\}"
)


def parse_prologues_from_cpp():
    entries = []
    for path in CPP_SOURCES:
        text = path.read_text(encoding="utf-8")
        consts = {m.group(1): int(m.group(2), 16) for m in CONST_RVAS_RE.finditer(text)}
        for m in PROLOGUE_RE.finditer(text):
            sym, raw_bytes = m.group(1), m.group(2)
            rva = consts[sym] if sym in consts else int(sym.rstrip("u"), 16)
            bs = bytes(int(tok.strip(), 0) for tok in raw_bytes.split(",") if tok.strip())
            if len(bs) != 8:
                raise ValueError(f"{path.name}:{sym}: expected 8 bytes, got {len(bs)}")
            entries.append((f"{path.stem}:{sym}", rva, bs))
    return entries


def inspect(data: bytes):
    digest = hashlib.sha256(data).hexdigest()
    prologues = {}
    for label, rva, expected in parse_prologues_from_cpp():
        off = rva_to_offset(data, rva, 8)
        actual = data[off : off + 8]
        prologues[f"{label} @ 0x{rva:x}"] = (actual == expected, actual.hex(" "), expected.hex(" "))

    data_checks = {}
    for label, (rva, want) in STATIC_FLOATS.items():
        off = rva_to_offset(data, rva, 4)
        (got,) = struct.unpack_from("<f", data, off)
        data_checks[label] = abs(got - want) < 1e-4

    for label, (rva, want_bytes) in STATIC_BYTES.items():
        off = rva_to_offset(data, rva, len(want_bytes))
        got_bytes = data[off : off + len(want_bytes)]
        data_checks[label] = got_bytes == want_bytes

    return digest, prologues, data_checks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", help="Path to retail TriadWars.exe")
    args = parser.parse_args()
    data = Path(args.exe).read_bytes()
    digest, prologues, data_checks = inspect(data)

    print("SHA-256:", digest)
    print("Researched executable:", "MATCH" if digest == EXPECTED_SHA256 else "DIFFERENT")
    ok = digest == EXPECTED_SHA256
    for name, (matched, actual_hex, want_hex) in prologues.items():
        status = "MATCH" if matched else f"MISMATCH (got {actual_hex}, want {want_hex})"
        print(f"Prologue {name}: {status}")
        ok = ok and matched
    for name, matched in data_checks.items():
        print(f"Data {name}: {'MATCH' if matched else 'MISMATCH'}")
        ok = ok and matched
    print(f"Total verified prologues: {len(prologues)}, data invariants: {len(data_checks)}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
