#!/usr/bin/env python3
import argparse
import hashlib
import os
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


def read_sites(patch_dir):
    with open(os.path.join(patch_dir, "sites")) as f:
        for line in f:
            name, addr, old, *kind = line.split()
            data = kind == ["data"]
            if old.startswith("free:"):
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


def assemble(patch_dir, sites, work):
    obj, elf = os.path.join(work, "patch.o"), os.path.join(work, "patch.elf")
    run("as", "--32", "-o", obj, os.path.join(patch_dir, "patch.s"))
    starts = [f"--section-start=.{name}={addr:#x}" for name, addr, _, _ in sites]
    run("ld", "-m", "elf_i386", "-e", "0", "-o", elf, *starts, obj)
    code = {}
    for name, _, _, _ in sites:
        out = os.path.join(work, name + ".bin")
        run("objcopy", "-O", "binary", "-j", "." + name, elf, out)
        with open(out, "rb") as f:
            code[name] = f.read()
    return code


def word_changes(orig, patched):
    rows = []
    for off in range(0, len(orig) - len(orig) % 4, 4):
        if orig[off:off + 4] != patched[off:off + 4]:
            rows.append((off, *struct.unpack_from("<I", orig, off), *struct.unpack_from("<I", patched, off)))
    return rows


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
    with tempfile.TemporaryDirectory() as work:
        code = assemble(args.patch_dir, sites, work)
    segs = load_segments(orig)
    patched = bytearray(orig)
    labels = {}
    for name, addr, old, data in sites:
        new = code[name]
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
        for o in range(off & ~3, off + len(new), 4):
            labels[o] = name
        print(f"[build_patch] site={name} addr={addr:#010x} offset={off:#x} bytes={len(new)}")
    rows = word_changes(orig, patched)
    with open(os.path.join(args.patch_dir, manifest["CHANGES"]), "w") as f:
        for off, old, new in rows:
            f.write(f"{off:#010x}\t{old:#010x}\t{new:#010x}\t{labels[off]}\n")
    sha = hashlib.sha256(patched).hexdigest()
    manifest["PATCHED_SHA256"] = sha
    with open(os.path.join(args.patch_dir, "manifest"), "w") as f:
        f.writelines(f"{k}={v}\n" for k, v in manifest.items())
    if args.out:
        with open(args.out, "wb") as f:
            f.write(patched)
        os.chmod(args.out, 0o755)
    print(f"[build_patch] ok rows={len(rows)} sha256={sha}")


if __name__ == "__main__":
    main()
