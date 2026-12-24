"""Draw the store pictures in listing/ from the banner and two sheets of game captures.

Usage: python tools/make_gallery.py CLOSEUPS RELEASE (needs Pillow, Windows fonts)
CLOSEUPS is a grid of 4x4 cells of 430x380. RELEASE holds a lizard, a bear and the zone window, 1440x400.
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "listing"
W, H, S = 1280, 720, 2
NIGHT, INK, MUTED, CYAN, GOLD = (11, 23, 34), (242, 247, 252), (168, 196, 212), (99, 230, 213), (255, 200, 97)
CELL = (430, 380)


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


def cover():
    scene = Image.open(ROOT / "assets/brand/banner.png").convert("RGB").crop((1160, 0, 1920, 640))
    scene = scene.resize((855 * S, H * S), Image.LANCZOS)
    fade = Image.new("L", (855, 1))
    for x in range(855): fade.putpixel((x, 0), int(255 * min(1.0, x / 130)))
    image = panel("MOUNTS", ("Your subscribers ride the", "monsters of your world."), 92)
    text = image.crop((0, 0, 560 * S, H * S))
    image.paste(scene, ((W - 855) * S, 0), fade.resize(scene.size))
    mask = text.convert("L").point(lambda value: 255 if value > 40 else 0)
    image.paste(text, (0, 0), mask)
    save(image, "cover.png")


def animals(closeups, release):
    cells = [closeups.crop((c * CELL[0], r * CELL[1], (c + 1) * CELL[0], (r + 1) * CELL[1])) for r, c in ((3, 1), (1, 1), (3, 3))]
    cells[1:1] = [release.crop((90, 20, 520, 400)), release.crop((565, 20, 995, 400))]
    cells.append(closeups.crop((0, 2 * CELL[1], CELL[0], 3 * CELL[1])))
    sheet = Image.new("RGB", (3 * CELL[0] + 12, 2 * CELL[1] + 6), NIGHT)
    for number, cell in enumerate(cells):
        sheet.paste(cell, (number % 3 * (CELL[0] + 6), number // 3 * (CELL[1] + 6)))
    sheet.save(OUT / "animals.png", optimize=True)


def hunting(release):
    window = release.crop((1060, 0, 1421, 381)).resize((620 * S, 650 * S), Image.LANCZOS)
    image = panel("HUNTING\nGROUND", ("Tick the box on a monster zone.", "Hunt quests there tame", "the animal."), 76)
    image.paste(window, (620 * S, 35 * S))
    ImageDraw.Draw(image).rounded_rectangle([644 * S, 474 * S, 996 * S, 536 * S], 12 * S, outline=GOLD, width=4 * S)
    save(image, "hunting-ground.png")


if __name__ == "__main__":
    closeups, release = (Image.open(name).convert("RGB") for name in sys.argv[1:3])
    cover()
    animals(closeups, release)
    hunting(release)
    print("info: cover.png, animals.png and hunting-ground.png written to", OUT)
