"""Generates the .ico files in res/ (run once; the results are checked in).

    python tools/make_icons.py

app.ico         colour icon for the exe and the settings window
tray_dark*.ico  white glyph for a dark taskbar   (on / off)
tray_light*.ico dark glyph for a light taskbar   (on / off)

The glyph is a screen outline with the taskbar strip at the bottom; the strip
fades towards one side, like the Soft Tide band. "Off" is the bare outline.
"""
import os
import struct

from PIL import Image, ImageDraw

RES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "res")
SS = 8  # supersampling factor


def glyph(size, color, strip, pad_frac):
    """Screen outline + taskbar strip on a transparent square."""
    big = size * SS
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    pad = pad_frac * big
    stroke = max(SS, round(big / 14))
    top = pad + big * 0.10
    bottom = big - pad - big * 0.10
    radius = big * 0.12
    d.rounded_rectangle([pad, top, big - pad, bottom], radius=radius, outline=color, width=stroke)
    if strip:
        inner_l = pad + stroke * 2
        inner_r = big - pad - stroke * 2
        s_bottom = bottom - stroke * 2
        s_top = s_bottom - max(stroke * 1.6, big * 0.16)
        strip_img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
        sd = ImageDraw.Draw(strip_img)
        sd.rounded_rectangle([inner_l, s_top, inner_r, s_bottom], radius=stroke * 0.6, fill=color)
        # fade the strip from full on the left to faint on the right
        px = strip_img.load()
        for x in range(int(inner_l), int(inner_r) + 1):
            t = (x - inner_l) / max(1.0, inner_r - inner_l)
            k = 1.0 - 0.78 * (t * t * (3 - 2 * t))
            for y in range(int(s_top) - 1, int(s_bottom) + 2):
                r, g, b, a = px[x, y]
                if a:
                    px[x, y] = (r, g, b, int(a * k))
        img = Image.alpha_composite(img, strip_img)
    return img.resize((size, size), Image.LANCZOS)


def app_icon(size):
    big = size * SS
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, big - 1, big - 1], radius=big * 0.22, fill=(24, 28, 38, 255))
    img = img.resize((size, size), Image.LANCZOS)
    return Image.alpha_composite(img, glyph(size, (120, 205, 255, 255), True, 0.17))


def write_ico(path, images):
    """Classic 32-bit BMP icon entries (PNG only for 256), readable everywhere."""
    blobs = []
    for im in images:
        w, h = im.size
        if w >= 256:
            import io
            buf = io.BytesIO()
            im.save(buf, format="PNG")
            blobs.append(buf.getvalue())
            continue
        r, g, b, a = im.split()
        bgra = Image.merge("RGBA", (b, g, r, a)).tobytes()
        rows = [bgra[y * w * 4:(y + 1) * w * 4] for y in range(h)]
        xor = b"".join(reversed(rows))
        mask_row = b"\x00" * (((w + 31) // 32) * 4)
        header = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, len(xor), 0, 0, 0, 0)
        blobs.append(header + xor + mask_row * h)
    out = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for im, blob in zip(images, blobs):
        w, h = im.size
        out += struct.pack("<BBBBHHII", w % 256, h % 256, 0, 0, 1, 32, len(blob), offset)
        offset += len(blob)
    with open(path, "wb") as f:
        f.write(out + b"".join(blobs))


def main():
    tray_sizes = [16, 20, 24, 32, 40, 48]
    write_ico(os.path.join(RES, "app.ico"), [app_icon(s) for s in [16, 20, 24, 32, 40, 48, 64, 256]])
    white, black = (255, 255, 255, 255), (28, 28, 28, 255)
    for name, color in (("tray_dark", white), ("tray_light", black)):
        write_ico(os.path.join(RES, name + ".ico"), [glyph(s, color, True, 0.04) for s in tray_sizes])
        write_ico(os.path.join(RES, name + "_off.ico"), [glyph(s, color, False, 0.04) for s in tray_sizes])
    print("icons written to", os.path.normpath(RES))


if __name__ == "__main__":
    main()
