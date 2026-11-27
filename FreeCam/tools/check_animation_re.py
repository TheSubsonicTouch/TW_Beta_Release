"""Check animation-research landmarks in a user-supplied TriadWars.exe.

No game files are modified. This verifies code bytes, not in-game behaviour.
Usage: python FreeCam/tools/check_animation_re.py path/to/TriadWars.exe
"""
import argparse
import hashlib
import struct
from pathlib import Path

# Exact initial bytes of the functions in the researched executable, NOT signatures
# to use on a different build. Bytes were collected from the executable's .text section.
EXPECTED_SHA256 = '6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b'
LANDMARKS = {
    'uppercase symbol constructor': (0x1b8300, bytes.fromhex('41 83 c8 ff 4c 8b ca 4c 8b d1 48 85 d2 75 07')),
    'character animation component lookup': (0x5b0870, bytes.fromhex('48 8b 41 68 48 8b 80 a0 00 00 00 48 85 c0 74 24')),
    'animation wrapper candidate': (0x5a4df0, bytes.fromhex('48 83 ec 48 48 8b 89 98 00 00 00 c7 44 24 50 00 00 00 00')),
    'creature play candidate': (0x3e3d30, bytes.fromhex('48 8b c4 57 48 81 ec f0 00 00 00 48 c7 40 90 fe ff ff ff')),
}


def rva_to_offset(data, rva, length):
    if len(data) < 0x40 or data[:2] != b'MZ':
        raise ValueError('Not a PE executable')
    pe, = struct.unpack_from('<I', data, 0x3c)
    if pe + 24 > len(data) or data[pe:pe + 4] != b'PE\0\0':
        raise ValueError('Invalid PE header')
    machine, sections = struct.unpack_from('<HH', data, pe + 4)
    optsize, = struct.unpack_from('<H', data, pe + 20)
    if machine != 0x8664 or pe + 24 + optsize > len(data):
        raise ValueError('Not an x64 PE executable')
    table = pe + 24 + optsize
    for i in range(sections):
        pos = table + 40 * i
        if pos + 40 > len(data):
            raise ValueError('Truncated section table')
        _, va, raw_size, raw = struct.unpack_from('<IIII', data, pos + 8)
        if va <= rva and rva + length <= va + raw_size:
            offset = raw + rva - va
            if offset + length <= len(data):
                return offset
    raise ValueError('RVA is not backed by file data: 0x%x' % rva)


def check(path):
    data = Path(path).read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    print('SHA-256:', digest)
    ok = digest == EXPECTED_SHA256
    print('Researched executable:', 'MATCH' if ok else 'DIFFERENT')
    for name, (rva, expected) in LANDMARKS.items():
        offset = rva_to_offset(data, rva, len(expected))
        matches = data[offset:offset + len(expected)] == expected
        print('%s (RVA 0x%x): %s' % (name, rva, 'MATCH' if matches else 'DIFFERENT'))
        ok = ok and matches
    print('Static byte match only; animation playback and safe thread are unverified.')
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe')
    args = parser.parse_args()
    try:
        return 0 if check(args.exe) else 1
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(2, 'Cannot inspect executable: %s\n' % exc)


if __name__ == '__main__':
    raise SystemExit(main())
