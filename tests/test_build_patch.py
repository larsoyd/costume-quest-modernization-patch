import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
from build_patch import (add_section, dynamic_base, file_offset, find_unrelocated, load_segments, pe_checksum,  # noqa: E402
                         read_relocs, rewrite_relocs)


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


def reloc_pe(entries, slack=0x100):
    small = tiny_pe()
    data = bytearray(small[:0x200] + bytes(0x200) + small[0x200:])
    struct.pack_into("<I", data, 0x98 + 60, 0x400)
    for i in range(2):
        struct.pack_into("<I", data, 0x98 + 0xE0 + i * 40 + 20, 0x400 + i * 0x200)
    struct.pack_into("<H", data, 0x86, 3)
    table = bytearray()
    pages = {}
    for rva in entries:
        pages.setdefault(rva & ~0xFFF, []).append(0x3000 | rva & 0xFFF)
    for page, words in sorted(pages.items()):
        words += [0] * (len(words) % 2)
        table += struct.pack("<II", page, 8 + 2 * len(words)) + struct.pack(f"<{len(words)}H", *words)
    raw = len(table) + slack
    raw += -raw % 0x200
    struct.pack_into("<8sIIIIIIHHI", data, 0x98 + 0xE0 + 80, b".reloc", len(table) + slack, 0x3000, raw, 0x800,
                     0, 0, 0, 0, 0x42000040)
    struct.pack_into("<II", data, 0x98 + 96 + 5 * 8, 0x3000, len(table))
    struct.pack_into("<I", data, 0x98 + 56, 0x4000)
    struct.pack_into("<I", data, 0x98 + 32, 0x1000)
    struct.pack_into("<I", data, 0x98 + 36, 0x200)
    return bytes(data + table + bytes(raw - len(table)))


def u32(data, off):
    return struct.unpack_from("<I", data, off)[0]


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


class Section(unittest.TestCase):
    def test_appends_an_executable_section_after_the_last(self):
        orig = reloc_pe([])
        out, va = add_section(orig, b".cqmod", b"\xc3" * 0x250)
        self.assertEqual(va, 0x404000)
        self.assertEqual(struct.unpack_from("<H", out, 0x86)[0], 4)
        name, vsize, rva, raw, off, *_, flags = struct.unpack_from("<8sIIIIIIHHI", out, 0x98 + 0xE0 + 120)
        self.assertEqual((name, vsize, rva, raw, off, flags), (b".cqmod\0\0", 0x250, 0x4000, 0x400, len(orig), 0x60000020))
        self.assertEqual(u32(out, 0x98 + 56), 0x5000)
        self.assertEqual(u32(out, 0x98 + 4), 0x400)
        self.assertEqual(len(out), len(orig) + 0x400)
        self.assertEqual(out[len(orig):len(orig) + 0x250], b"\xc3" * 0x250)
        self.assertEqual(out[:0x86], orig[:0x86])

    def test_refuses_without_room_for_the_section_entry(self):
        data = bytearray(reloc_pe([]))
        struct.pack_into("<I", data, 0x98 + 60, 0x98 + 0xE0 + 120 + 20)
        with self.assertRaises(SystemExit):
            add_section(bytes(data), b".cqmod", b"\xc3")

    def test_refuses_overlay_data(self):
        with self.assertRaises(SystemExit):
            add_section(reloc_pe([]) + b"x" * 0x200, b".cqmod", b"\xc3")

    def test_refuses_a_certificate_table(self):
        data = bytearray(reloc_pe([]))
        struct.pack_into("<II", data, 0x98 + 96 + 4 * 8, 0x800, 0x10)
        with self.assertRaises(SystemExit):
            add_section(bytes(data), b".cqmod", b"\xc3")

    def test_refuses_a_misaligned_last_section(self):
        data = bytearray(reloc_pe([]))
        struct.pack_into("<I", data, 0x98 + 0xE0 + 80 + 20, 0x801)
        with self.assertRaises(SystemExit):
            add_section(bytes(data), b".cqmod", b"\xc3")

    def test_checksum_matches_the_reference_algorithm(self):
        data = bytearray(reloc_pe([0x1010]))
        struct.pack_into("<I", data, 0x98 + 64, 0xDEADBEEF)
        total = 0
        for i in range(0, len(data), 2):
            if i in (0x98 + 64, 0x98 + 66):
                continue
            total += struct.unpack_from("<H", data, i)[0]
            total = (total & 0xFFFF) + (total >> 16)
        self.assertEqual(pe_checksum(bytes(data)), ((total + (total >> 16)) & 0xFFFF) + len(data))


