# Monsoon v14: BUILT, NOT PACKED, NOT INSTALLED, NOT TESTED ON THE TABLET

v13 plus five small fixes. Apply with -p1 on the v13 tree, in order.
Config: v13 `.config` plus `CONFIG_QCOM_DYNAMIC_RAMOOPS=y`, `CONFIG_LOCALVERSION="-Monsoon-v14"`.
Build: `/DATA/tower/ruan-k66/bt-v13/kb-bt-v13.sh Image ruan/ruan.dtb` (bt-v13/src -> bt-v13/out, log bt-v13/build-v14.log).
Image and ruan.dtb belong together. The v13 Image, dtb, config and original files are in `bt-v13/v14-base/`.

| Patch | Why | Source | Test after an approved install | Undo |
|---|---|---|---|---|
| 0001 vbat zone | Thermal HAL: "not initialized properly", the zone "vbat" is missing | stock bcl_pmic5.ko (vendor_boot ramdisk), bcl_probe+0x330 | one zone of type `vbat`, temp = battery voltage in mV (3000-4500); `dumpsys thermalservice` lists temperatures; no "not initialized" in logcat | reverse the patch |
| 0002 ramoops | No crash log is kept: no driver, and pmsg took the whole area | stock node ramoops@80D00000 | dmesg "Registered ramoops"; `/dev/pmsg0`; `/proc/consoles` has ramoops; after a normal restart `/sys/fs/pstore/console-ramoops-0` | CONFIG off + reverse the patch |
| 0003 CRTC name | Vendor files open /sys/class/drm/sde-crtc-0 | string in stock msm_drm.ko; vendor paths; genfs rules | `ls /sys/class/drm`; read sde-crtc-0/measured_fps | reverse the patch |
| 0004 CABC names | Command names do not match the panel device tree | stock overlay 38 "RUAN", both n83 panels | picture as before; CABC itself only in a separate test | reverse the patch |
| 0005 sleep statistics | sys_pm_vx did not probe | drv_names_parrot in stock sys_pm_vx.ko | `c320000.sys-pm-vx` has a driver | reverse the patch |

## Notes
- 0001: once it starts, the HAL writes trip_point_1 (value and hysteresis) of its sensors: CPU and GPU 95 C, NSP 95 C, xo-therm 55 C,
  socd 90. Those are the "thermal-hal" trips of the device tree, without a cooling device. The emergency trips are others.
  Android then gets real thermal states (skin severe from 55 C, shutdown from 95 C; CPU shutdown from 115 C), as on stock.
- 0002: Android sets the console log level to 4, so console-ramoops holds only errors after boot. The panic record holds the full log.
- 0004: CABC can be switched on by DISP_FEATURE_CABC only: the ioctl of the disp_feature node, or
  /sys/class/mi_display/disp-DSI-0/disp_param (owner system). The second path exists today, without /dev/mi_display.
- 0005: the AOSS table is empty on purpose: the stock module has no names for that mode.

## Left out: CPU0 emergency pause (`not-applied/cpu0-emergency-pause.patch`)
Correct against stock, but without effect: `halt_cpus()` (kernel/sched/walt/walt_halt.c) refuses the first 32-bit capable CPU with
-EINVAL, and that is CPU0 (`aarch32_el0` = 0-7). At 110 C the driver would try 6 times, log "Error pausing CPU:0" and leave CPU0 running.
A working protection needs a decision about 32-bit apps while CPU0 is paused.
