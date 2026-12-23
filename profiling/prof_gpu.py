#!/usr/bin/env python3
"""V3D busy report from the raw files `arca-prof-unit.sh gpu` collects.

    prof_gpu.py report <run-dir>

Inputs in the run directory: gpu_stats.txt (kernel counters per queue, sampled every interval), fdinfo.0 / fdinfo.1
(per-client engine time before and after), trace.txt (v3d trace events, optional), meta.txt, sys.txt.
Output: report.txt (also printed).
"""
import collections
import os
import re
import sys

QUEUES = ("bin", "render", "tfu", "csd", "cache_clean", "cpu")
SHADES = " .:-=+*#%@"
MAX_COLS = 100


def read_kv(path):
    out = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if "=" in line:
                    k, v = line.rstrip("\n").split("=", 1)
                    out[k] = v
    return out


def parse_stats(path):
    """-> list of (index, {queue: (timestamp_ns, jobs, runtime_ns)})."""
    samples = []
    cur = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("-- "):
                cur = {}
                samples.append((int(line[3:]), cur))
                continue
            p = line.split("\t")
            if cur is not None and len(p) == 4 and p[0] != "queue":
                cur[p[0]] = (int(p[1]), int(p[2]), int(p[3]))
    return [s for s in samples if s[1]]


def shade(pct):
    i = int(round(max(0.0, min(100.0, pct)) / 100.0 * (len(SHADES) - 1)))
    return SHADES[i]


def timeline(values):
    """One shade per value; long series are averaged into at most MAX_COLS columns."""
    if not values:
        return "", 1
    group = (len(values) + MAX_COLS - 1) // MAX_COLS
    cols = []
    for i in range(0, len(values), group):
        chunk = values[i:i + group]
        cols.append(shade(sum(chunk) / len(chunk)))
    return "".join(cols), group


def parse_fdinfo(path):
    """-> {(pid, client_id): {comm, fd, engines{name: ns}, mem_kib}}; one fd per client (the lowest)."""
    out = {}
    if not os.path.exists(path):
        return out
    cur = None

    def flush():
        if cur is not None and cur["client"] is not None:
            key = (cur["pid"], cur["client"])
            if key not in out or cur["fd"] < out[key]["fd"]:
                out[key] = cur

    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            m = re.match(r"== pid (\d+) (\S*) fd (\d+)", line)
            if m:
                flush()
                cur = {"pid": int(m.group(1)), "comm": m.group(2), "fd": int(m.group(3)), "engines": {},
                       "mem_kib": 0, "client": None}
                continue
            if cur is None or ":" not in line:
                continue
            k, v = line.split(":", 1)
            v = v.strip()
            if k == "drm-client-id":
                cur["client"] = int(v)
            elif k.startswith("drm-engine-"):
                cur["engines"][k[len("drm-engine-"):]] = int(v.split()[0])
            elif k == "drm-total-memory":
                cur["mem_kib"] = int(v.split()[0])
    flush()
    return out


TRACE_RE = re.compile(r"^\s*(.+)-(\d+)\s+\[(\d+)\]\s+\S+\s+(\d+\.\d+): (\w+): (.*)$")