class Relocs(unittest.TestCase):
    def test_dynamic_base_follows_the_header_flag(self):
        data = bytearray(reloc_pe([]))
        struct.pack_into("<H", data, 0x98 + 70, 0x8140)
        self.assertTrue(dynamic_base(bytes(data)))
        struct.pack_into("<H", data, 0x98 + 70, 0x8100)
        self.assertFalse(dynamic_base(bytes(data)))

    def test_reads_highlow_entries(self):
        self.assertEqual([r for r, _ in read_relocs(reloc_pe([0x1010, 0x1ffc, 0x2004]))], [0x1010, 0x1FFC, 0x2004])

    def test_entry_inside_a_site_without_a_new_operand_is_dropped(self):
        out = rewrite_relocs(reloc_pe([0x1010, 0x1020]), [(0x100E, 8)], [])
        self.assertEqual([r for r, _ in read_relocs(out)], [0x1020])

    def test_entry_kept_where_the_new_code_has_its_own_operand(self):
        out = rewrite_relocs(reloc_pe([0x1010]), [(0x100E, 8)], [0x1010])
        self.assertEqual([r for r, _ in read_relocs(out)], [0x1010])

    def test_entry_crossing_a_site_edge_is_refused(self):
        for site in [(0x1012, 8), (0x100A, 8)]:
            with self.assertRaises(SystemExit):
                rewrite_relocs(reloc_pe([0x1010]), [site], [])

    def test_new_entries_are_appended_by_page(self):
        orig = reloc_pe([0x1010])
        out = rewrite_relocs(orig, [], [0x4008, 0x4004, 0x5000])
        self.assertEqual([r for r, _ in read_relocs(out)], [0x1010, 0x4004, 0x4008, 0x5000])
        self.assertEqual(u32(out, 0x98 + 96 + 5 * 8 + 4), u32(orig, 0x98 + 96 + 5 * 8 + 4) + 12 + 12)
        self.assertEqual(len(out), len(orig))

    def test_refuses_when_the_new_entries_do_not_fit(self):
        with self.assertRaises(SystemExit):
            rewrite_relocs(reloc_pe([0x1010], slack=0), [], list(range(0x4000, 0x4400, 4)))


class Unrelocated(unittest.TestCase):
    listing = (
        "  b4a000:\ta1 84 fc a8 00          \tmov    eax,ds:0xa8fc84\n"
        "  b4a005:\te8 f6 63 a6 ff          \tcall   5b0400 <x>\n"
        "  b4a00a:\tb8 00 00 80 3f          \tmov    eax,0x3f800000\n"
        "  b4a00f:\tf3 0f 59 05 1c e1 96 00 \tmulss  xmm0,DWORD PTR ds:0x96e11c\n"
    )

    def test_image_address_without_a_reloc_is_reported(self):
        got = find_unrelocated(self.listing, 0x400000, 0xB4B000, {0xB4A013})
        self.assertEqual(got, [(0xB4A000, 0xA8FC84)])

    def test_relocated_operands_and_branches_pass(self):
        self.assertEqual(find_unrelocated(self.listing, 0x400000, 0xB4B000, {0xB4A001, 0xB4A013}), [])


if __name__ == "__main__":
    unittest.main()
