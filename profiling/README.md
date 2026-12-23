# profiling

A profiler for the Pi 4 unit, driven from the PC. It covers native apps and Windows programs that run under Wine and box86 in the Wine Cellar chroot. Three questions, three modes:

- `cpu` / `wine`: where the CPU time goes (sampling with call stacks).
- `gpu`: how busy the V3D queues are, and which process keeps them busy.
- `mem`: whether a process grows (memory, file descriptors, threads).

Everything is read-only for the unit. The unit keeps `/tmp/arca-prof/<tag>` while a run is in flight (removed afterwards) and one lasting file, the perf binary at `/home/root/data/arca-prof/perf`. `arca-app` is never stopped, the unit is never rebooted, tracing settings that were changed are put back.

## Files

| File | Runs on | Purpose |
|---|---|---|
| `build-perf.sh` | PC (WSL, Docker running) | Builds a static armhf `perf` from the kernel tree the unit runs and prints `file` of it. |
| `arca-prof.sh` | PC | The front end: `install`, `cpu`, `wine`, `gpu`, `mem`, `report`, `diff`. |
| `arca-prof-unit.sh` | unit (BusyBox sh) | Collects raw data, calculates nothing. The front end copies it to the unit on every run. |
| `prof_cpu.py` | PC | Turns `perf script` text into the cpu report, `folded.txt` and the diff. |
| `prof_x86.py` | PC | Resolves guest (x86) addresses to `module!function` for Wine runs. |
| `prof_gpu.py`, `prof_mem.py` | PC | The gpu and mem reports. |
| `selftest.sh` | PC | Checks the report side against generated runs with known answers; no unit needed. |
| `testload.c` | unit | Small load generator for checking the tool itself (cpu, growing, steady, GLES offscreen). Build it as a static armhf binary for the host, or as a dynamic one for the chroot. |

The PC side needs `bash`, `ssh` and Python 3 (native, or `wsl.exe -e python3`). The unit side needs only what BusyBox provides.

## Setup

```sh
profiling/build-perf.sh                 # in WSL; result in ~/arca-prof-build/out/perf
profiling/arca-prof.sh <ip> install     # copies it to the unit once, md5 checked, prints `perf --version`
```

`build-perf.sh` reads the pinned kernel commit from `kernel/rpi4/build-image.sh`, so perf matches the unit's kernel. It uses an extracted tree when one exists (`--tree`, `$ARCA_LINUX_TREE`) and fetches the archive otherwise (hash from `kernel/rpi4/linux.hash`). The build directory is outside the repository.

Environment variables: `ARCA_SSH` (ssh command with options, default `ssh`), `ARCA_PROF_RUNS` (where runs land, default `$HOME/arca-prof`, outside the repository), `ARCA_PERF_BIN` (perf binary to install; else the WSL build output), `ARCA_PROF_PERF` (unit-side path of the cached perf).

## Usage

```sh
arca-prof.sh <ip> cpu  --comm app_launcher --secs 15 --graph dwarf
arca-prof.sh <ip> cpu  --pid 1234 --secs 10 --graph fp
arca-prof.sh <ip> cpu  --system --secs 10
arca-prof.sh <ip> wine --name 'Program.exe' --secs 20          # process inside the chroot
arca-prof.sh <ip> gpu  --secs 10 --trace
arca-prof.sh <ip> mem  --pid 1234 --secs 600 --interval 5
arca-prof.sh report <run dir>
arca-prof.sh diff <run A> <run B> [--top N]
```

Targets: `--pid P[,P]`, `--comm NAME` (exact command name), `--name TEXT` (part of the command line), `--system` (cpu only). Common options: `--out DIR` (run directory), `--top N`, `--keep` (leave the unit scratch). Defaults: cpu 10 s at 99 Hz, no call graph; gpu 10 s, 1 s tick; mem 60 s, 2 s tick.

Every run is a directory on the PC with the raw files and `report.txt`. `report` re-renders a run without the unit.

## CPU

`perf record` samples the target (all threads) or the whole system. The unit side saves `perf script` text, `/proc/<pid>/maps`, per-thread tick counts, the cpu clock and temperature before and after, and the kernel and perf versions. `--event auto` records a short probe and uses the hardware `cycles` event when the kernel exposes the PMU, else `cpu-clock`. A target inside a chroot is profiled by a perf copy running in that chroot, so library paths and perf maps resolve the way the process sees them.

`report.txt` sections:

- **top self**: the function the CPU was in when the sample fired.
- **top inclusive**: functions anywhere on the stack. Needs a call graph.
- **by module**: where the leaf frame lives (kernel, libraries, the app, x86 modules).
- **by thread**: pid/tid, comm, share of samples, cpu% of one core from `/proc` ticks, top functions of that thread.
- **by process**: the same per process.

Frame names are `module!function`. A user frame without a symbol is `module+0x<offset>` (offset rounded down to 256 bytes), so a stripped binary still buckets by code region and can be mapped with `addr2line` against an unstripped build of the same source. `kernel!` frames are kernel and module symbols.

Files next to the report: `folded.txt` (one line per distinct stack, `frame;frame;...;leaf count`, root first), `profile.json` (what `diff` compares), `samples.txt` (the `perf script` output), `meta.txt`, `sys.txt`, `maps.<pid>`.

`folded.txt` is the interface to flame graph tools. `flamegraph.pl` from the FlameGraph project reads it directly (`flamegraph.pl folded.txt > cpu.svg`); it is not part of this repository because of its licence. Speedscope also opens the format.

