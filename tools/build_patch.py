#!/usr/bin/env python3
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile


def refuse(msg):
    print(f"[build_patch] refused: {msg}")
    sys.exit(1)


def read_manifest(patch_dir):
    with open(os.path.join(patch_dir, "manifest")) as f:
        return dict(line.rstrip("\n").split("=", 1) for line in f if "=" in line)


def read_symbols(patch_dir):
    path = os.path.join(patch_dir, "symbols")
    if not os.path.exists(path):
        return []
    with open(path) as f:
        return [line.split() for line in f if line.strip()]


def read_sites(patch_dir):
    with open(os.path.join(patch_dir, "sites")) as f:
        for line in f:
            name, addr, old, *kind = line.split()
            data = kind == ["data"]
            if old == "section":
                yield name, int(addr, 16), None, data
            elif old.startswith("free:"):
                yield name, int(addr, 16), int(old[5:]), data
            else:
                yield name, int(addr, 16), bytes.fromhex(old), data


def load_pe_segments(data):
    pe, = struct.unpack_from("<I", data, 0x3c)
    count, = struct.unpack_from("<H", data, pe + 6)
    opt_size, = struct.unpack_from("<H", data, pe + 20)
    base, = struct.unpack_from("<I", data, pe + 24 + 28)
    header_size, = struct.unpack_from("<I", data, pe + 24 + 60)
    segs = [(base, 0, header_size, 0)]
    table = pe + 24 + opt_size
    for i in range(count):
        _, _, rva, raw_size, raw_off, _, _, _, _, flags = struct.unpack_from("<8sIIIIIIHHI", data, table + i * 40)
        segs.append((base + rva, raw_off, raw_size, 1 if flags & 0x20000000 else 0))
    return segs


def pe_layout(data):
    pe, = struct.unpack_from("<I", data, 0x3c)
    count, opt_size = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    table = opt + opt_size
    secs = [struct.unpack_from("<8sIIIIIIHHI", data, table + i * 40) for i in range(count)]
    return pe, opt, table, secs


def align(v, a):
    return (v + a - 1) & ~(a - 1)


def data_dir(data, opt, i):
    return struct.unpack_from("<II", data, opt + 96 + i * 8)


def add_section(data, name, code):
    pe, opt, table, secs = pe_layout(data)
    sec_align, file_align = struct.unpack_from("<II", data, opt + 32)
    image_size, header_size = struct.unpack_from("<II", data, opt + 56)
    if data_dir(data, opt, 4) != (0, 0):
        refuse("image has a certificate table")
    last = max(secs, key=lambda s: s[4])
    if last[4] % file_align or last[3] % file_align:
        refuse(f"last section {last[0].rstrip(bytes(1)).decode()} is not file aligned")
    if last[4] + last[3] != len(data):
        refuse(f"image has {len(data) - last[4] - last[3]} bytes of overlay data")
    entry = table + len(secs) * 40
    if entry + 40 > header_size or any(data[entry:entry + 40]):
        refuse("no room in the header for another section entry")
    if not code:
        refuse("new section is empty")
    rva, raw = align(image_size, sec_align), align(len(code), file_align)
    out = bytearray(data)
    struct.pack_into("<8sIIIIIIHHI", out, entry, name, len(code), rva, raw, len(data), 0, 0, 0, 0, 0x60000020)
    struct.pack_into("<H", out, pe + 6, len(secs) + 1)
    struct.pack_into("<I", out, opt + 56, rva + align(len(code), sec_align))
    struct.pack_into("<I", out, opt + 4, struct.unpack_from("<I", data, opt + 4)[0] + raw)
    out += code + bytes(raw - len(code))
    base, = struct.unpack_from("<I", data, opt + 28)
    return bytes(out), base + rva


def rva_offset(secs, rva):
    for _, vsize, va, raw, off, *_ in secs:
        if va <= rva < va + max(vsize, raw):
            return off + rva - va
    refuse(f"rva {rva:#x} is outside every section")


def reloc_bounds(data):
    _, opt, _, secs = pe_layout(data)
    rva, size = data_dir(data, opt, 5)
    for _, vsize, va, raw, off, *_ in secs:
        if va <= rva < va + vsize:
            return opt, off + rva - va, size, off + min(vsize, raw)
    refuse("image has no relocation section")


def read_relocs(data):
    _, start, size, _ = reloc_bounds(data)
    out, pos = [], start
    while pos < start + size:
        page, block = struct.unpack_from("<II", data, pos)
        for at in range(pos + 8, pos + block, 2):
            word, = struct.unpack_from("<H", data, at)
            if word >> 12 == 3:
                out.append((page + (word & 0xFFF), at))
            elif word >> 12:
                refuse(f"relocation type {word >> 12} at {at:#x} is not handled")
        pos += block
    return out


