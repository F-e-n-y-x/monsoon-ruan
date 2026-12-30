#!/usr/bin/env bash
# Flash a test kernel to slot a, watch it, and put the original boot files back once FASTBOOT shows up after a failure.
# Usage: try_kernel.sh <dir with boot66.img vendor_boot66.img> <dir with original boot_a.img vendor_boot_a.img> <log dir>
set -uo pipefail
export PATH=/DATA/blue/toolchains/android-sdk/platform-tools:$PATH
: "${ANDROID_SERIAL:?set it to the tablet, a phone may be connected too}"
F=$1 B=$2 O=$3; mkdir -p "$O"
log(){ echo "$(date +%T) $*" | tee -a "$O/timeline.txt"; }
up(){ timeout 5 adb shell 'getprop sys.boot_completed; uname -r' </dev/null 2>/dev/null | tr -d '\r' | paste -sd' '; }
fb(){ timeout 5 fastboot getvar product 2>&1 | grep -q 'product: ruan'; }
# USB drops briefly while Android settles, so repeat until at least $2 bytes arrived.
pull(){ local n; for n in 1 2 3 4; do timeout 60 adb exec-out "su -c '$3'" </dev/null > "$1" 2>/dev/null; [[ $(stat -c %s "$1") -ge $2 ]] && return 0; sleep 4; done; log "INCOMPLETE: $1"; return 1; }
# Holding the keys too long restarts the bootloader once more: only write after 6 steady seconds.
steady(){ local n; for n in 1 2 3; do fb || return 1; sleep 2; done; fb; }
restore(){ local n; for n in $(seq 1 60); do steady && write "$B/vendor_boot_a.img" "$B/boot_a.img" && return 0; log "restore attempt $n failed, trying again"; sleep 3; done; return 1; }
write(){ timeout 90 fastboot flash vendor_boot_a "$1" 2>&1 | grep -q "^Writing.*OKAY" && timeout 90 fastboot flash boot_a "$2" 2>&1 | grep -q "^Writing.*OKAY"; }
(cd "$B/.." && sha256sum -c SHA256SUMS 2>/dev/null | grep -cE '/(vendor_)?boot_a.img: OK') | grep -qx 2 || { log "STOP: backup not intact"; exit 1; }
[[ $(up) == "1 "* ]] && adb reboot bootloader </dev/null
for i in $(seq 1 30); do fb && break; sleep 2; done; fb || { log "STOP: no bootloader"; exit 1; }
write "$F/vendor_boot66.img" "$F/boot66.img" && log "test kernel written" || log "WRITE FAILED"
timeout 10 fastboot reboot >/dev/null 2>&1; sleep 8; last=
for i in $(seq 1 1200); do
  u=$(lsusb | grep -oE '18d1:[0-9a-f]+|2717:[0-9a-f]+|05c6:[0-9a-f]+' | paste -sd,); [[ $u != "$last" ]] && { log "usb: ${u:-none}"; last=$u; }
  s=$(up); [[ $s == "1 "* ]] && { log "STARTED: $s"; exit 0; }
  if fb; then
    log "bootloader: restoring the original files"
    restore || { log "RESTORE FAILED, tablet left in the bootloader"; exit 4; }
    log "restored"; timeout 10 fastboot reboot >/dev/null 2>&1
    for j in $(seq 1 60); do s=$(up); [[ $s == "1 "* ]] && break; sleep 3; done; log "after restore: $s"
    for p in boot vendor_boot; do pull "$O/$p.sha" 64 "sha256sum /dev/block/by-name/${p}_a"; [[ $(cut -c1-64 "$O/$p.sha") == $(sha256sum "$B/${p}_a.img" | cut -c1-64) ]] && log "$p matches backup" || log "$p DIFFERS from backup"; done
    pull "$O/rawdump-128m.img" 134217728 "dd if=/dev/block/by-name/rawdump bs=1M count=128 2>/dev/null"
    pull "$O/logfs.img" 8388608 "cat /dev/block/by-name/logfs"; pull "$O/pstore.tar" 512 "cd /sys/fs/pstore && tar c ."
    uv run -q python -I /DATA/tower/ruan-k66/oneui-166/ruan/minidump_kmsg.py "$O/rawdump-128m.img" > "$O/kmsg.txt" 2>&1; log "kernel log: $(wc -l < "$O/kmsg.txt") lines"; exit 2
  fi; sleep 1
done
log "gave up waiting"; exit 3
