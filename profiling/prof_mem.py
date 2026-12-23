#!/usr/bin/env python3
"""Growth report for the mem runs of arca-prof.sh: reads mem.tsv (one row per pid and sample) and the fd-kind lists.

  prof_mem.py report <run dir>

For each pid and metric a least-squares line is fitted over time. A metric counts as growing when the line rises by
at least the metric's floor over the run and explains at least half of the variance (R^2), as shrinking for the
mirror case, otherwise steady. The last line is the verdict for the run.
"""
import os
import sys

# metric: (column, unit, floor in the metric's unit for the change over the run)
METRICS = (
    ("vmrss_kb", "kB", 512), ("rssanon_kb", "kB", 512), ("vmdata_kb", "kB", 512),
    ("rssfile_kb", "kB", 2048), ("rssshmem_kb", "kB", 512), ("fds", "", 2), ("threads", "", 2),
)
HEADLINE = ("vmrss_kb", "rssanon_kb", "vmdata_kb", "fds", "threads")
MIN_SAMPLES = 5
R2_MIN = 0.5


def fit(ts, ys):
    """(slope per second, R^2) of the least-squares line."""
    n = len(ts)
    mt, my = sum(ts) / n, sum(ys) / n
    sxx = sum((t - mt) ** 2 for t in ts)
    syy = sum((y - my) ** 2 for y in ys)
    if sxx == 0 or syy == 0:
        return 0.0, 0.0
    sxy = sum((t - mt) * (y - my) for t, y in zip(ts, ys))
    return sxy / sxx, (sxy * sxy) / (sxx * syy)


def read_rows(path):
    rows = {}
    with open(path) as fh:
        head = fh.readline().split()
        for line in fh:
            w = line.split()
            if len(w) != len(head):
                continue
            r = dict(zip(head, (int(x) for x in w)))
            rows.setdefault(r["pid"], []).append(r)
    return rows


def read_kv(path):
    out = {}
    if os.path.isfile(path):
        for line in open(path, errors="replace"):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                out[k] = v
    return out


def kinds(path):
    out = {}
    if os.path.isfile(path):
        for line in open(path):
            w = line.split(None, 1)
            if len(w) == 2:
                out[w[1].strip()] = int(w[0])
    return out


def analyse(rows):
    """Per metric: (first, last, slope per minute, change over the run, verdict)."""
    ts = [(r["t_cs"] - rows[0]["t_cs"]) / 100.0 for r in rows]
    span = ts[-1] - ts[0]
    res = {}
    for col, unit, floor in METRICS:
        ys = [r[col] for r in rows]
        slope, r2 = fit(ts, ys)
        change = slope * span
        verdict = "steady"
        if r2 >= R2_MIN and change >= floor:
            verdict = "growing"
        elif r2 >= R2_MIN and -change >= floor:
            verdict = "shrinking"
        res[col] = (ys[0], ys[-1], slope * 60.0, change, verdict, r2)
    return res, span


def report(run):
    meta = read_kv(os.path.join(run, "meta.txt"))
    rows = read_rows(os.path.join(run, "mem.tsv"))
    names = {}
    pf = os.path.join(run, "pids.txt")
    if os.path.isfile(pf):
        for line in open(pf, errors="replace"):
            w = line.rstrip("\n").split(" ", 1)
            names[int(w[0])] = w[1].strip() if len(w) > 1 else ""
    out = ["run     %s  (%s, kernel %s), %s s every %s s" % (meta.get("tag", ""), meta.get("date", ""), meta.get("kernel", ""),
                                                          meta.get("secs", "?"), meta.get("interval", "?"))]
    events = os.path.join(run, "events.txt")
    if os.path.isfile(events):
        out.append("events  " + open(events).read().strip().replace("\n", ", "))
    growing = []
    for pid in sorted(rows):
        r = rows[pid]
        out.append("\n== pid %d  %s" % (pid, names.get(pid, "")))
        if len(r) < MIN_SAMPLES:
            out.append("   only %d samples (need %d): no trend" % (len(r), MIN_SAMPLES))
            continue
        res, span = analyse(r)
        out.append("   %d samples over %.0f s" % (len(r), span))
        out.append("   %-12s %10s %10s %12s %10s  %s" % ("metric", "first", "last", "per minute", "R^2", "trend"))
        for col, unit, _f in METRICS:
            first, last, per_min, change, verdict, r2 = res[col]
            out.append("   %-12s %10d %10d %+12.1f %10.2f  %s" % (col, first, last, per_min, r2, verdict))
            if verdict == "growing" and col in HEADLINE:
                growing.append("pid %d %s %+.1f%s/min" % (pid, col, per_min, " kB" if unit else ""))
        a, b = kinds(os.path.join(run, "fdkinds.%d.0" % pid)), kinds(os.path.join(run, "fdkinds.%d.1" % pid))
        delta = [(k, a.get(k, 0), b.get(k, 0)) for k in sorted(set(a) | set(b)) if a.get(k, 0) != b.get(k, 0)]
        if delta:
            out.append("   descriptors that changed: " + ", ".join("%s %d -> %d" % d for d in delta))
        if span < 30:
            out.append("   note: a window under 30 s says little about a slow trend")
    out.append("")
    out.append("VERDICT %s" % ("GROWING: " + "; ".join(growing) if growing else "STEADY: no headline metric trends up (rss, anon, data, fds, threads)"))
    return "\n".join(out)


def main():
    if len(sys.argv) != 3 or sys.argv[1] != "report":
        print(__doc__)
        return 2
    text = report(sys.argv[2])
    print(text)
    with open(os.path.join(sys.argv[2], "report.txt"), "w") as fh:
        fh.write(text + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