def rewrite_relocs(data, ranges, new_rvas):
    opt, start, size, limit = reloc_bounds(data)
    out, new = bytearray(data), set(new_rvas)
    for rva, at in read_relocs(data):
        for site, n in ranges:
            if rva >= site + n or rva + 4 <= site:
                continue
            if rva < site or rva + 4 > site + n:
                refuse(f"relocation at rva {rva:#x} crosses the edge of the site at {site:#x}")
            if rva in new:
                new.discard(rva)
            else:
                struct.pack_into("<H", out, at, 0)
    pages = {}
    for rva in sorted(new):
        pages.setdefault(rva & ~0xFFF, []).append(0x3000 | rva & 0xFFF)
    blocks = bytearray()
    for page, words in sorted(pages.items()):
        words += [0] * (len(words) % 2)
        blocks += struct.pack("<II", page, 8 + 2 * len(words)) + struct.pack(f"<{len(words)}H", *words)
    if start + size + len(blocks) > limit:
        refuse(f"relocation section has {limit - start - size} bytes free, needs {len(blocks)}")
    out[start + size:start + size + len(blocks)] = blocks
    struct.pack_into("<I", out, opt + 96 + 5 * 8 + 4, size + len(blocks))
    return bytes(out)


def dynamic_base(data):
    _, opt, _, _ = pe_layout(data)
    return bool(struct.unpack_from("<H", data, opt + 70)[0] & 0x40)


def pe_checksum(data):
    _, opt, _, _ = pe_layout(data)
    padded = data + bytes(len(data) % 2)
    total = 0
    for i in range(0, len(padded), 2):
        if opt + 64 <= i < opt + 68:
            continue
        total += struct.unpack_from("<H", padded, i)[0]
        total = (total & 0xFFFF) + (total >> 16)
    return ((total + (total >> 16)) & 0xFFFF) + len(data)


INSN = re.compile(r"^\s*([0-9a-f]+):\t((?:[0-9a-f]{2} )+)\s*\t(\S+)\s*(.*)$")


def find_unrelocated(listing, lo, hi, relocs):
    found = []
    for line in listing.splitlines():
        m = INSN.match(line)
        if not m or m.group(3).startswith(("call", "j", "loop")):
            continue
        addr, size = int(m.group(1), 16), len(m.group(2).split())
        for v in (int(x, 16) for x in re.findall(r"0x([0-9a-f]+)", m.group(4))):
            if lo <= v < hi and not any(addr <= r < addr + size for r in relocs):
                found.append((addr, v))
    return found


def load_segments(data):
    if data[:2] == b"MZ":
        return load_pe_segments(data)
    phoff, = struct.unpack_from("<I", data, 0x1c)
    phentsize, phnum = struct.unpack_from("<HH", data, 0x2a)
    segs = []
    for i in range(phnum):
        ptype, off, vaddr, _, filesz, _, flags, _ = struct.unpack_from("<8I", data, phoff + i * phentsize)
        if ptype == 1:
            segs.append((vaddr, off, filesz, flags))
    return segs


def file_offset(segs, addr, size, data):
    for vaddr, off, filesz, flags in segs:
        if vaddr <= addr and addr + size <= vaddr + filesz:
            if not data and not flags & 1:
                refuse(f"site {addr:#010x} is not in an executable segment")
            return off + addr - vaddr
    refuse(f"site {addr:#010x} size {size} is outside every loaded segment")


def run(*cmd):
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
    if r.returncode:
        refuse(f"{cmd[0]} failed: {r.stderr.strip()}")


def output(*cmd):
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
    if r.returncode:
        refuse(f"{cmd[0]} failed: {r.stderr.strip()}")
    return r.stdout


def assemble(patch_dir, sites, work, pe):
    obj, elf = os.path.join(work, "patch.o"), os.path.join(work, "patch.elf")
    run("as", "--32", "-o", obj, os.path.join(patch_dir, "patch.s"))
    starts = [f"--section-start=.{name}={addr:#x}" for name, addr, _, _ in sites]
    syms = [f"--defsym={name}={addr}" for name, addr in read_symbols(patch_dir)]
    run("ld", "-m", "elf_i386", "-e", "0", *(["-q"] if pe else []), "-o", elf, *starts, *syms, obj)
    code = {}
    for name, _, _, _ in sites:
        out = os.path.join(work, name + ".bin")
        run("objcopy", "-O", "binary", "-j", "." + name, elf, out)
        with open(out, "rb") as f:
            code[name] = f.read()
    if not pe:
        return code, set(), ""
    relocs = set()
    for line in output("readelf", "-rW", elf).splitlines():
        f = line.split()
        if len(f) < 3 or not re.fullmatch(r"[0-9a-f]{8}", f[0]):
            continue
        if f[2] == "R_386_32":
            relocs.add(int(f[0], 16))
        elif f[2] != "R_386_PC32":
            refuse(f"relocation {f[2]} at {f[0]} is not handled")
    listing = output("objdump", "-d", "-M", "intel", *(f"-j.{name}" for name, _, _, data in sites if not data), elf)
    return code, relocs, listing