def parse_trace(path):
    """-> (jobs{queue: [(start_s, end_s|None, seqno)]}, ioctls{(comm, pid): n}, waits[s], resets, events)."""
    start = collections.defaultdict(dict)
    done = collections.defaultdict(list)
    open_ends = collections.defaultdict(list)
    ioctls = collections.Counter()
    pending_ioctl = collections.defaultdict(list)
    waits = []
    resets = 0
    events = 0
    seq_start = {"v3d_submit_tfu": "tfu", "v3d_submit_csd": "csd"}
    seq_end = {"v3d_bcl_irq": "bin", "v3d_rcl_irq": "render", "v3d_tfu_irq": "tfu", "v3d_csd_irq": "csd"}
    order = {"cache_clean": [], "cpu": []}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = TRACE_RE.match(line)
            if not m:
                continue
            events += 1
            comm, pid, _cpu, ts, ev, rest = m.groups()
            ts = float(ts)
            if ev == "v3d_submit_cl":
                mm = re.match(r"dev=\d+, (BCL|RCL), seqno=(\d+), (0x\w+\.\.0x\w+)", rest)
                if mm:
                    q = "bin" if mm.group(1) == "BCL" else "render"
                    start[q][int(mm.group(2))] = ts
                    if q == "render" and pending_ioctl[mm.group(3)]:
                        waits.append(ts - pending_ioctl[mm.group(3)].pop(0))
            elif ev in seq_start:
                mm = re.search(r"seqno=(\d+)", rest)
                if mm:
                    start[seq_start[ev]][int(mm.group(1))] = ts
            elif ev in seq_end:
                mm = re.search(r"seqno=(\d+)", rest)
                q = seq_end[ev]
                if mm:
                    s = start[q].pop(int(mm.group(1)), None)
                    if s is None:
                        open_ends[q].append(ts)
                    else:
                        done[q].append((s, ts))
            elif ev.endswith("_ioctl"):
                ioctls[(comm.strip(), int(pid), ev[len("v3d_submit_"):-len("_ioctl")])] += 1
                mm = re.search(r"RCL (0x\w+\.\.0x\w+)", rest)
                if mm:
                    pending_ioctl[mm.group(1)].append(ts)
            elif ev in ("v3d_cache_clean_begin", "v3d_cpu_job_begin"):
                q = "cache_clean" if "cache" in ev else "cpu"
                order[q].append(ts)
            elif ev in ("v3d_cache_clean_end", "v3d_cpu_job_end"):
                q = "cache_clean" if "cache" in ev else "cpu"
                if order[q]:
                    done[q].append((order[q].pop(0), ts))
            elif ev == "v3d_reset_begin":
                resets += 1
    return done, start, open_ends, ioctls, waits, resets, events


def busy_in(intervals, a, b):
    t = 0.0
    for s, e in intervals:
        lo, hi = max(s, a), min(e, b)
        if hi > lo:
            t += hi - lo
    return t


