# Monsoon kernel for the Redmi Pad Pro 5G / POCO Pad 5G (ruan)

Linux 6.6.166 (`6.6.166-Monsoon-v14`), the source of the kernel on the tablet since 2026-12-27. GPL-2.0, see `COPYING`.
Based on Toffee by noble6 (https://github.com/noble6/toffee_kernel_xiaomi_ruan) and Google's android15-6.6 common kernel;
Bluetooth codec driver from LineageOS sm8450-modules. All authors keep their copyright.

- `config-v14`: the configuration. `kb-bt-v13.sh`: the build (container, clang r563880c, AutoFDO profile in `android/gki/aarch64/afdo`).
- `patches-v9` ... `patches-v14`: our changes, one folder per version, already applied here. Each README says why and how it was tested.
- `mk_flash.py`: puts Image and ruan.dtb into the tablet's own boot and vendor_boot images. `try_kernel.sh`: installs with a way back.
