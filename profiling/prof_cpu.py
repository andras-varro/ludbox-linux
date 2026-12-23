#!/usr/bin/env python3
"""Reports for the cpu runs of arca-prof.sh.

  prof_cpu.py report <run dir> [--top N] [--moddir DIR]   top self, top inclusive, threads, modules, folded stacks
  prof_cpu.py modules <run dir>                           guest modules (paths on the unit) that the samples need
  prof_cpu.py diff <run A> <run B> [--top N]              what changed in CPU load between two runs

A run dir holds what arca-prof-unit.sh collected: samples.txt (perf script text, leaf frame first), meta.txt,
threads.0/.1, stat.0/.1 and, per sampled process, maps.<pid> and perfmap.<pid>. report writes report.txt,
folded.txt (root first, one "a;b;c count" line per distinct stack) and profile.json (read again by diff).
"""
import argparse
import bisect
import collections
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prof_x86  # noqa: E402

HDR = re.compile(r"^(?P<comm>.+?)\s+(?P<pid>\d+)/(?P<tid>\d+)\s+\[(?P<cpu>\d+)\]\s+(?P<time>\d+\.\d+):\s*(?P<period>\d+)?\s*$")
FRAME = re.compile(r"^\s+(?P<ip>[0-9a-f]+)\s+(?P<sym>.*?)\s+\((?P<dso>.*)\)\s*$")
SYMOFF = re.compile(r"^(.*)\+0x([0-9a-f]+)$")
X86BLOCK = re.compile(r"^x86_([0-9a-f]+)_([0-9a-f]+)$")
BUCKET = 0x100


def read_kv(path):
    out = {}
    if os.path.isfile(path):
        for line in open(path, errors="replace"):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                out[k] = v
    return out


def parse_samples(path):
    """Yields (comm, pid, tid, cpu, frames) with frames leaf first as (ip, sym, offset, dso)."""
    cur = None
    with open(path, errors="replace") as fh:
        for line in fh:
            line = line.rstrip("\n")
            if not line.strip():
                if cur is not None:
                    yield cur
                    cur = None
                continue
            if line[0] not in " \t":
                if cur is not None:
                    yield cur
                m = HDR.match(line)
                cur = (m["comm"], int(m["pid"]), int(m["tid"]), int(m["cpu"]), []) if m else None
                continue
            if cur is None:
                continue
            m = FRAME.match(line)
            if not m:
                continue
            sym, off = m["sym"], 0
            so = SYMOFF.match(sym)
            if so:
                sym, off = so.group(1), int(so.group(2), 16)
            cur[4].append((int(m["ip"], 16), sym, off, m["dso"]))
    if cur is not None:
        yield cur


class PidMaps:
    def __init__(self, text, strip):
        self.strip = strip.rstrip("/") if strip != "/" else ""
        rows = set()
        for line in text.splitlines():
            m = re.match(r"([0-9a-f]+)-([0-9a-f]+) \S+ ([0-9a-f]+) \S+ \d+\s+(/.*)$", line)
            if m:
                path = re.sub(r" \(deleted\)$", "", m.group(4))
                rows.add((int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16), self.rel(path)))
        self.rows = sorted(rows)
        self.starts = [r[0] for r in self.rows]
        self.base = {}
        for s, e, off, path in self.rows:
            if path not in self.base or s < self.base[path]:
                self.base[path] = s

    def rel(self, path):
        if self.strip and path.startswith(self.strip + "/"):
            return path[len(self.strip):]
        return path

    def offset(self, dso, ip):
        """Offset of ip from the load base of the module, or None when the maps do not know the module."""
        base = self.base.get(dso)
        return None if base is None or ip < base else ip - base