def report(run):
    meta = read_kv(os.path.join(run, "meta.txt"))
    samples = parse_stats(os.path.join(run, "gpu_stats.txt"))
    out = []
    w = out.append
    if len(samples) < 2:
        print("gpu_stats.txt holds fewer than two samples", file=sys.stderr)
        return 1
    t_first = next(iter(samples[0][1].values()))[0]
    t_last = next(iter(samples[-1][1].values()))[0]
    span = (t_last - t_first) / 1e9
    w("gpu profile %s" % os.path.basename(os.path.abspath(run)))
    w("kernel %s, %d samples over %.2f s (requested %s s, interval %s s), trace %s" % (
        meta.get("kernel", "?"), len(samples), span, meta.get("secs", "?"), meta.get("interval", "?"),
        "on" if meta.get("trace") == "1" else "off"))
    sysf = os.path.join(run, "sys.txt")
    if os.path.exists(sysf):
        with open(sysf, encoding="utf-8", errors="replace") as f:
            for line in f:
                w("  " + line.rstrip())
    w("")

    queues = [q for q in QUEUES if q in samples[0][1] and q in samples[-1][1]]
    series = {}
    totals = {}
    for q in queues:
        vals = []
        for (_, a), (_, b) in zip(samples, samples[1:]):
            dt = b[q][0] - a[q][0]
            vals.append(100.0 * (b[q][2] - a[q][2]) / dt if dt > 0 else 0.0)
        series[q] = vals
        a, b = samples[0][1][q], samples[-1][1][q]
        totals[q] = (100.0 * (b[2] - a[2]) / (b[0] - a[0]), b[1] - a[1], (b[2] - a[2]) / 1e6)

    w("busy per queue (runtime delta / elapsed, from the kernel counters)")
    w("  %-12s %7s %8s %9s %13s" % ("queue", "busy %", "jobs", "jobs/s", "ms per job"))
    for q in queues:
        pct, jobs, ms = totals[q]
        w("  %-12s %7.1f %8d %9.1f %13s" % (q, pct, jobs, jobs / span, "%.2f" % (ms / jobs) if jobs else "-"))
    top = max(queues, key=lambda q: totals[q][0])
    w("")
    w("timeline per interval (%s = 0 .. 100 %% busy; one column per sample interval)" % repr(SHADES))
    for q in queues:
        if totals[q][1] == 0:
            continue
        line, group = timeline(series[q])
        w("  %-8s |%s|%s" % (q, line, "" if group == 1 else " (%d intervals per column)" % group))
    if all(totals[q][1] == 0 for q in queues):
        w("  all queues idle")
    w("")

    f0 = parse_fdinfo(os.path.join(run, "fdinfo.0"))
    f1 = parse_fdinfo(os.path.join(run, "fdinfo.1"))
    if f1:
        w("busy by client (fdinfo engine time delta over the window; one entry per client)")
        w("  %-7s %-16s %6s %8s %8s %8s %8s %12s" % ("pid", "comm", "client", "bin %", "render %", "tfu %", "csd %", "memory MiB"))
        rows = []
        for key, c1 in f1.items():
            c0 = f0.get(key)
            eng = {}
            for name in ("bin", "render", "tfu", "csd"):
                before = c0["engines"].get(name, 0) if c0 else 0
                eng[name] = 100.0 * (c1["engines"].get(name, 0) - before) / (t_last - t_first)
            rows.append((sum(eng.values()), key, c1, eng))
        for _, key, c1, eng in sorted(rows, key=lambda r: -r[0]):
            w("  %-7d %-16s %6d %8.1f %8.1f %8.1f %8.1f %12.1f" % (
                key[0], c1["comm"][:16], key[1], eng["bin"], eng["render"], eng["tfu"], eng["csd"], c1["mem_kib"] / 1024.0))
        gone = [k for k in f0 if k not in f1]
        if gone:
            w("  %d client(s) closed during the window are not counted" % len(gone))
        w("")
    else:
        w("no v3d client holds a descriptor open at the end of the window")
        w("")

    trace = os.path.join(run, "trace.txt")
    if meta.get("trace") == "1" and os.path.exists(trace):
        done, still, open_ends, ioctls, waits, resets, events = parse_trace(trace)
        w("v3d trace (%d events)" % events)
        if events == 0:
            w("  no events: no job was submitted in the window")
        else:
            lo, hi = t_first / 1e9, t_last / 1e9
            w("  %-12s %7s %8s %10s %10s %12s" % ("queue", "busy %", "jobs", "mean ms", "max ms", "stats busy %"))
            for q in QUEUES:
                iv = list(done[q])
                iv += [(lo, e) for e in open_ends[q]]
                iv += [(s, hi) for s in still[q].values()]
                if not iv:
                    continue
                busy = busy_in(iv, lo, hi)
                lens = [e - s for s, e in iv]
                w("  %-12s %7.1f %8d %10.2f %10.2f %12.1f" % (
                    q, 100.0 * busy / (hi - lo), len(iv), 1000.0 * sum(lens) / len(lens), 1000.0 * max(lens),
                    totals[q][0] if q in totals else 0.0))
            if waits:
                w("  render submit-to-start wait: mean %.3f ms, max %.3f ms (%d jobs)" % (
                    1000.0 * sum(waits) / len(waits), 1000.0 * max(waits), len(waits)))
            by_proc = collections.Counter()
            names = {}
            for (comm, pid, kind), n in ioctls.items():
                by_proc[(pid, kind)] += n
                if comm != "<...>":
                    names[pid] = comm
            for (pid, kind), n in by_proc.most_common(8):
                w("  submitter %s-%d: %d %s submits (%.1f/s)" % (names.get(pid, "?"), pid, n, kind, n / span))
            w("  gpu resets in the window: %d" % resets)
            # A fine timeline from the trace: busy fraction of the busiest queue per bucket.
            bucket = max(0.05, span / MAX_COLS)
            nb = int(span / bucket) + 1
            for q in ("render", "bin"):
                iv = list(done[q]) + [(lo, e) for e in open_ends[q]] + [(s, hi) for s in still[q].values()]
                if not iv:
                    continue
                vals = [100.0 * busy_in(iv, lo + i * bucket, lo + (i + 1) * bucket) / bucket for i in range(nb)]
                w("  %-8s |%s| (%.0f ms per column)" % (q, "".join(shade(v) for v in vals), bucket * 1000))
        w("")

    w("RESULT: busiest queue %s at %.1f %% over %.1f s (%d jobs)" % (top, totals[top][0], span, totals[top][1])
      if totals[top][1] else "RESULT: v3d idle over %.1f s (no job on any queue)" % span)
    text = "\n".join(out) + "\n"
    with open(os.path.join(run, "report.txt"), "w", encoding="utf-8") as f:
        f.write(text)
    sys.stdout.write(text)
    return 0


def main(argv):
    if len(argv) == 3 and argv[1] == "report":
        return report(argv[2])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
