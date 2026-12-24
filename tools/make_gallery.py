"""Draw the store pictures in listing/ and assets/ from game captures.

Usage: python tools/make_gallery.py CAPTURES [WINDOW] (needs Pillow, Windows fonts)
CAPTURES is a folder with 1-group, 2-row, 3-dragon, 4-spider and 5-taming as PNG, 1920x1080.
WINDOW is a capture of the zone window, 361x381. Without it, hunting-ground.png stays as it is.
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "listing"
W, H, S = 1280, 720, 2
NIGHT, INK, MUTED, CYAN, GOLD = (11, 23, 34), (242, 247, 252), (168, 196, 212), (99, 230, 213), (255, 200, 97)


def font(name, size): return ImageFont.truetype(f"C:/Windows/Fonts/{name}.ttf", size * S)


def panel(title, lines, size):
    """Return a dark picture with the title on the left, and its drawing context."""
    image = Image.new("RGB", (W * S, H * S), NIGHT)
    draw = ImageDraw.Draw(image)
    draw.text((60 * S, 190 * S), "MMORPG TYCOON 2", font=font("segoeui", 26), fill=MUTED)
    draw.text((55 * S, 224 * S), title, font=font("segoeuib", size), fill=CYAN)
    below = 224 + size * 4 // 3 * (title.count("\n") + 1) + 14
    draw.rectangle([60 * S, below * S, 140 * S, (below + 6) * S], fill=GOLD)
    for number, line in enumerate(lines):
        draw.text((60 * S, (below + 28 + 42 * number) * S), line, font=font("seguisb", 30), fill=INK)
    return image


def save(image, name): image.resize((W, H), Image.LANCZOS).save(OUT / name, optimize=True)


def cover(group):
    scene = group.crop((500, 0, 1782, 1080)).resize((855 * S, H * S), Image.LANCZOS)
    fade = Image.new("L", (855, 1))
    for x in range(855): fade.putpixel((x, 0), int(255 * min(1.0, x / 130)))
    image = panel("MOUNTS", ("Your subscribers ride the", "monsters of your world."), 92)
    text = image.crop((0, 0, 560 * S, H * S))
    image.paste(scene, ((W - 855) * S, 0), fade.resize(scene.size))
    mask = text.convert("L").point(lambda value: 255 if value > 40 else 0)
    image.paste(text, (0, 0), mask)
    save(image, "cover.png")


def riders(captures):
    for source in sorted(captures.glob("[2-5]-*.png")):
        Image.open(source).convert("RGB").save(OUT / f"{source.stem[2:]}.jpg", quality=92)
    Image.open(captures / "1-group.png").convert("RGB").save(OUT / "group.jpg", quality=92)
    row = Image.open(captures / "2-row.png").convert("RGB").crop((0, 180, 1920, 900))
    row.resize((1280, 480), Image.LANCZOS).save(ROOT / "assets/screenshots/riders.png", optimize=True)


def hunting(window):
    window = window.resize((620 * S, 650 * S), Image.LANCZOS)
    image = panel("HUNTING\nGROUND", ("Tick the box on a monster zone.", "Hunt quests there tame", "the animal."), 76)
    image.paste(window, (620 * S, 35 * S))
    ImageDraw.Draw(image).rounded_rectangle([644 * S, 474 * S, 996 * S, 536 * S], 12 * S, outline=GOLD, width=4 * S)
    save(image, "hunting-ground.png")


if __name__ == "__main__":
    captures = Path(sys.argv[1])
    cover(Image.open(captures / "1-group.png").convert("RGB"))
    riders(captures)
    if len(sys.argv) > 2: hunting(Image.open(sys.argv[2]).convert("RGB"))
    print("info: store pictures written to", OUT)
