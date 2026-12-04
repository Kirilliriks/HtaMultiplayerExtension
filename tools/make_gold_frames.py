"""Make the gold frame of the item slot compared by ItemComparator (src/game_files/frames/slot_compared and
slot_compared_hd): the game's green frame of a slot that takes the item under the mouse, its green turned gold.

The 4:3 interface frames a highlighted part slot with FrGreenThick (data\\if\\frames\\cornote2_l / _u / _ul.dds,
EN 1.03); the Community Remaster's 16:9 interface with FrGunsGreen (data\\if\\frames\\guns\\guns_*_green.dds). Every
coloured pixel of the green's hue gets the gold's hue (the game's gold text colour FED11B), its saturation and
brightness kept; grey and black pixels stay.

usage: python make_gold_frames.py <EN 1.03 game folder> <Community Remaster 1.14 game folder> <out frames folder>
"""
import colorsys
import sys
from pathlib import Path

from PIL import Image

GOLD_HUE = colorsys.rgb_to_hsv(0xFE / 255, 0xD1 / 255, 0x1B / 255)[0]
GREEN_HUES = (60 / 360, 180 / 360)  # the frames' green is 120 degrees
COLOURED = 0.2  # saturation from which a pixel is the frame's colour, not its grey or black
SD = {"cornote2_l.dds": "bar_l.dds", "cornote2_u.dds": "bar_t.dds", "cornote2_ul.dds": "corner_tl.dds"}
HD_PARTS = ["l", "r", "t", "b", "tl", "tr", "bl", "br"]


def gold(picture):
    out = picture.convert("RGBA")
    pixels = out.load()
    for y in range(out.height):
        for x in range(out.width):
            r, g, b, a = pixels[x, y]
            h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            if s >= COLOURED and GREEN_HUES[0] <= h <= GREEN_HUES[1]:
                r, g, b = (round(c * 255) for c in colorsys.hsv_to_rgb(GOLD_HUE, s, v))
                pixels[x, y] = (r, g, b, a)
    return out


def main(en, remaster, out):
    (out / "slot_compared").mkdir(parents=True, exist_ok=True)
    (out / "slot_compared_hd").mkdir(parents=True, exist_ok=True)
    for source, target in SD.items():
        gold(Image.open(en / "data/if/frames" / source)).save(out / "slot_compared" / target)
    for part in HD_PARTS:
        name = f"guns_{part}_green.dds"
        gold(Image.open(remaster / "data/if/frames/guns" / name)).save(out / "slot_compared_hd" / f"guns_{part}.dds")
    print("made", out / "slot_compared", out / "slot_compared_hd")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]))
