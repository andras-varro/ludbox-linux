# Ludbox kernel-slot boot script (Pi 3, 32-bit U-Boot).
# p1 files: slot (slot=a), try (Linux: slot=b), tried (U-Boot), zImage-<s>, dtb-<s>/<fdtfile>, args-<s> (optional, one line extra=<bootargs>).
# Scratch address for small text files and the marker for the booted slot (u4slot=<s>) in /proc/cmdline.
setenv u4tmp ${ramdisk_addr_r}
setenv u4wdt none

# Firmware command line (cmdline.txt + firmware args) lives in the firmware DTB at ${fdt_addr}.
fdt addr ${fdt_addr}
fdt get value fwargs /chosen bootargs
# The firmware also adds /system (board revision and serial: /proc/cpuinfo); carry them into the slot DTB.
# Copy as byte streams (fdt get value mangles raw cells).
setenv bsrev
fdt get addr pa /system linux,revision
for i in 0 1 2 3; do setexpr pb ${pa} + ${i}; setexpr.b pv *${pb}; setenv bsrev "${bsrev} ${pv}"; done
setenv bsser
fdt get addr pa /system linux,serial
for i in 0 1 2 3 4 5 6 7; do setexpr pb ${pa} + ${i}; setexpr.b pv *${pb}; setenv bsser "${bsser} ${pv}"; done

# Boot slot ${1}: kernel zImage-${1}, DTB dtb-${1}/${fdtfile}, bootargs = firmware args + optional args-${1} + marker + ${2}.
# Returns only if loading or booting failed.
setenv u4sys 'fdt mknode / system; fdt set /system linux,revision [${bsrev}]; fdt set /system linux,serial [${bsser}]'
# A truncated zImage still passes bootz (magic only) and then hangs in the decompressor: compare the size with the end offset in the zImage header (0x2c).
setenv u4kchk 'setexpr kp ${kernel_addr_r} + 0x2c; setexpr.l kend *${kp}; test 0x${filesize} -ge 0x${kend}'
setenv u4boot 'setenv s ${u4s}; setenv extra; if fatload mmc 0:1 ${u4tmp} args-${s}; then env import -t ${u4tmp} ${filesize} extra; fi; fatload mmc 0:1 ${kernel_addr_r} zImage-${s} && run u4kchk && fatload mmc 0:1 ${fdt_addr_r} dtb-${s}/${fdtfile} && fdt addr ${fdt_addr_r} && fdt resize 4096 && run u4sys && fdt set /chosen bootargs "${fwargs} ${extra} u4slot=${s} u4wdt=${u4wdt} ${u4opt}" && bootz ${kernel_addr_r} - ${fdt_addr_r}'

# 1. No slot file: boot exactly as before (zImage + firmware DTB).
if fatload mmc 0:1 ${u4tmp} slot; then
  setenv slot
  env import -t ${u4tmp} ${filesize} slot
  setenv committed ${slot}
  setenv u4opt ""
  setenv u4s ${committed}

  # 3. try present and tried absent: one trial boot of the candidate under the watchdog.
  if fatload mmc 0:1 ${u4tmp} try; then
    setenv slot
    env import -t ${u4tmp} ${filesize} slot
    setenv cand ${slot}
    if fatsize mmc 0:1 tried; then
      echo u4: tried present, trial already used
    else
      if test -n "${cand}" && test "${cand}" != "${committed}"; then
        setenv u4tmp2 ${loadaddr}
        mw.b ${u4tmp2} 0x31 1
        fatwrite mmc 0:1 ${u4tmp2} tried 1
        if wdt dev watchdog@7e100000; then
          if wdt start 60000; then setenv u4wdt ok; else setenv u4wdt startfail; fi
        else
          setenv u4wdt nodev
        fi
        setenv u4opt "panic=10 watchdog.open_timeout=60"
        setenv u4s ${cand}
        run u4boot
        echo u4: candidate ${cand} failed, falling back to ${committed}
        setenv u4opt ""
        setenv u4s ${committed}
      fi
    fi
  fi
  # 2./4. Committed slot (also the fallback in the same boot).
  run u4boot
  echo u4: committed slot ${committed} failed, using firmware DTB with zImage
fi

# No slot file (or everything above failed): as today.
setenv bootargs "${fwargs} u4uboot=1"
fatload mmc 0:1 ${kernel_addr_r} zImage
bootz ${kernel_addr_r} - ${fdt_addr}
