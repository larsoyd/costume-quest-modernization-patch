import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
from build_patch import file_offset, load_segments  # noqa: E402


def tiny_pe():
    data = bytearray(0x600)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x80)
    data[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HH", data, 0x84, 0x14C, 2)
    struct.pack_into("<H", data, 0x94, 0xE0)
    opt = 0x98
    struct.pack_into("<H", data, opt, 0x10B)
    struct.pack_into("<I", data, opt + 28, 0x400000)
    struct.pack_into("<I", data, opt + 60, 0x200)
    sections = opt + 0xE0
    struct.pack_into("<8sIIIIIIHHI", data, sections, b".text", 0x150, 0x1000, 0x200, 0x200, 0, 0, 0, 0, 0x60000020)
    struct.pack_into("<8sIIIIIIHHI", data, sections + 40, b".data", 0x100, 0x2000, 0x200, 0x400, 0, 0, 0, 0, 0xC0000040)
    return bytes(data)


class PeSegments(unittest.TestCase):
    def test_code_maps_through_the_section_table(self):
        segs = load_segments(tiny_pe())
        self.assertEqual(file_offset(segs, 0x401010, 4, False), 0x210)

    def test_data_section_needs_the_data_marker(self):
        segs = load_segments(tiny_pe())
        self.assertEqual(file_offset(segs, 0x402004, 4, True), 0x404)
        with self.assertRaises(SystemExit):
            file_offset(segs, 0x402004, 4, False)

    def test_header_is_a_data_site(self):
        segs = load_segments(tiny_pe())
        self.assertEqual(file_offset(segs, 0x4000DE, 2, True), 0xDE)

    def test_bytes_past_the_raw_data_are_refused(self):
        segs = load_segments(tiny_pe())
        with self.assertRaises(SystemExit):
            file_offset(segs, 0x401200, 4, False)


if __name__ == "__main__":
    unittest.main()
