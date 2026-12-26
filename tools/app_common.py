"""What the packages of the Mac and of Windows share: the version and the icon.

A picture of your own as the icon: build/icon.png, never in git (this needs
Pillow). Without it a plain one is drawn.
"""
import re
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build"
OWN_ICON = ROOT / "build/icon.png"


def version():
    return re.search(r'#define KH_VERSION "([\d.]+)"', (ROOT / "src/common/app.h").read_text(encoding="utf-8")).group(1)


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


def plain_pictures():
    """Two screens, one above the other, on a rounded dark square: the same."""
    def png(n):
        def inside(x, y, x0, y0, x1, y1, r):
            dx, dy = max(x0 + r - x, x - x1 + r, 0), max(y0 + r - y, y - y1 + r, 0)
            return x0 <= x < x1 and y0 <= y < y1 and dx * dx + dy * dy <= r * r
        rows = []
        for j in range(n):
            row, y = bytearray(b"\0"), (j + .5) / n
            for i in range(n):
                x = (i + .5) / n
                color = (0, 0, 0, 0)
                if inside(x, y, .08, .08, .92, .92, .19):
                    color = (18, 24, int(38 + 30 * y), 255)
                    for top, shade in ((.2, (90, 200, 250)), (.52, (110, 230, 150))):
                        if inside(x, y, .3, top, .7, top + .28, .025):
                            k = 1 - .45 * (y - top) / .28
                            color = tuple(int(c * k) for c in shade) + (255,)
                row += bytes(color)
            rows.append(bytes(row))

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b""))
    return png


def pictures():
    """The icon's, in the player's own way when there is one."""
    return pictures_from(OWN_ICON) if OWN_ICON.exists() else plain_pictures()
