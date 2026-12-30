"""Edit newc cpio archives."""


def strip(cpio):
    """newc archive without *.ko; modules.* files are kept but empty, so first stage init loads nothing."""
    pos, res, dropped = 0, bytearray(), 0
    while True:
        h = cpio[pos:pos + 110]
        assert h[:6] == b"070701", f"not newc at {pos}"
        f = [int(h[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        size, nlen = f[6], f[11]
        name = cpio[pos + 110:pos + 110 + nlen - 1].decode()
        d0 = (pos + 110 + nlen + 3) & ~3
        end = (d0 + size + 3) & ~3
        if name == "TRAILER!!!":
            res += cpio[pos:d0]
            return bytes(res) + bytes(-len(res) % 512), dropped
        base = name.rsplit("/", 1)[-1]
        if name.endswith(".ko"):
            dropped += 1
        elif "/modules/" in name and base.startswith("modules."):
            res += h[:6 + 48] + b"00000000" + h[6 + 56:] + cpio[pos + 110:d0]
        else:
            res += cpio[pos:end]
        pos = end
