#!/usr/bin/env python3
"""Inspect GOBTENHANCED (gobt.elf) imports, exports and forbidden strings.

Usage: prx_inspect.py ELF [--pro-nid-table nid_660_data.c] [--libdoc PSPLibDoc-6.60.xml]
                      [--pro-sctrl SystemCtrlForKernel.S]

Checks (exit code 1 on any failure):
  * every imported library/NID is either a native 6.60 NID listed in
    PSPLibDoc 6.60 for that library, or an old NID that PRO-B10's 6.60 NID
    resolver translates, or (SystemCtrlForKernel) a PRO-B10 export NID;
  * only expected libraries are imported;
  * exports: syslib only (module_start/stop/reboot_before/info), no syscall exports;
  * no forbidden strings (flash0:, flash1:, ms0:, BCCMD/PS-key helpers).
"""
import re
import struct
import sys

ALLOWED_LIBS = {
    "IoFileMgrForKernel", "ThreadManForKernel", "SysMemForKernel", "LoadCoreForKernel",
    "ModuleMgrForKernel", "InterruptManagerForKernel", "UtilsForKernel",
    "sceSysEventForKernel", "sceRtc_driver", "SystemCtrlForKernel", "SysclibForKernel",
    "KDebugForKernel", "InitForKernel",
}
FORBIDDEN = [b"flash0:", b"flash1:", b"ms0:", b"sceSysconCtrlBtPower", b"BtSwitchCallback",
             b"BtPowerCallback"]


def sections(data):
    (e_shoff,) = struct.unpack_from("<I", data, 0x20)
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 0x2E)
    secs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        name, typ, flags, addr, offset, size = struct.unpack_from("<IIIIII", data, off)
        secs.append([name, typ, flags, addr, offset, size])
    strtab = secs[e_shstrndx]
    for s in secs:
        end = data.index(b"\0", strtab[4] + s[0])
        s[0] = data[strtab[4] + s[0]:end].decode()
    return secs


def vaddr_reader(data, secs):
    def read(addr, n):
        for name, typ, flags, a, off, size in secs:
            if typ != 8 and a <= addr and addr + n <= a + size and (flags & 2):
                return data[off + addr - a: off + addr - a + n]
        raise ValueError("unmapped 0x%x" % addr)

    def cstr(addr):
        out = b""
        while True:
            c = read(addr, 1)
            if c == b"\0":
                return out.decode()
            out += c
            addr += 1
    return read, cstr


def parse(path):
    data = open(path, "rb").read()
    secs = sections(data)
    read, cstr = vaddr_reader(data, secs)
    by = {s[0]: s for s in secs}
    imports = {}
    st = by[".lib.stub"]
    off = 0
    while off + 20 <= st[5]:
        name_p, ver, attr, ln, vc, fc, nids_p, stubs_p = struct.unpack_from(
            "<IHHBBHII", data, st[4] + off)
        lib = cstr(name_p)
        nids = [struct.unpack("<I", read(nids_p + 4 * i, 4))[0] for i in range(fc)]
        imports.setdefault(lib, []).extend(nids)
        off += ln * 4
    exports = {}
    et = by[".lib.ent"]
    off = 0
    while off + 16 <= et[5]:
        name_p, ver, attr, ln, vc, fc, tab_p = struct.unpack_from("<IHHBBHI", data, et[4] + off)
        lib = cstr(name_p) if name_p else "syslib"
        exports[lib] = (attr, fc, vc)
        off += ln * 4
    return data, imports, exports


def load_resolver(path):
    """lib -> set(old nids) from PRO nid_660_data.c."""
    out, lib = {}, None
    for line in open(path, encoding="latin-1"):
        m = re.search(r"static nid_entry (\w+)_nid\[\]", line)
        if m:
            lib = m.group(1)
        m2 = re.search(r"\{\s*0x([0-9A-Fa-f]{8}),\s*0x([0-9A-Fa-f]{8}),?\s*\}", line)
        if m2 and lib:
            out.setdefault(lib, set()).add(int(m2.group(1), 16))
    return out


def load_libdoc(path):
    """lib -> set(nids) from PSPLibDoc-6.60.xml."""
    out, lib, inlib = {}, None, False
    for line in open(path, encoding="utf-8"):
        if "<LIBRARY>" in line:
            inlib, lib = True, None
            continue
        if "</LIBRARY>" in line:
            inlib = False
            continue
        if not inlib:
            continue
        m = re.search(r"<NAME>([^<]+)</NAME>", line)
        if m and lib is None:
            lib = m.group(1)
            continue
        m = re.search(r"<NID>0x([0-9A-Fa-f]{8})</NID>", line)
        if m and lib:
            out.setdefault(lib, set()).add(int(m.group(1), 16))
    return out


def load_sctrl(path):
    return {int(m.group(1), 16) for m in re.finditer(r'"SystemCtrlForKernel",0x([0-9A-Fa-f]{8})',
                                                      open(path).read())}


def main():
    args = sys.argv[1:]
    elf = args[0]
    opts = dict(zip(args[1::2], args[2::2]))
    data, imports, exports = parse(elf)
    ok = True
    res = load_resolver(opts["--pro-nid-table"]) if "--pro-nid-table" in opts else {}
    doc = load_libdoc(opts["--libdoc"]) if "--libdoc" in opts else {}
    sctrl = load_sctrl(opts["--pro-sctrl"]) if "--pro-sctrl" in opts else set()
    print("IMPORTS")
    for lib, nids in sorted(imports.items()):
        allowed = lib in ALLOWED_LIBS
        print(" %-28s %s" % (lib, "" if allowed else "UNEXPECTED-LIBRARY"))
        ok &= allowed
        for nid in nids:
            how = []
            if nid in doc.get(lib, ()):
                how.append("native-6.60")
            if nid in res.get(lib, ()):
                how.append("PRO-resolved")
            if lib == "SystemCtrlForKernel" and nid in sctrl:
                how.append("PRO-B10-export")
            status = ",".join(how) if how else "UNVERIFIED"
            if not how and (doc or res or sctrl):
                ok = False
            print("   0x%08X %s" % (nid, status))
    print("EXPORTS")
    for lib, (attr, fc, vc) in exports.items():
        print(" %-16s attr=0x%04X funcs=%d vars=%d" % (lib, attr, fc, vc))
    if set(exports) - {"syslib"}:
        print("FAIL: GOBTENHANCED must export nothing but syslib")
        ok = False
    if exports.get("syslib", (0, 0, 0))[1] != 3:
        print("FAIL: syslib must export module_start, module_stop, module_reboot_before")
        ok = False
    for f in FORBIDDEN:
        if f in data:
            print("FAIL: forbidden string %r" % f)
            ok = False
    print("RESULT", "PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