class Namer:
    def __init__(self, run, moddir):
        self.run = run
        self.meta = read_kv(os.path.join(run, "meta.txt"))
        self.root = self.meta.get("root", "/")
        self.moddir = moddir
        self.maps = {}
        self.x86 = {}
        self.cache = {}
        self.x86_hits = 0
        self.x86_total = 0

    def pid_maps(self, pid):
        if pid not in self.maps:
            f = os.path.join(self.run, "maps.%d" % pid)
            text = open(f, errors="replace").read() if os.path.isfile(f) else ""
            self.maps[pid] = PidMaps(text, self.root)
        return self.maps[pid]

    def resolver(self, pid):
        if pid not in self.x86:
            f = os.path.join(self.run, "maps.%d" % pid)
            if os.path.isfile(f) and self.moddir:
                self.x86[pid] = prof_x86.Resolver(open(f, errors="replace").read(), self.root if self.root != "/" else "", self.moddir)
            else:
                self.x86[pid] = None
        return self.x86[pid]

    def name(self, pid, fr):
        """(function label, module label) of one frame."""
        key = (pid, fr[0], fr[1], fr[3])
        hit = self.cache.get(key)
        if hit is None:
            hit = self.cache[key] = self._name(pid, fr)
        return hit

    def _name(self, pid, fr):
        ip, sym, _off, dso = fr
        if dso.startswith("[kernel"):
            return "kernel!" + (sym if sym != "[unknown]" else "?"), "[kernel]"
        blk = X86BLOCK.match(sym)
        if blk:
            return self._x86(pid, int(blk.group(1), 16))
        base = os.path.basename(dso) if dso.startswith("/") else dso
        if sym != "[unknown]":
            return "%s!%s" % (base, sym), base
        if dso.startswith("/"):
            off = self.pid_maps(pid).offset(dso, ip)
            if off is not None:
                return "%s+0x%x" % (base, off & ~(BUCKET - 1)), base
        return "%s!?" % base if dso != "[unknown]" else "[unknown]", base

    def _x86(self, pid, addr):
        self.x86_total += 1
        r = self.resolver(pid)
        if r is None:
            return "x86!?", "x86:?"
        mod, fn, off = r.resolve(addr)
        if mod == "?":
            return "x86!?", "x86:?"
        self.x86_hits += 1
        if fn:
            return "%s!%s" % (mod, fn), "x86:" + mod
        return "%s+0x%x" % (mod, off & ~(BUCKET - 1)), "x86:" + mod


def build_profile(run, moddir, namer=None):
    namer = namer or Namer(run, moddir)
    p = {
        "total": 0,
        "self": collections.Counter(),
        "incl": collections.Counter(),
        "dso": collections.Counter(),
        "threads": {},
        "pids": collections.Counter(),
        "folded": collections.Counter(),
        "depth": collections.Counter(),
    }
    for comm, pid, tid, _cpu, frames in parse_samples(os.path.join(run, "samples.txt")):
        if not frames:
            continue
        names = [namer.name(pid, f) for f in frames]
        p["total"] += 1
        leaf, leaf_mod = names[0]
        p["self"][leaf] += 1
        p["dso"][leaf_mod] += 1
        p["pids"][(pid, comm)] += 1
        for n in {n for n, _ in names}:
            p["incl"][n] += 1
        t = p["threads"].setdefault("%d/%d" % (pid, tid), {"comm": comm, "n": 0, "self": collections.Counter()})
        t["n"] += 1
        t["self"][leaf] += 1
        p["depth"][min(len(names), 8)] += 1
        p["folded"][";".join([re.sub(r"[; ]", "_", comm)] + [re.sub(r"[; ]", "_", n) for n, _ in reversed(names)])] += 1
    p["x86_total"] = namer.x86_total
    p["x86_resolved"] = namer.x86_hits
    return p


def tick_deltas(run):
    def load(name):
        out = {}
        f = os.path.join(run, name)
        if os.path.isfile(f):
            for line in open(f):
                w = line.split()
                if len(w) >= 5:
                    out["%s/%s" % (w[0], w[1])] = (int(w[2]) + int(w[3]), w[4])
        return out
    a, b = load("threads.0"), load("threads.1")
    return {k: (b[k][0] - a.get(k, (0, ""))[0], b[k][1]) for k in b}


def system_busy(run):
    def load(name):
        f = os.path.join(run, name)
        if not os.path.isfile(f):
            return None
        v = [int(x) for x in open(f).read().split()[1:9]]
        return sum(v), v[3] + v[4]
    a, b = load("stat.0"), load("stat.1")
    if not a or not b or b[0] == a[0]:
        return None
    return 100.0 * (1 - (b[1] - a[1]) / (b[0] - a[0]))


def window_secs(run, meta):
    """Length of the measured window in seconds: the all-cpu tick delta over the cpu count, else the requested time."""
    f0, f1 = os.path.join(run, "stat.0"), os.path.join(run, "stat.1")
    cpus = int(meta.get("cpus", "0") or 0)
    clk = int(meta.get("clk_tck", "100") or 100)
    if os.path.isfile(f0) and os.path.isfile(f1) and cpus:
        a = sum(int(x) for x in open(f0).read().split()[1:9])
        b = sum(int(x) for x in open(f1).read().split()[1:9])
        if b > a:
            return (b - a) / cpus / clk
    return float(meta.get("secs", "0") or 0)


