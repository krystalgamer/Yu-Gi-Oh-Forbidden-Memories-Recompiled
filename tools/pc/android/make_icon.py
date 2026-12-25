#!/usr/bin/env python3
"""The Android app's icon files from one square picture (needs Pillow):

    python tools/pc/android/make_icon.py <picture.png>
    python tools/pc/android/make_icon.py --portrait <portrait.png>

With --portrait the picture is a duelist's portrait of the HD pack: its frame is
cut off, and the face fills the part of the icon that phones show. The app's is
Simon Muran's, portraits-01-simon-muran.png of the pack by Unchiga and X@nder.

Writes src/pc/platform/android/res/mipmap-xxxhdpi/icon_art.png, the whole
picture for Android 8 and later (icon.xml: they show its middle two thirds,
cut to the phone's shape), and icon.png beside it, that middle with rounded
corners, for older ones. package_android.py puts the folder in the APK."""
import os, sys
from PIL import Image, ImageDraw, ImageOps

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))),
                   "src", "pc", "platform", "android", "res", "mipmap-xxxhdpi")
ART, PLAIN, CORNER = 432, 192, 36   # 108 dp, 48 dp and its corners at 4 pixels a dp
FRAME = 15 / 192                    # the frame of the HD pack's portraits, on each side


def face(portrait):
    """The portrait without its frame, in the middle two thirds; around it, its own edges mirrored (a launcher
    may show a little of them while the icon moves)."""
    edge = round(portrait.width * FRAME)
    side = ART * 2 // 3
    inner = portrait.crop((edge, edge, portrait.width - edge, portrait.height - edge)).resize((side, side), Image.LANCZOS)
    out = Image.new("RGB", (side * 3, side * 3))
    for row in range(3):
        for column in range(3):
            tile = ImageOps.mirror(inner) if column != 1 else inner
            out.paste(ImageOps.flip(tile) if row != 1 else tile, (column * side, row * side))
    start = side - (ART - side) // 2
    return out.crop((start, start, start + ART, start + ART))


def main():
    portrait = sys.argv[1:2] == ["--portrait"]
    if len(sys.argv) != 2 + portrait:
        sys.exit(__doc__)
    picture = Image.open(sys.argv[-1]).convert("RGB")
    least = 192 if portrait else ART    # 192: the HD pack's portraits
    if picture.width != picture.height or picture.width < least:
        sys.exit(f"{sys.argv[-1]} is {picture.width} x {picture.height}: a square of {least} pixels or more is needed")
    if portrait:
        picture = face(picture)
    os.makedirs(OUT, exist_ok=True)
    picture.resize((ART, ART), Image.LANCZOS).save(os.path.join(OUT, "icon_art.png"), optimize=True)
    side = picture.width
    middle = picture.crop((side // 6, side // 6, side - side // 6, side - side // 6)).resize((PLAIN, PLAIN), Image.LANCZOS)
    mask = Image.new("L", (PLAIN * 4, PLAIN * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, PLAIN * 4 - 1, PLAIN * 4 - 1), CORNER * 4, fill=255)
    middle.putalpha(mask.resize((PLAIN, PLAIN), Image.LANCZOS))
    middle.save(os.path.join(OUT, "icon.png"), optimize=True)


if __name__ == "__main__":
    main()