`diff` compares the load of every function in two cpu runs in percent of one core (`samples / (rate x seconds)`, B minus A), so runs with different durations compare. Use the same target, rate and call graph on both sides.

### Frame pointers or DWARF

- **fp** (`--graph fp`): kernel stacks are fine. User stacks on 32-bit ARM are not usable: compilers do not keep a frame pointer, so the chain is the leaf and garbage, and the inclusive table has no real callers.
- **dwarf** (`--graph dwarf[:BYTES]`, default 8192 bytes of stack per sample): full user stacks for native code, merged with the kernel stack, but only where the binary carries `.debug_frame` (a `-g` build that is not stripped). A binary with only `.ARM.exidx` tables (`-funwind-tables`) does not unwind, because the unwinder reads `.debug_frame` and `.eh_frame`. Stripped binaries give the leaf only. Data volume is large (up to the stack size per sample), so keep runs short.
- **box86**: JIT code has no unwind information, so a chain ends at the first dynarec frame whichever mode is used. The practical method is a flat profile of the JIT blocks with the perf map, see below. Use `--graph none` or `fp` there; `dwarf` adds only the host-side frames of box86 itself. This follows from the structure of the JIT code and has not been measured on a live Wine run.
- Shipped apps are stripped. To get names for them, profile a `-g` build of the same source (the app build is not changed by this tool).

### Wine mode

`wine` is `cpu` for a process inside `/home/root/winlab/root`. Start the program with `BOX86_PERFMAP=1` in its environment: box86 then appends every compiled block to `/tmp/perf-<pid>.map` in the chroot, and perf names such frames `x86_<address>_<size>`. The front end copies `/proc/<pid>/maps`, finds the guest modules (PE files and ELF libraries) in the chroot and fetches them into `<run>/mods`. `prof_x86.py` then resolves each block start to the module and function: PE symbols come from the COFF symbol table and the export table, ELF symbols from `.symtab` and `.dynsym`. A module without symbols shows as `module+0x<offset>`. The report prints how many guest frames mapped to a module; a low share means the program was started without the perf map or the modules were not found (`--moddir DIR` points at a local copy).

`prof_x86.py --maps FILE --root DIR --moddir DIR <hexaddr>...` resolves single addresses by hand.

## GPU

`gpu` reads `gpu_stats` of the v3d device (queue, timestamp, jobs, cumulative runtime per queue) at the start and end and every tick, and prints busy % = runtime delta / time delta per queue (bin, render, tfu, csd), jobs per second, milliseconds per job and a text timeline. The per-client table comes from the `drm-engine-*` counters in `/proc/<pid>/fdinfo/<fd>` of every process that holds a v3d render node (duplicates of one client id are counted once; clients that open during the window are added at the end). The last line is `RESULT: ...`, either the busiest queue or `v3d idle`.

`--trace` additionally records the v3d tracepoints in a private tracefs instance (`instances/arca-prof-<tag>`, monotonic clock). tracefs is mounted only if it is not mounted already. The report then adds per-queue busy time from job start to interrupt, the submit-to-start wait of the render queue, the submitting processes, resets and a 50 ms timeline, and a cross-check column against the `gpu_stats` figure. The instance is removed afterwards; global trace events and `tracing_on` are not touched.

Cannot see: what the shaders do inside a job, memory bandwidth, the GPU clock, and the time a frame waits for vsync outside of v3d jobs. A queue that is "busy" is a queue with a job in flight, not an arithmetic-unit load. The mode needs the v3d driver; it stops with a message otherwise, and `--trace` needs the v3d trace events of the KMS kernel.

## Memory

`mem` samples `/proc/<pid>/status` (`VmRSS`, `VmData`, `RssAnon`, `RssFile`, `RssShmem`), the fd count (with the fd kinds at start and end) and the thread count every tick. For each metric it fits a least-squares line and reports first, last, growth per minute, R^2 and a trend word. A metric counts as growing when R^2 is at least 0.5, the slope exceeds a per-metric floor (512 kB/min for the kB metrics, 2048 for `RssFile`, 2 per minute for fds and threads) and there are at least five samples. The last line is `VERDICT GROWING: <metrics>` or `VERDICT STEADY`, judged on RSS, anon, data, fds and threads.

Cannot see: whether growth is a leak or a cache that fills up (run long enough to see it level off; a window under 30 s says little), GPU buffer memory, or which allocation site grows. For that, `cpu` on `memset`/`mmap` callers or an allocation tracer on a `-g` build is the next step.

## Limits that apply to every mode

- The `ondemand` governor changes the clock during a run. `sys.txt` records it before and after; compare runs only at similar clocks, or pin the clock for the comparison.
- Sampling sees on-CPU time only. A thread that sleeps in a syscall, a lock or a vsync wait does not appear except as the kernel frame it blocks in.
- `--system` cannot name symbols in libraries of the chroot (the host perf has no view into it); profile chroot processes with `wine`.
- Sample counts are small for mostly idle processes; the header states the number of samples and the share of the rate they represent.

## Check the tool

`selftest.sh` runs without a unit. It builds runs with known answers (a 60/40 and a 20/80 cpu split and their diff, a half-busy and an idle gpu, a growing and a steady memory series) and checks the report text.

On a unit, `testload` provides the same controls: `testload cpu <s>` against a known hot function, `grow <s> <kb/s>` against `steady <s>` for `mem`, and `gl <s>` for a render-queue load that `gpu` must report as busy while an idle unit reads idle.
