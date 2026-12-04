"""Make the plates of the distance lines left of the speedometer (src/game_files/ui/speedometerline_*.dds and
their 16_9 copies): the radar's plates (data\\if\\ico\\RadarWnd\\distance_*.dds) mirrored, as the speedometer
mirrors the radar.

A mirrored plate keeps its screen's dim "888 KM" the right way round: the backdrop is pasted back unmirrored where
the mirror put it (SD plates; the HD ones have none). The first line, the player's ping, gets a lit "MS" in the
unit's place, light grey (its digits change colour with the ping), as the game's digit window draws a symbol: the
game has no "ms" picture of its own. Its Russian plate (speedometerline_ping_ru.dds, which ui/SpeedometerLines puts
on in a Russian game) has a lit "MC", the Cyrillic "МС" (the same letter shapes). The digit places of src/game_files/ui/speedometerlineswnd.xml (and 16_9) sit on the mirrored
backdrop: the offsets printed here.

usage: python make_speedometer_lines.py <EN 1.03 game folder> <Community Remaster 1.14 game folder> <out ui folder>
"""
import sys
from pathlib import Path

from PIL import Image

UNIT_COLOR = (0xD8, 0xD8, 0xD8)  # the ping's "MS": the digits beside it are green, yellow or red
# the radar's plates (radarwnd.xml): name, the plate's x, its first digit's x, its unit's x; the backdrop's
# glyphs (SD: their columns in the plate's picture, rows 5..16)
SD = [("primary-quest", 62, 78, 106, (16, 53)), ("secondary-quest", 69, 81, 109, (12, 49)),
      ("user-navpoint", 62, 78, 106, (16, 53))]
HD = [("primary-quest", 180, 207, 251), ("secondary-quest", 191, 212, 256), ("user-navpoint", 180, 207, 251)]
OUT = ["speedometerline_ping.dds", "speedometerline_2.dds", "speedometerline_3.dds"]
SD_PLATE_WIDTH, HD_PLATE_WIDTH, HD_PLATE_HEIGHT = 128, 141, 36  # the windows' sizes (an SD picture is its size)
GLYPH_ROWS = (5, 16)

# "S" and "C" (the Cyrillic "С") in the SD unit letters' pixels (5 rows, as their "M")
SD_S = [".###", "#...", ".##.", "...#", "###."]
SD_C = [".###", "#...", "#...", "#...", ".###"]
# the ping plate's versions: the file's suffix and the unit's second letter
PING_UNITS = [("", "S"), ("_ru", "C")]


def lit(glyph, color):
    """The glyph's alpha in the colour, as the digit window draws a white symbol picture."""
    out = Image.new("RGBA", glyph.size, color + (0,))
    out.putalpha(glyph.getchannel("A"))
    return out


def sd_unit(en, letter):
    """16 x 16: the game's "m" (its M at columns 5..9, rows 4..8) and an S or C after it (11..14)."""
    unit = Image.open(en / "data/if/ico/Digitals/small/num_small_m.dds").convert("RGBA")
    for row, line in enumerate(SD_S if letter == "S" else SD_C):
        for column, pixel in enumerate(line):
            if pixel == "#":
                unit.putpixel((11 + column, 4 + row), (255, 255, 255, 255))
    return unit


def hd_unit(remaster, letter):
    """32 x 32: the HD "m" (its M at columns 11..21, rows 7..17) and, made letter-sized, the HD "5" as the S or
    the HD "0" without its right stroke (columns 11..15, rows 4..21) as the C. The HD "m" keeps a faint "k" of the
    game's "km" left of its M (columns 1..9, alpha about 10 %): cleared."""
    folder = remaster / "data/if/ico_hd/digitals/small"
    unit = Image.open(folder / "num_small_m.dds").convert("RGBA")
    unit.paste((0, 0, 0, 0), (0, 0, 11, unit.height))
    second = Image.open(folder / f"num_small_{'5' if letter == 'S' else '0'}.dds").convert("RGBA")
    if letter == "C":
        second.paste((0, 0, 0, 0), (11, 4, 16, 22))
    unit.alpha_composite(second.crop((0, 0, 16, 26)).resize((9, 11), Image.LANCZOS), (23, 7))
    return unit


def main():
    en, remaster, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    (out / "16_9").mkdir(parents=True, exist_ok=True)
    for index, ((name, plate, digit, unit, (left, right)), name_out) in enumerate(zip(SD, OUT)):
        original = Image.open(en / f"data/if/ico/RadarWnd/distance_{name}.dds").convert("RGBA")
        mirrored = original.transpose(Image.FLIP_LEFT_RIGHT)
        top, bottom = GLYPH_ROWS
        width = original.width
        backdrop = original.crop((left, top, right + 1, bottom + 1))
        if index == 0:
            # the ping's unit is "MS": the backdrop's dim "KM" goes, filled with the dark screen left of it
            gap = unit - plate - 1 - left  # the backdrop's empty column just left of its unit
            column = backdrop.crop((gap, 0, gap + 1, backdrop.height))
            for x in range(gap + 1, backdrop.width):
                backdrop.paste(column, (x, 0))
        mirrored.paste(backdrop, (width - 1 - right, top))
        shift = width - 1 - right - left  # where each glyph went, so the digit places too
        if index == 0:
            for suffix, letter in PING_UNITS:
                ping = mirrored.copy()
                ping.alpha_composite(lit(sd_unit(en, letter), UNIT_COLOR), (unit - plate + shift, 5))
                ping.save(out / name_out.replace(".dds", suffix + ".dds"))
        else:
            mirrored.save(out / name_out)
        print(f"SD {name_out}: digits at {[digit - plate + shift + 9 * i for i in range(3)]}, unit {unit - plate + shift}"
              f" (in the plate, which is {SD_PLATE_WIDTH} wide)")
    for index, ((name, plate, digit, unit), name_out) in enumerate(zip(HD, OUT)):
        original = Image.open(remaster / f"data/if/ico_hd/RadarWnd/distance_{name}.dds").convert("RGBA")
        mirrored = original.transpose(Image.FLIP_LEFT_RIGHT)
        first, last = digit - plate, unit - plate + 24  # the places' span in the window
        shift = HD_PLATE_WIDTH - last - first
        if index == 0:
            scale_x, scale_y = original.width / HD_PLATE_WIDTH, original.height / HD_PLATE_HEIGHT
            size = (round(24 * scale_x), round(24 * scale_y))
            for suffix, letter in PING_UNITS:
                ping = mirrored.copy()
                ping.alpha_composite(lit(hd_unit(remaster, letter).resize(size, Image.LANCZOS), UNIT_COLOR),
                                     (round((unit - plate + shift) * scale_x), round(8 * scale_y)))
                ping.save(out / "16_9" / name_out.replace(".dds", suffix + ".dds"))
        else:
            mirrored.save(out / "16_9" / name_out)
        print(f"HD {name_out}: digits at {[first + shift + 14 * i for i in range(3)]}, unit {unit - plate + shift}"
              f" (in the plate, which is {HD_PLATE_WIDTH} wide)")


main()
