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
    'qTreeRB::Get': (0x1a63e0, bytes.fromhex('4c 8d 49 20 48 8b c1 49')),
    'case-sensitive symbol constructor': (0x1b82a0, bytes.fromhex('83 c8 ff 4c 8b c2 4c 8b')),
    'uppercase symbol constructor': (0x1b8300, bytes.fromhex('41 83 c8 ff 4c 8b ca 4c 8b d1 48 85 d2 75 07')),
    'ActionNode::FindWithOldPath': (0x29dcf0, bytes.fromhex('48 8b c4 41 56 48 83 ec')),
    'ActionController::Play(node)': (0x2a0130, bytes.fromhex('48 85 d2 0f 84 6e 01 00')),
    'ActionController::Play(reset)': (0x2a0730, bytes.fromhex('48 8b 51 18 45 33 c0 48')),
    'ActionController::Stop': (0x2a3270, bytes.fromhex('40 53 48 83 ec 20 80 3d')),
    'AnimationGroup::AddRefCount': (0x3d86f0, bytes.fromhex('ff 81 b4 00 00 00 ff 81')),
    'AnimationDataBase::FindAnimBank': (0x3df230, bytes.fromhex('40 53 48 83 ec 20 48 8b')),
    'AnimationDataBase::GetInstance': (0x3e0850, bytes.fromhex('48 8b 05 c9 0a 1c 02 c3')),
    'AnimationDataBaseSystem::GetInstance': (0x3e0860, bytes.fromhex('48 8b 05 51 0a 1c 02 c3')),
    'AnimationDataBase::IsStreamedIn': (0x3e2950, bytes.fromhex('48 89 5c 24 08 57 48 83')),
    'AnimationDataBaseSystem::LoadAnimBank': (0x3e2a90, bytes.fromhex('40 53 48 81 ec 80 00 00')),
    'Creature::PlayAnimation': (0x3e3d30, bytes.fromhex('48 8b c4 57 48 81 ec f0 00 00 00 48 c7 40 90 fe ff ff ff')),
    'AnimationGroup::SubRefCount': (0x3e5500, bytes.fromhex('48 89 5c 24 08 57 48 83')),
    'AnimationDataBase::UnloadAnimBank': (0x3e7c00, bytes.fromhex('48 89 5c 24 08 48 89 74')),
    'character animation component lookup': (0x5b0870, bytes.fromhex('48 8b 41 68 48 8b 80 a0 00 00 00 48 85 c0 74 24')),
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
