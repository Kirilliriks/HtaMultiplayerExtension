"""Turn on vsync in dxrender9.dll (EN Steam v1.03, RU Steam v1.02, Community Remaster 1.14: the same code
there; the Community Patch keeps the RU 1.02 one) for the test copies.

The renderer fills D3DPRESENT_PARAMETERS at this+0xc4 and sets PresentationInterval
(this+0xf8) to D3DPRESENT_INTERVAL_IMMEDIATE (0x80000000) at VA 0x10008000, so the game
renders as fast as it can. With two clients on one GPU the focused one then takes almost all
GPU time and the unfocused one turns into a slide show. Setting the interval to
D3DPRESENT_INTERVAL_ONE (1) caps each client at the monitor refresh rate.

usage: python patch_render.py <in dxrender9.dll> <out dxrender9.dll>
"""
import hashlib
import struct
import sys

ORIGINALS = {
    "927212b775f5401d01057931c48724d187c535f9dd44d29f1f7d2d0ccc82b02e",  # EN Steam 1.03
    "0b44ce42fe547e320b3e6becf434cd09c8e768bb8aaee658112f527935984792",  # RU Steam 1.02, Community Patch 1.14
    "28c47b1b90e7b87b5583f74a1039ba5d15092a7abd6bb7796b6e6dfb472f0441",  # Community Remaster 1.14 (16:9 interface)
}
VA = 0x10008000
OLD = bytes.fromhex("c786f800000000000080")
NEW = bytes.fromhex("c786f800000001000000")

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, "rb").read())
pe = struct.unpack_from("<I", d, 0x3C)[0]
base = struct.unpack_from("<I", d, pe + 24 + 28)[0]
nsec = struct.unpack_from("<H", d, pe + 6)[0]
so = pe + 24 + struct.unpack_from("<H", d, pe + 20)[0]
off = None
for i in range(nsec):
    _, vs, va, rs, ro = struct.unpack_from("<8sIIII", d, so + 40 * i)
    if va <= VA - base < va + max(vs, rs):
        off = VA - base - va + ro
if off is None:
    sys.exit("not the expected dxrender9.dll (no section holds VA %#x)" % VA)
cur = bytes(d[off:off + len(OLD)])
if cur == NEW:
    print("already patched")
elif cur != OLD or hashlib.sha256(d).hexdigest() not in ORIGINALS:
    sys.exit("not the expected dxrender9.dll")
d[off:off + len(NEW)] = NEW
open(dst, "wb").write(d)
print("wrote", dst, hashlib.sha256(d).hexdigest())
