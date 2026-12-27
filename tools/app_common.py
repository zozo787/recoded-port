"""What the packages of the Mac and of Windows share: the version, the icon, the licences.

The icon is src/icon/, at each size the systems ask for. A picture of your own
instead: build/icon.png, never in git (this needs Pillow).
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build"
ICON = ROOT / "src/icon"
OWN_ICON = ROOT / "build/icon.png"


def version():
    return re.search(r'#define KH_VERSION "([\d.]+)"', (ROOT / "src/app.h").read_text(encoding="utf-8")).group(1)


def licences():
    """This port's and those of the code of others in the programs: name and text of each."""
    files = [ROOT / "LICENSE", *sorted((ROOT / "licenses").glob("*.txt"))]
    return [("Recoded-MIT.txt" if p.name == "LICENSE" else p.name, p.read_text(encoding="utf-8")) for p in files]


def pictures_from(path):
    """The picture, without its white margins, on a rounded white square: a function of the size, giving a PNG."""
    import io
    from PIL import Image, ImageChops, ImageDraw, ImageFilter
    picture = Image.open(path).convert("RGBA")
    flat = Image.new("RGBA", picture.size, "white")
    flat.alpha_composite(picture)
    flat = flat.convert("RGB").point(lambda v: min(255, v * 255 // 246))  # nearly white is white
    box = flat.convert("L").point(lambda v: 255 if v < 225 else 0).filter(ImageFilter.MedianFilter(5)).getbbox()
    flat = flat.crop(box or (0, 0, *flat.size))
    n = 1024
    room = n * 0.745
    scale = min(room / flat.width, room / flat.height)
    flat = flat.resize((round(flat.width * scale), round(flat.height * scale)), Image.LANCZOS)
    shape = Image.new("L", (n * 2, n * 2))
    ImageDraw.Draw(shape).rounded_rectangle((200, 200, 2 * n - 201, 2 * n - 201), 370, fill=255)
    shape = shape.resize((n, n), Image.LANCZOS)
    sheet = Image.new("RGB", (n, n), "white")
    sheet.paste(flat, ((n - flat.width) // 2, (n - flat.height) // 2))
    shade = Image.linear_gradient("L").resize((n, n)).point(lambda v: 255 - v * 26 // 255)
    face = ImageChops.multiply(sheet, Image.merge("RGB", (shade,) * 3))
    whole = Image.new("RGBA", (n, n))
    shadow = Image.new("RGBA", (n, n))
    shadow.putalpha(ImageChops.offset(shape, 0, 10).filter(ImageFilter.GaussianBlur(12)).point(lambda v: v * 80 // 255))
    whole.alpha_composite(shadow)
    face.putalpha(shape)
    whole.alpha_composite(face)

    def png(size):
        out = io.BytesIO()
        whole.resize((size, size), Image.LANCZOS).save(out, "PNG", optimize=True)
        return out.getvalue()
    return png


def pictures():
    """The icon: a function of the size, giving a PNG."""
    return pictures_from(OWN_ICON) if OWN_ICON.exists() else lambda size: (ICON / f"{size}.png").read_bytes()
