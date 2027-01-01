# Monsoon kernel for the Redmi Pad Pro 5G and POCO Pad 5G

Linux 6.6.166 for `ruan` (SM7435). This is the source of `6.6.166-Monsoon-v14`, the kernel in One UI 9 for ruan, Public Release 1.

Only for the 5G models. The Wi-Fi models (`dizi`) cannot use it.

## Build

You need AOSP clang r563880c and the usual kernel build tools. From this folder, with clang in `PATH`:

```
mkdir -p ../out && cp monsoon/config-v14 ../out/.config
make O=../out ARCH=arm64 LLVM=1 LLVM_IAS=1 \
  CLANG_AUTOFDO_PROFILE=$PWD/android/gki/aarch64/afdo/kernel.afdo Image ruan/ruan.dtb
```

The result is `../out/arch/arm64/boot/Image` and `../out/arch/arm64/boot/dts/ruan/ruan.dtb`. They belong together, so always use both.

## Where to look

- [`monsoon/`](../monsoon/): configuration, build and packing scripts, and our changes per version, already applied to this tree
- [`ruan/`](../ruan/README.md): noble6's notes on the 6.6 port this is based on

## Credits and licence

GPL-2.0, see [`COPYING`](../COPYING). Based on [Toffee by noble6](https://github.com/noble6/toffee_kernel_xiaomi_ruan), Google's android15-6.6
common kernel, and drivers from Xiaomi, Qualcomm and LineageOS. All authors keep their copyright.

An unofficial project, not connected to Samsung or Xiaomi. Use it at your own risk.
