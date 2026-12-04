"""Patch input_di8.dll (Ex Machina EN Steam v1.03 or RU Steam v1.02, ORIGINALS below) so a client whose
window is not in front does not stall in DirectInput acquire loops.

DirectInput devices are created in foreground mode, so Acquire() fails while the window is
not in front (correct: the background client must not read your keyboard). The DLL retries:
  0x10001b60  keyboard/mouse: up to 1000x Acquire + Sleep(1)  -> seconds of stall
  0x100018fb  joystick poll:  up to 10x Acquire + Sleep(1)    -> ~10-150 ms per frame
Patched: give up after one try and Sleep(0) (yield) instead of Sleep(1).

The DLL's input thread (0x10002bb0) waits for DirectInput event notifications. When one fires
and GetDeviceState fails (device not acquired because the window lost focus), it calls
Acquire() and jumps straight back to GetDeviceState, forever, until the window is in front
again: a busy loop on DirectInput (keyboard 0x100034fe, mouse 0x100036b6, joystick
0x100038be). In an unfocused client a stray mouse event starts it and the game freezes until
the mouse moves again. Patched: on failure go back to waiting (0x10003350) instead.

usage: python patch_input.py <in input_di8.dll> <out input_di8.dll>
"""
import hashlib
import sys

# the game's own input_di8.dll: the patched places are the same in both
ORIGINALS = {
    "87c4f8fd29a809ad39187262f36aab520619bf3b8d7fe76764b64e7a67f8d205",  # EN Steam 1.03
    "976387c46a4298a20d189eadad4472738af5262c7cee49bd8b757d33d0cf9900",  # RU Steam 1.02, Community Patch / Remaster 1.14
}
BASE = 0x10000000  # .text VMA 0x10001000 at file offset 0x1000
PATCHES = [
    (0x10001B9D, "81fee8030000", "81fe01000000"),  # cmp esi,1000 -> cmp esi,1
    (0x10001B96, "6a01", "6a00"),                  # Sleep(1) -> Sleep(0)
    (0x10001934, "83fb0a", "83fb01"),              # cmp ebx,10 -> cmp ebx,1
    (0x10001927, "6a01", "6a00"),                  # Sleep(1) -> Sleep(0)
    (0x100034FE, "0f854cffffff", "0f854cfeffff"),  # keyboard retry -> back to wait
    (0x100036B6, "0f8549ffffff", "0f8594fcffff"),  # mouse retry -> back to wait
    (0x100038BE, "0f854cffffff", "0f858cfaffff"),  # joystick retry -> back to wait
]

src, dst = sys.argv[1], sys.argv[2]
data = bytearray(open(src, "rb").read())
base = bytearray(data)
for va, old, new in PATCHES:
    o, old, new = va - BASE, bytes.fromhex(old), bytes.fromhex(new)
    if base[o:o + len(new)] == new:
        base[o:o + len(old)] = old
if hashlib.sha256(base).hexdigest() not in ORIGINALS:
    sys.exit("not the expected input_di8.dll")
for va, old, new in PATCHES:
    o, old, new = va - BASE, bytes.fromhex(old), bytes.fromhex(new)
    cur = bytes(data[o:o + len(old)])
    if cur not in (old, new):
        sys.exit(f"unexpected bytes at {va:#x}: {cur.hex()}")
    data[o:o + len(new)] = new
open(dst, "wb").write(data)
print("wrote", dst, hashlib.sha256(data).hexdigest())
