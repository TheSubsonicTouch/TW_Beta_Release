"""Offline tests for the read-only phone landmark checker."""
import struct
import unittest

import check_phone_re as phone


def fake_pe():
    # One small file-backed section per landmark; RVAs need not be contiguous.
    data = bytearray(0x2000)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 0x3c, 0x80)
    data[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<HH', data, 0x84, 0x8664, len(phone.LANDMARKS))
    struct.pack_into('<H', data, 0x94, 0)
    table = 0x98
    for i, (_, (rva, hex_bytes)) in enumerate(phone.LANDMARKS.items()):
        raw = 0x400 + 0x100 * i
        expected = bytes.fromhex(hex_bytes)
        struct.pack_into('<IIII', data, table + i * 40 + 8, len(expected), rva, len(expected), raw)
        data[raw:raw + len(expected)] = expected
    return data


class PhoneInspectorTests(unittest.TestCase):
    def test_matching_landmarks_are_not_identity_proof(self):
        digest, landmarks, markers = phone.inspect(fake_pe())
        self.assertNotEqual(digest, phone.EXPECTED_SHA256)
        self.assertTrue(all(landmarks.values()))
        self.assertFalse(markers['EnablePDA'])

    def test_changed_bytes_are_reported(self):
        data = fake_pe()
        data[0x400] ^= 1
        _, landmarks, _ = phone.inspect(data)
        self.assertFalse(landmarks['stat tracker getter'])
        self.assertTrue(landmarks['boolean stat setter'])

    def test_rejects_invalid_executable(self):
        with self.assertRaises(ValueError):
            phone.inspect(b'not a PE')


if __name__ == '__main__':
    unittest.main()
