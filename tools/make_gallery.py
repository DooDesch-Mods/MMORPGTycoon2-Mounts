"""Draw the store pictures in listing/ and assets/ from game captures.

Usage: python tools/make_gallery.py CAPTURES (needs Pillow)
CAPTURES is a folder with 1-group, 2-row, 3-dragon, 4-spider and 5-taming as PNG, 1920x1080.
"""
import sys
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "listing"


def riders(captures):
    for source in sorted(captures.glob("[2-5]-*.png")):
        Image.open(source).convert("RGB").save(OUT / f"{source.stem[2:]}.jpg", quality=92)
    Image.open(captures / "1-group.png").convert("RGB").save(OUT / "group.jpg", quality=92)
    row = Image.open(captures / "2-row.png").convert("RGB").crop((0, 180, 1920, 900))
    row.resize((1280, 480), Image.LANCZOS).save(ROOT / "assets/screenshots/riders.png", optimize=True)


if __name__ == "__main__":
    captures = Path(sys.argv[1])
    riders(captures)
    print("info: store pictures written to", OUT)
