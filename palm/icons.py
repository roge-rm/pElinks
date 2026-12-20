"""Make Palm launcher bitmaps from the pElinks icon."""

from pathlib import Path
import sys

from PIL import Image, ImageOps


def render(art, size, inset, background):
    width, height = size
    width_inset, height_inset = inset
    art = ImageOps.contain(art, (width - 2 * width_inset, height - 2 * height_inset),
                           Image.Resampling.NEAREST)
    image = Image.new("RGB", size, background)
    image.paste(art, ((width - art.width) // 2, (height - art.height) // 2),
                art.getchannel("A"))
    return image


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
