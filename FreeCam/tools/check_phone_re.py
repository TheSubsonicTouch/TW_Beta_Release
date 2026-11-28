"""Inspect phone-related landmarks in a Triad Wars executable, without modifying it.

Usage: python FreeCam/tools/check_phone_re.py path/to/TriadWars.exe
A matching result identifies static code/data only; it does not restore or test a phone.
"""
import argparse
import hashlib
import struct
from pathlib import Path

from check_animation_re import EXPECTED_SHA256, rva_to_offset

LANDMARKS = {
    'stat tracker getter': (0x531020, '40 53 48 83 ec 30 48 c7 44 24 20 fe ff ff ff 8b'),
    'boolean stat setter': (0x53ef20, '40 57 48 83 ec 30 48 c7 44 24 20 fe ff ff ff 48 89 5c 24 48 48 89 74 24 50'),
    'EnablePDA property name reference': (0x52fdea, '48 8d 15 57 4e 44 01'),
    'EnablePDA setter call, index 4': (0x52fe79, '44 0f b6 c6 ba 04 00 00 00 49 8b cd e8 96 f0 00 00'),
    'EnableValet property name reference': (0x52fe8e, '48 8d 15 c3 4d 44 01'),
    'EnableValet setter call, index 5': (0x52fec0, 'ba 05 00 00 00 49 8b cd e8 53 f0 00 00'),
    'EquipUP action symbol constructor': (0x1640bf0, '48 83 ec 38 48 c7 44 24 20 fe ff ff ff 48 8d 15 c4 68 2d 00'),
}
MARKERS = (b'EnablePDA\0', b'EnableValet\0', b'EquipUP\0',
           b'STATE_PHONE_CONTACTS\0', b'UIHK_PDAWidget',
           b'UIHK_PDAPhoneContactsWidget', b'ValetVehicle\0')


def inspect(data):
    """Return digest, byte-landmark results, and literal-marker results."""
    digest = hashlib.sha256(data).hexdigest()
    findings = {}
    for name, (rva, hex_bytes) in LANDMARKS.items():
        expected = bytes.fromhex(hex_bytes)
        offset = rva_to_offset(data, rva, len(expected))
        findings[name] = data[offset:offset + len(expected)] == expected
    return digest, findings, {s.decode('ascii').rstrip('\0'): s in data for s in MARKERS}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe')
    args = parser.parse_args()
    try:
        digest, landmarks, markers = inspect(Path(args.exe).read_bytes())
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(2, 'Cannot inspect executable: %s\n' % exc)
    print('SHA-256:', digest)
    print('Researched executable:', 'MATCH' if digest == EXPECTED_SHA256 else 'DIFFERENT')
    for name, matches in landmarks.items():
        print('%s: %s' % (name, 'MATCH' if matches else 'DIFFERENT'))
    for name, found in markers.items():
        print('Literal %s: %s' % (name, 'present' if found else 'not found'))
    print('Static evidence only; missing names do not prove missing code/assets.')
    print('Phone UI, input, contacts and valet behavior are NOT verified or restored.')
    return 0 if digest == EXPECTED_SHA256 and all(landmarks.values()) else 1


if __name__ == '__main__':
    raise SystemExit(main())
