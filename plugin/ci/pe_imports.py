#!/usr/bin/env python3
"""Lists the DLLs a Windows PE file (.vst3/.dll/.exe) imports, with the standard library only. Fails when it imports a DLL that is not part of
Windows itself, i.e. when it would need a Visual C++ runtime (VCRUNTIME*, MSVCP*, MSVCR*, api-ms-win-crt-*, UCRTBASE, concrt*).
usage: pe_imports.py <file> [<file> ...]"""
import struct
import sys

FORBIDDEN_PREFIXES = ("vcruntime", "msvcp", "msvcr", "vcomp", "concrt", "api-ms-win-crt-", "ucrtbase", "vccorlib")


def imports(path):
    d = open(path, "rb").read()
    if d[:2] != b"MZ":
        raise SystemExit("%s: not a PE file" % path)
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    if d[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("%s: no PE header" % path)
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    optsz = struct.unpack_from("<H", d, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", d, opt)[0]
    if magic != 0x20B:
        raise SystemExit("%s: not a 64-bit PE (magic %#x)" % (path, magic))
    dd = opt + 112  # data directories (PE32+)
    imp_rva, _ = struct.unpack_from("<II", d, dd + 8)  # entry 1: import table
    secs = []
    s = opt + optsz
    for i in range(nsec):
        vsz, va, rsz, rptr = struct.unpack_from("<IIII", d, s + 8 + 40 * i)
        secs.append((va, max(vsz, rsz), rptr))

    def off(rva):
        for va, sz, ptr in secs:
            if va <= rva < va + sz:
                return rva - va + ptr
        raise SystemExit("%s: bad rva %#x" % (path, rva))

    names = []
    if imp_rva:
        p = off(imp_rva)
        while True:
            oft, ts, fwd, name_rva, ft = struct.unpack_from("<IIIII", d, p)
            if name_rva == 0:
                break
            n = off(name_rva)
            e = d.index(b"\0", n)
            names.append(d[n:e].decode("ascii"))
            p += 20
    return names


bad = 0
for f in sys.argv[1:]:
    names = imports(f)
    print("%s imports: %s" % (f, ", ".join(names)))
    for n in names:
        if n.lower().startswith(FORBIDDEN_PREFIXES):
            print("  NEEDS A RUNTIME: %s" % n)
            bad = 1
if len(sys.argv) < 2:
    raise SystemExit(__doc__)
print("no extra runtime needed" if not bad else "FAIL: extra runtime needed")
sys.exit(bad)
