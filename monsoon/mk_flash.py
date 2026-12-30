#!/usr/bin/env python3
"""Make boot.img and vendor_boot.img with the 6.6 kernel from the tablet's own images (header v4).

Usage: mk_flash.py <boot.img> <vendor_boot.img> <Image> <ruan.dtb> <magiskboot> <out-dir> [extra cmdline]
Keeps the ROM ramdisk (Magisk); drops the 5.10 modules, swaps the dtb, adds module.ignore_loads=1.
(`fastboot boot` of a header v2 image hangs this bootloader even with the ROM's own kernel, 2026-12-25.)
"""
import pathlib, shutil, subprocess, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from newc import strip
boot, vboot, image, dtb, mb, out = (pathlib.Path(a).resolve() for a in sys.argv[1:7])
extra = " module.ignore_loads=1 " + (sys.argv[7] if len(sys.argv) > 7 else "")
out.mkdir(parents=True, exist_ok=True)


def run(cwd, *a, ok=(0,)):
    r = subprocess.run([mb, *a], cwd=cwd, capture_output=True, text=True)
    assert r.returncode in ok, r.stderr


with tempfile.TemporaryDirectory() as t:
    b, v = pathlib.Path(t, "b"), pathlib.Path(t, "v")
    b.mkdir(), v.mkdir()
    run(b, "unpack", boot)
    shutil.copyfile(image, b / "kernel")
    run(b, "repack", boot, out / "boot66.img")
    run(v, "unpack", "-h", vboot, ok=(3,))
    rd = next((v / "vendor_ramdisk").glob("*.cpio"))
    data, n = strip(rd.read_bytes())
    assert n > 50
    rd.write_bytes(data)
    shutil.copyfile(dtb, v / "dtb")
    h = (v / "header").read_text().splitlines()
    (v / "header").write_text("\n".join(l + extra.rstrip() if l.startswith("cmdline=") else l for l in h) + "\n")
    run(v, "repack", vboot, out / "vendor_boot66.img")
for i in (("boot66.img", boot), ("vendor_boot66.img", vboot)):
    assert (out / i[0]).stat().st_size == i[1].stat().st_size, f"{i[0]}: size differs"
print(f"dropped {n} old modules")
