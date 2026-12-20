"""Make the Palm launcher and toolbar bitmaps."""

from pathlib import Path
import sys

from PIL import Image, ImageDraw, ImageOps


def render(art, size, inset, background):
    width, height = size
    width_inset, height_inset = inset
    art = ImageOps.contain(art, (width - 2 * width_inset, height - 2 * height_inset),
                           Image.Resampling.NEAREST)
    image = Image.new("RGB", size, background)
    image.paste(art, ((width - art.width) // 2, (height - art.height) // 2),
                art.getchannel("A"))
    return image


def toolbar_icons():
    names = ("address", "back", "forward", "reload", "find", "bookmarks", "stop")
    icons = {name: Image.new("L", (13, 11), 255) for name in names}

    address = ImageDraw.Draw(icons["address"])
    address.ellipse((1, 0, 11, 10), outline=0)
    address.ellipse((4, 0, 8, 10), outline=0)
    address.line((1, 5, 11, 5), fill=0)

    back = ImageDraw.Draw(icons["back"])
    back.polygon(((1, 5), (6, 0), (6, 3), (11, 3), (11, 7), (6, 7), (6, 10)), fill=0)
    icons["forward"] = ImageOps.mirror(icons["back"])

    reload = ImageDraw.Draw(icons["reload"])
    reload.arc((2, 1, 10, 9), 10, 307, fill=0, width=2)
    reload.polygon(((10, 0), (11, 5), (6, 4)), fill=0)

    find = ImageDraw.Draw(icons["find"])
    find.ellipse((1, 0, 8, 7), outline=0, width=2)
    find.line((7, 6, 11, 10), fill=0, width=2)

    bookmarks = ImageDraw.Draw(icons["bookmarks"])
    bookmarks.polygon(((3, 0), (9, 0), (9, 10), (6, 7), (3, 10)), fill=0)

    stop = ImageDraw.Draw(icons["stop"])
    stop.line((2, 1, 10, 9), fill=0, width=2)
    stop.line((10, 1, 2, 9), fill=0, width=2)
    return icons


root = Path(__file__).resolve().parents[1]
out = Path(sys.argv[1])
with Image.open(root / "ce/icons/pElinks-32.png") as source:
    art = source.convert("RGBA")
art = art.crop(art.getbbox())

for name, size, inset in (("icon", (22, 22), (1, 2)), ("small-icon", (15, 9), (1, 0))):
    mono = render(art, size, inset, "white")
    mono.convert("L").point(lambda grey: 255 if grey >= 160 else 0, "1").save(out / f"{name}-mono.bmp")
    render(art, size, inset, "#ff00ff").save(out / f"{name}-colour.bmp")
    render(art, tuple(2 * n for n in size), tuple(2 * n for n in inset), "#ff00ff").save(
        out / f"{name}-colour-2x.bmp")

for name, icon in toolbar_icons().items():
    for suffix, bitmap in (("", icon), ("-selected", ImageOps.invert(icon))):
        bitmap = bitmap.convert("1")
        bitmap.save(out / f"{name}{suffix}.bmp")
        bitmap.resize((26, 22), Image.Resampling.NEAREST).save(out / f"{name}{suffix}-2x.bmp")