def table(rows, header):
    w = [max(len(str(r[i])) for r in rows + [header]) for i in range(len(header))]
    lines = ["  ".join(str(h).ljust(w[i]) if i == len(header) - 1 or isinstance(h, str) and h.startswith("<") else str(h).rjust(w[i])
                       for i, h in enumerate(header))]
    for r in rows:
        lines.append("  ".join(str(c).rjust(w[i]) if i < len(r) - 1 else str(c) for i, c in enumerate(r)))
    return "\n".join(lines)


def top_rows(counter, total, n):
    return [("%5.1f" % (100.0 * c / total), c, name) for name, c in counter.most_common(n)]


def make_report(run, p, meta, top):
    total = p["total"]
    freq = int(meta.get("freq", "0") or 0)
    secs = int(meta.get("secs", "0") or 0)
    out = []
    out.append("run     %s  (%s, kernel %s, %s)" % (meta.get("tag", ""), meta.get("date", ""), meta.get("kernel", ""), meta.get("perf", "")))
    out.append("event   %s at %s Hz, call graph %s, %s s, target %s%s" % (
        meta.get("event", "?"), freq, meta.get("graph", "?"), secs, meta.get("target", "?"),
        "" if meta.get("root", "/") == "/" else " in chroot " + meta["root"]))
    busy = system_busy(run)
    ticks = tick_deltas(run)
    clk = int(meta.get("clk_tck", "100") or 100)
    tgt = sum(v[0] for v in ticks.values())
    win = window_secs(run, meta)
    if meta.get("target") == "system":
        out.append("cpu     system %s busy of %s cpus over %.1f s" % (
            "n/a" if busy is None else "%.1f%%" % busy, meta.get("cpus", "?"), win))
    else:
        out.append("cpu     system %s busy of %s cpus; target %.1f%% of one core (%d ticks over %.1f s)" % (
            "n/a" if busy is None else "%.1f%%" % busy, meta.get("cpus", "?"), 100.0 * tgt / clk / win if win else 0.0, tgt, win))
    sysf = os.path.join(run, "sys.txt")
    if os.path.isfile(sysf):
        for line in open(sysf):
            out.append("state   " + line.strip())
    out.append("samples %d%s" % (total, "" if not freq or not secs else " (about %.1f%% of the %d the rate allows on one core)" % (100.0 * total / (freq * secs), freq * secs)))
    err = os.path.join(run, "record.err")
    if os.path.isfile(err) and os.path.getsize(err):
        out.append("record.err " + open(err, errors="replace").read().strip().replace("\n", " | ")[:300])
    if meta.get("record_rc", "0") != "0":
        out.append("WARNING record exited with %s" % meta.get("record_rc"))
    if total == 0:
        out.append("\nno samples")
        return "\n".join(out)
    deep = sum(c for d, c in p["depth"].items() if d > 1)
    out.append("stacks  %d%% of the samples have more than one frame" % round(100.0 * deep / total))
    if p["x86_total"]:
        out.append("x86     %d of %d guest-code frames mapped to a module" % (p["x86_resolved"], p["x86_total"]))
    out.append("\n== top self (the function the cpu was in)")
    out.append(table(top_rows(p["self"], total, top), ("self%", "n", "<function")))
    if deep:
        out.append("\n== top inclusive (the function was anywhere on the stack; needs a call graph)")
        out.append(table(top_rows(p["incl"], total, top), ("incl%", "n", "<function")))
    else:
        out.append("\n== top inclusive: skipped, the samples carry no call chain")
    out.append("\n== by module (where the leaf frame lives)")
    out.append(table(top_rows(p["dso"], total, top), ("self%", "n", "<module")))
    out.append("\n== by thread (pid/tid; cpu% is of one core, from /proc ticks)")
    rows = []
    for key, t in sorted(p["threads"].items(), key=lambda kv: -kv[1]["n"])[:top]:
        tk = ticks.get(key, (0, ""))[0]
        cpu = "%.1f" % (100.0 * tk / clk / win) if win and key in ticks else "-"
        best = ", ".join("%s %d%%" % (n, round(100.0 * c / t["n"])) for n, c in t["self"].most_common(3))
        rows.append(("%5.1f" % (100.0 * t["n"] / total), t["n"], cpu, key, t["comm"], best))
    out.append(table(rows, ("self%", "n", "cpu%", "pid/tid", "comm", "<top functions")))
    if len(p["pids"]) > 1:
        out.append("\n== by process")
        out.append(table([("%5.1f" % (100.0 * c / total), c, "%d" % pid, comm) for (pid, comm), c in p["pids"].most_common(top)],
                         ("self%", "n", "pid", "<comm")))
    return "\n".join(out)


