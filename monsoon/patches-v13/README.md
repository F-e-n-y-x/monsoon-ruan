# Monsoon v13: Bluetooth call audio

Installed on 2026-12-27. Calls through Bluetooth headphones confirmed on the tablet. The test list below is the plan written before that.

Adds the SLIMbus codec between the audio DSP and the WCN6750, so the sound card gets
`SLIM-DEV1-RX-7`, `SLIM-DEV1-TX-7` and `SLIM-DEV1-TX-8` (appended as PCM 31-33, 0-30 unchanged).

## Why
On v12 the vendor audio library (libar-pal.so) asks for the mixer control `SLIM-DEV1-RX-7 metadata`.
It does not exist. At libar-pal.so+0x235604 it logs "invalid mixer control" (line 522) and the next
instruction is `abort()`: that is the audio HAL crash at call start. The later voice opens fail with -22.
AGM makes those controls from the names in /proc/asound/pcm.

## Source and licence
- `techpack/bt/slimbus/`: Qualcomm bt-kernel, GPL-2.0-only, headers kept. From
  https://github.com/LineageOS/android_kernel_qcom_sm8450-modules, branch lineage-23.2-6.6,
  commit c30ff2095a80a44b55995f4d3ef3fdd3b957f6e8, qcom/opensource/bt-kernel/slimbus.
  btpower.c in our tree is identical to the one in that commit.
- Device tree nodes: stock vendor_boot (ngd@1 / btfmslim-driver) and stock dtbo entry 38 "RUAN" (qcom,wcn-btfm = <1>).

## Patches (apply with -p1 on the v12 tree, in order)
1. `0001` codec driver, Kconfig option `CONFIG_BTFM_SLIM`, Kbuild. Changes against Qualcomm's version:
   - The codec component belongs to a platform device that always exists, not to the SLIMbus device.
     The sound card therefore never waits for SLIMbus, the ADSP or the chip. Without them only opening a
     Bluetooth PCM fails (-ENODEV or the bus error).
   - No /dev/btfmslim and no link to btpower except reading the chip version (0x40140110 here = "Moselle",
     SLIMbus product code 0x222, as in the stock bt_fm_slim.ko).
   - A failed start is not remembered as "enabled"; a second prepare closes the old stream first;
     an ADSP restart forces a new address query.
2. `0002` SLIMbus core: failed transfers gave back neither their transaction ID nor their runtime-PM
   reference, which could keep the bus awake; work items are set up before the callbacks that queue them.
3. `0003` device tree: ngd child, Bluetooth slave, `qcom,wcn-btfm`.

Config: v12 `.config` plus `CONFIG_BTFM_SLIM=y`, `CONFIG_LOCALVERSION="-Monsoon-v13-bt"`.
Build: `monsoon/kb-bt-v13.sh Image ruan/ruan.dtb`.
Image and ruan.dtb belong together: install both.

## Tests after an approved install
1. Boot; `uname -r`; speaker, microphone, wired/USB sound as before.
2. `/proc/asound/pcm`: 0-30 as before, 31-33 = SLIM-DEV1-RX-7, TX-7, TX-8.
3. `/sys/bus/slimbus/devices` not empty; dmesg has "Bluetooth SLIMbus device ready", no
   "capability exchange timed-out".
4. Bluetooth music before a call.
5. Call on the headset: sound, microphone, no new audio HAL tombstone, dmesg "chip 40140110 laddr ...: 0".
   mSBC (16 kHz) first, then a plain 8 kHz headset and a super-wideband (LC3/aptX, 96 kHz port) one if available.
6. Bluetooth music and speaker after the call.
7. Headset off, and Bluetooth off, during a call: sound moves to the tablet, nothing hangs.
8. Call with Bluetooth off / headset never connected: as before.
9. Idle: `/sys/devices/platform/soc/3340000.slim/*/power/runtime_status` is "suspended" a second after
   the call; compare suspend counts and overnight drain with v12.

## Undo
Flash the v12 boot set again. In a build: `CONFIG_BTFM_SLIM=n` removes the PCMs; also drop 0003 to stop the
SLIMbus controller from starting.
