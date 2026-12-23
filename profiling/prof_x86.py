#!/usr/bin/env python3
"""Maps an x86 guest address to a module and a function.

The emulator's perf map names every translated block x86_<address>_<size>, with the address in the guest's own
address space, which is the process's address space. /proc/<pid>/maps says which file is mapped there; the module
files give the function. PE modules (Wine's DLLs and the Windows program) are read for COFF symbols and the export
table, ELF modules (the Unix half of Wine, guest libraries) for .symtab and .dynsym. A module without a file or
without symbols resolves to module+0x<offset>.

CLI (for a quick look): prof_x86.py --maps <maps file>... [--root <prefix to strip>] [--moddir <dir>] <hex address>...
"""
import argparse
import bisect
import os
import re
import struct
import sys


PE_LIKE = re.compile(r"\.(dll|exe|drv|ocx|sys|acm|ax|cpl|tlb|vxd|mui|scr)$", re.I)


def _cstr(data, off):
    end = data.find(b"\0", off)
    return data[off:end if end >= 0 else len(data)].decode("latin1")


def _pe_name(name):
    # i386 decoration: _name for cdecl, _name@N for stdcall.
    if name.startswith("_"):
        name = name[1:]
    return re.sub(r"@\d+$", "", name)


class PE:
    kind = "pe"

    def __init__(self, data):
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a PE file")
        _machine, nsec, _ts, symptr, nsym, optsz, _chars = struct.unpack_from("<HHIIIHH", data, pe + 4)
        opt = pe + 24
        magic = struct.unpack_from("<H", data, opt)[0]
        if magic != 0x10B:
            raise ValueError("not a PE32 image")
        self.size = struct.unpack_from("<I", data, opt + 56)[0]
        export = struct.unpack_from("<II", data, opt + 96)
        self.sections = []
        for i in range(nsec):
            _name, vs, va, _rs, rp = struct.unpack_from("<8sIIII", data, opt + optsz + 40 * i)
            self.sections.append((va, vs, rp))
        syms = {}
        for rva, name in self._exports(data, export):
            syms.setdefault(rva, name)
        if symptr and nsym:
            strtab = symptr + 18 * nsym
            i = 0
            while i < nsym:
                raw, val, sec, typ, _cls, aux = struct.unpack_from("<8sIhHBB", data, symptr + 18 * i)
                if typ == 0x20 and 0 < sec <= len(self.sections):
                    if raw[:4] == b"\0\0\0\0":
                        name = _cstr(data, strtab + struct.unpack_from("<I", raw, 4)[0])
                    else:
                        name = raw.rstrip(b"\0").decode("latin1")
                    syms[self.sections[sec - 1][0] + val] = _pe_name(name)
                i += 1 + aux
        self.syms = sorted(syms.items())
        self._addrs = [a for a, _ in self.syms]

    def _rva_to_off(self, data, rva):
        for va, vs, rp in self.sections:
            if va <= rva < va + max(vs, 1):
                return rp + rva - va
        return None

    def _exports(self, data, export):
        rva, size = export
        off = self._rva_to_off(data, rva) if rva else None
        if off is None:
            return
        _c, _t, _mj, _mn, _n, _base, nfunc, nname, aof, aon, aoo = struct.unpack_from("<IIHHIIIIIII", data, off)
        fo, no, oo = (self._rva_to_off(data, x) for x in (aof, aon, aoo))
        if None in (fo, no, oo):
            return
        for i in range(nname):
            nrva = struct.unpack_from("<I", data, no + 4 * i)[0]
            ordn = struct.unpack_from("<H", data, oo + 2 * i)[0]
            frva = struct.unpack_from("<I", data, fo + 4 * ordn)[0]
            if rva <= frva < rva + size:
                continue
            noff = self._rva_to_off(data, nrva)
            if noff is not None:
                yield frva, _cstr(data, noff)

    def lookup(self, rva):
        i = bisect.bisect_right(self._addrs, rva) - 1
        if i < 0 or rva - self.syms[i][0] > 0x10000:
            return None
        return self.syms[i][1], rva - self.syms[i][0]