def to_json(p, meta):
    return {
        "meta": meta, "total": p["total"], "self": dict(p["self"]), "incl": dict(p["incl"]), "dso": dict(p["dso"]),
    }


def cmd_report(a):
    meta = read_kv(os.path.join(a.run, "meta.txt"))
    p = build_profile(a.run, a.moddir)
    text = make_report(a.run, p, meta, a.top)
    print(text)
    with open(os.path.join(a.run, "report.txt"), "w") as fh:
        fh.write(text + "\n")
    with open(os.path.join(a.run, "folded.txt"), "w") as fh:
        for stack, c in p["folded"].most_common():
            fh.write("%s %d\n" % (stack, c))
    with open(os.path.join(a.run, "profile.json"), "w") as fh:
        json.dump(to_json(p, meta), fh)
    print("\nwritten: report.txt folded.txt profile.json")


def cmd_modules(a):
    """Paths of the guest modules that guest-code samples fall into, as paths inside the target's root."""
    need = collections.Counter()
    resolvers = {}
    for _comm, pid, _tid, _cpu, frames in parse_samples(os.path.join(a.run, "samples.txt")):
        for ip, sym, _o, _d in frames:
            blk = X86BLOCK.match(sym)
            if not blk:
                continue
            if pid not in resolvers:
                f = os.path.join(a.run, "maps.%d" % pid)
                root = read_kv(os.path.join(a.run, "meta.txt")).get("root", "/")
                resolvers[pid] = prof_x86.Resolver(open(f, errors="replace").read(), root if root != "/" else "", None) if os.path.isfile(f) else None
            r = resolvers[pid]
            if r is not None:
                path = r.guest_path(int(blk.group(1), 16))
                if path:
                    need[r.relpath(path)] += 1
    for path, _n in need.most_common():
        print(path)


def load_profile(run, moddir):
    f = os.path.join(run, "profile.json")
    if not os.path.isfile(f):
        meta = read_kv(os.path.join(run, "meta.txt"))
        p = build_profile(run, moddir)
        with open(f, "w") as fh:
            json.dump(to_json(p, meta), fh)
    return json.load(open(f))


def cmd_diff(a):
    pa, pb = load_profile(a.a, a.moddir), load_profile(a.b, a.moddir)

    def rate(p):
        f, s = int(p["meta"].get("freq", "0") or 0), int(p["meta"].get("secs", "0") or 0)
        return 100.0 / (f * s) if f and s else 0.0

    ra, rb = rate(pa), rate(pb)
    out = ["A %s (%s, %s samples)  B %s (%s, %s samples)" % (a.a, pa["meta"].get("date", ""), pa["total"], a.b, pb["meta"].get("date", ""), pb["total"]),
           "load is in % of one core (samples / (rate x seconds)); the change is B minus A"]
    for title, key in (("function (self)", "self"), ("function (inclusive)", "incl"), ("module", "dso")):
        names = set(pa[key]) | set(pb[key])
        rows = []
        for n in names:
            la, lb = pa[key].get(n, 0) * ra, pb[key].get(n, 0) * rb
            rows.append((lb - la, la, lb, n))
        rows.sort(key=lambda r: -abs(r[0]))
        if key == "incl" and not any(r[3] for r in rows):
            continue
        out.append("\n== %s" % title)
        out.append(table([("%+7.2f" % d, "%6.2f" % la, "%6.2f" % lb, n) for d, la, lb, n in rows[:a.top]], ("change", "A", "B", "<name")))
    ta, tb = pa["total"] * ra, pb["total"] * rb
    out.append("\ntotal sampled load  A %.2f%%  B %.2f%%  change %+.2f" % (ta, tb, tb - ta))
    print("\n".join(out))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("report")
    r.add_argument("run")
    r.add_argument("--top", type=int, default=25)
    r.add_argument("--moddir")
    m = sub.add_parser("modules")
    m.add_argument("run")
    d = sub.add_parser("diff")
    d.add_argument("a")
    d.add_argument("b")
    d.add_argument("--top", type=int, default=25)
    d.add_argument("--moddir")
    a = ap.parse_args()
    {"report": cmd_report, "modules": cmd_modules, "diff": cmd_diff}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