def word_changes(orig, patched):
    rows = []
    orig = orig + bytes(len(patched) - len(orig))
    for off in range(0, len(orig) - len(orig) % 4, 4):
        if orig[off:off + 4] != patched[off:off + 4]:
            rows.append((off, *struct.unpack_from("<I", orig, off), *struct.unpack_from("<I", patched, off)))
    return rows


def pe_finish(patched, sites, code, relocs, listing, ranges, labels):
    _, opt, _, _ = pe_layout(patched)
    base, = struct.unpack_from("<I", patched, opt + 28)
    for name, addr, old, _ in sites:
        if old is not None:
            continue
        start = len(patched)
        patched, va = add_section(patched, b"." + name.encode(), code[name])
        if va != addr:
            refuse(f"section {name} loads at {va:#010x}, sites say {addr:#010x}")
        ranges.append((addr, len(code[name])))
        for o in range(start, len(patched), 4):
            labels[o] = name
        print(f"[build_patch] section={name} addr={addr:#010x} offset={start:#x} bytes={len(code[name])}")
    if not dynamic_base(patched):
        return patched
    image_size, = struct.unpack_from("<I", patched, opt + 56)
    for addr, value in find_unrelocated(listing, base, base + image_size, relocs):
        refuse(f"absolute address {value:#010x} at {addr:#010x} has no relocation")
    _, _, _, secs = pe_layout(patched)
    for va in sorted(relocs):
        if not any(a <= va and va + 4 <= a + n for a, n in ranges):
            refuse(f"relocation at {va:#010x} is outside the patched code")
        value, = struct.unpack_from("<I", patched, rva_offset(secs, va - base))
        if not base <= value < base + image_size:
            refuse(f"relocation at {va:#010x} holds {value:#010x}, outside the image")
    patched = rewrite_relocs(patched, [(a - base, n) for a, n in ranges], [va - base for va in relocs])
    _, start, size, _ = reloc_bounds(patched)
    for o in range(start & ~3, start + size, 4):
        labels.setdefault(o, "relocs")
    out = bytearray(patched)
    struct.pack_into("<I", out, opt + 64, pe_checksum(patched))
    for o in range(0, struct.unpack_from("<I", patched, opt + 60)[0], 4):
        labels.setdefault(o, "headers")
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description="assemble a patch and write its change table")
    ap.add_argument("patch_dir")
    ap.add_argument("original")
    ap.add_argument("--out", help="also write the patched executable here")
    args = ap.parse_args()
    manifest = read_manifest(args.patch_dir)
    with open(args.original, "rb") as f:
        orig = f.read()
    if hashlib.sha256(orig).hexdigest() != manifest["ORIGINAL_SHA256"]:
        refuse(f"unknown original {args.original}")
    sites = list(read_sites(args.patch_dir))
    pe = orig[:2] == b"MZ"
    with tempfile.TemporaryDirectory() as work:
        code, relocs, listing = assemble(args.patch_dir, sites, work, pe)
    segs = load_segments(orig)
    patched = bytearray(orig)
    labels, ranges = {}, []
    for name, addr, old, data in sites:
        new = code[name]
        if old is None:
            continue
        off = file_offset(segs, addr, len(new), data)
        have = orig[off:off + len(new)]
        if isinstance(old, int):
            if len(new) > old:
                refuse(f"cave {name} needs {len(new)} bytes, has {old}")
        elif have != old:
            refuse(f"site {name} at {addr:#010x} holds {have.hex()}, expected {old.hex()}")
        elif len(new) != len(old):
            refuse(f"site {name} assembles to {len(new)} bytes, replaces {len(old)}")
        patched[off:off + len(new)] = new
        ranges.append((addr, len(new)))
        for o in range(off & ~3, off + len(new), 4):
            labels[o] = name
        print(f"[build_patch] site={name} addr={addr:#010x} offset={off:#x} bytes={len(new)}")
    if pe:
        patched = bytearray(pe_finish(bytes(patched), sites, code, relocs, listing, ranges, labels))
    rows = word_changes(orig, patched)
    with open(os.path.join(args.patch_dir, manifest["CHANGES"]), "w") as f:
        for off, old, new in rows:
            f.write(f"{off:#010x}\t{old:#010x}\t{new:#010x}\t{labels[off]}\n")
    sha = hashlib.sha256(patched).hexdigest()
    manifest["PATCHED_SHA256"] = sha
    manifest.pop("PATCHED_SIZE", None)
    if len(patched) != len(orig):
        manifest["PATCHED_SIZE"] = str(len(patched))
    with open(os.path.join(args.patch_dir, "manifest"), "w") as f:
        f.writelines(f"{k}={v}\n" for k, v in manifest.items())
    if args.out:
        with open(args.out, "wb") as f:
            f.write(patched)
        os.chmod(args.out, 0o755)
    print(f"[build_patch] ok rows={len(rows)} sha256={sha}")


if __name__ == "__main__":
    main()