class ELF:
    kind = "elf"

    def __init__(self, data):
        if data[:5] != b"\x7fELF\x01":
            raise ValueError("not a 32-bit ELF file")
        (_t, _m, _v, _entry, phoff, shoff, _fl, _ehs, phentsize, phnum, shentsize, shnum,
         shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
        self.loads = []
        for i in range(phnum):
            ptype, poff, pva, _pp, pfsz, pmsz, _pf, _pa = struct.unpack_from("<IIIIIIII", data, phoff + phentsize * i)
            if ptype == 1:
                self.loads.append((poff, pva, pfsz))
        secs = []
        for i in range(shnum):
            secs.append(struct.unpack_from("<IIIIIIIIII", data, shoff + shentsize * i))
        syms = {}
        for want in (2, 11):
            for sh in secs:
                if sh[1] != want:
                    continue
                strsec = secs[sh[6]]
                for j in range(sh[5] // 16):
                    nm, val, sz, info, _o, shndx = struct.unpack_from("<IIIBBH", data, sh[4] + 16 * j)
                    if info & 0xF in (1, 2) and shndx != 0 and val and nm:
                        syms.setdefault(val, (sz, _cstr(data, strsec[4] + nm)))
        self.syms = sorted((a, s, n) for a, (s, n) in syms.items())
        self._addrs = [a for a, _, _ in self.syms]

    def vaddr(self, file_off):
        for poff, pva, pfsz in self.loads:
            if poff <= file_off < poff + pfsz:
                return pva + file_off - poff
        return None

    def lookup(self, va):
        i = bisect.bisect_right(self._addrs, va) - 1
        if i < 0:
            return None
        a, sz, name = self.syms[i]
        if va - a > max(sz, 0x400) and sz:
            return None
        return name, va - a


class Resolver:
    """maps: text of /proc/<pid>/maps; strip: path prefix the chroot adds; moddir: local mirror of the module files."""

    def __init__(self, maps_text, strip="", moddir=None):
        self.moddir = moddir
        self.strip = strip.rstrip("/")
        self.maps = []
        for line in maps_text.splitlines():
            m = re.match(r"([0-9a-f]+)-([0-9a-f]+) (\S+) ([0-9a-f]+) \S+ \d+\s*(.*)$", line)
            if m:
                path = re.sub(r" \(deleted\)$", "", m.group(5))
                self.maps.append((int(m.group(1), 16), int(m.group(2), 16), int(m.group(4), 16), path))
        self.maps = sorted(set(self.maps))
        self._starts = [m[0] for m in self.maps]
        self._mods = {}
        bases = {}
        for s, e, off, path in self.maps:
            if path.startswith("/") and (path not in bases or s < bases[path]):
                bases[path] = s
        self.bases = bases
        self.extents = []
        for path, base in bases.items():
            mod = self.module(path)
            if mod is not None and mod.kind == "pe":
                self.extents.append((base, base + mod.size, path))
        self.extents.sort()
        self._ext_starts = [x[0] for x in self.extents]

    def relpath(self, path):
        if self.strip and path.startswith(self.strip + "/"):
            return path[len(self.strip):]
        return path

    def local_file(self, path):
        if not self.moddir:
            return None
        f = os.path.join(self.moddir, self.relpath(path).lstrip("/"))
        return f if os.path.isfile(f) else None

    def module(self, path):
        if path in self._mods:
            return self._mods[path]
        mod = None
        f = self.local_file(path)
        if f:
            with open(f, "rb") as fh:
                data = fh.read()
            for cls in (PE, ELF):
                try:
                    mod = cls(data)
                    break
                except (ValueError, struct.error, IndexError):
                    continue
        self._mods[path] = mod
        return mod

    def guest_path(self, addr):
        """Path of the file that holds addr: its own mapping, or the PE image whose anonymous tail covers it."""
        i = bisect.bisect_right(self._starts, addr) - 1
        if i < 0:
            return None
        if addr < self.maps[i][1]:
            path = self.maps[i][3]
            return path if path.startswith("/") else None
        while i >= 0 and not self.maps[i][3].startswith("/"):
            i -= 1
        if i < 0:
            return None
        path = self.maps[i][3]
        if not PE_LIKE.search(path):
            return None
        mod = self.module(path)
        reach = mod.size if mod is not None and mod.kind == "pe" else 0x2000000
        return path if addr - self.bases[path] < reach else None

    def resolve(self, addr):
        """(module, function or None, offset). Offset is from the function, or the module's RVA / file offset."""
        k = bisect.bisect_right(self._ext_starts, addr) - 1
        if k >= 0 and addr < self.extents[k][1]:
            path = self.extents[k][2]
            mod = self.module(path)
            rva = addr - self.extents[k][0]
            hit = mod.lookup(rva)
            name = os.path.basename(path)
            return (name, hit[0], hit[1]) if hit else (name, None, rva)
        i = bisect.bisect_right(self._starts, addr) - 1
        if i >= 0 and addr < self.maps[i][1]:
            s, e, off, path = self.maps[i]
            if path.startswith("/"):
                name = os.path.basename(path)
                fo = addr - s + off
                mod = self.module(path)
                if mod is not None and mod.kind == "elf":
                    va = mod.vaddr(fo)
                    hit = mod.lookup(va) if va is not None else None
                    if hit:
                        return name, hit[0], hit[1]
                    return name, None, fo
                if mod is None and PE_LIKE.search(path):
                    return name, None, addr - self.bases.get(path, s)
                return name, None, fo
        p = self.guest_path(addr)
        if p:
            return os.path.basename(p), None, addr - self.bases.get(p, 0)
        return "?", None, addr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--maps", nargs="+", required=True)
    ap.add_argument("--root", default="")
    ap.add_argument("--moddir")
    ap.add_argument("addr", nargs="+")
    a = ap.parse_args()
    text = "".join(open(f, errors="replace").read() for f in a.maps)
    r = Resolver(text, a.root, a.moddir)
    for x in a.addr:
        mod, fn, off = r.resolve(int(x, 16))
        print("%s -> %s!%s+0x%x" % (x, mod, fn or "?", off))


if __name__ == "__main__":
    sys.exit(main())
