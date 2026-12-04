"""Make the 16:9 version of a window layout (src/game_files/ui/16_9/<name>.xml) from its 4:3 one (ui/<name>.xml), as
the game's own 16:9 dialogs (data\\if\\dialogs_16_9) are its 4:3 ones: everything scaled by 1080 / 768 = 1.40625.

A layout whose top Node fills the 4:3 screen (org 0 0 1024 768, a dialog) gets the 1920 x 1080 screen, and its
children are scaled around the screen's centre (x' = 960 + (x - 512) * 1.40625, y' = y * 1.40625), as the game's
newprofilewnd.xml is. Any other layout (a popup, a part the code places, a row) is scaled as a whole: every org's x,
y, width and height; its top Node then lies where EngineProtocol puts a 4:3 layout without a 16:9 version
(UserInterface::MapLayout), at the screen's left, middle or right as its centre lies in the left, middle or right
third (x' = x * 1.40625, plus 240 in the middle, 480 on the right). Each value is rounded to a whole number; the
file's encoding (windows-1251) and line ends are kept.
EngineProtocol's CreateWindowFromLayout takes the 16_9 version on a 1920 x 1080 interface; change the 16:9 file by
hand afterwards where the scaled one does not look right.

usage: python make_16_9_layout.py <4:3 layout file> [<4:3 layout file> ...]
"""
import re
import sys
from pathlib import Path

SCALE = 1080 / 768
ORG = re.compile(r'org="([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)"')


def number(value):
    return "%.3f" % round(value)


def convert(text):
    orgs = ORG.findall(text)
    full_screen = bool(orgs) and [float(value) for value in orgs[0]] == [0.0, 0.0, 1024.0, 768.0]
    first = True

    def scale(match):
        nonlocal first
        x, y, width, height = (float(value) for value in match.groups())
        if full_screen and first:
            x, y, width, height = 0.0, 0.0, 1920.0, 1080.0
        elif full_screen:
            x, y, width, height = 960 + (x - 512) * SCALE, y * SCALE, width * SCALE, height * SCALE
        else:
            shift = 0.0
            if first:
                centre = x + width / 2
                shift = 0.0 if centre < 1024 / 3 else (1920 - 1024 * SCALE) * (0.5 if centre <= 1024 * 2 / 3 else 1.0)
            x, y, width, height = x * SCALE + shift, y * SCALE, width * SCALE, height * SCALE
        first = False
        return 'org="%s %s %s %s"' % (number(x), number(y), number(width), number(height))

    return ORG.sub(scale, text)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    for name in sys.argv[1:]:
        source = Path(name)
        raw = source.read_bytes()
        text = raw.decode("cp1251")
        target = source.parent / "16_9" / source.name
        target.parent.mkdir(exist_ok=True)
        target.write_bytes(convert(text).encode("cp1251"))
        print(target)
    return 0


if __name__ == "__main__":
    # the game's own 16:9 New Profile dialog is its 4:3 one by this rule (a few rounded the other way)
    sample = 'org="0.000 0.000 1024.000 768.000" org="352.000 298.000 320.000 50.000" org="329.000 275.000 366.000 218.000"'
    assert convert(sample) == ('org="0.000 0.000 1920.000 1080.000" org="735.000 419.000 450.000 70.000" '
                               'org="703.000 387.000 515.000 307.000"'), convert(sample)
    # a popup at the top centre stays centred; a row at the left only scales
    popup = 'org="292.000 8.000 440.000 108.000" org="8.000 8.000 424.000 26.000"'
    assert convert(popup) == 'org="651.000 11.000 619.000 152.000" org="11.000 11.000 596.000 37.000"', convert(popup)
    assert convert('org="0.000 0.000 150.000 132.000"') == 'org="0.000 0.000 211.000 186.000"'
    sys.exit(main())
