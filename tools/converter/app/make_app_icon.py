# GTAVSWITCH360 (2026-12-16): draws the converter app's icon (original artwork: no game art, no logos) into a macOS
# .iconset folder for iconutil.
#   python3 make_app_icon.py <AppIcon.iconset>
import os
import sys

from PIL import Image, ImageDraw, ImageFont


def font(size):
    for path in ("/System/Library/Fonts/SFNSRounded.ttf", "/System/Library/Fonts/Supplemental/Arial Rounded Bold.ttf",
                 "/System/Library/Fonts/Helvetica.ttc"):
        if os.path.exists(path):
            try:
                return ImageFont.truetype(path, size)
            except OSError:
                pass
    return ImageFont.load_default()


def draw(size):
    s = 1024
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # Rounded square, dark blue to violet.
    mask = Image.new("L", (s, s), 0)
    ImageDraw.Draw(mask).rounded_rectangle((100, 100, 924, 924), radius=185, fill=255)
    grad = Image.new("RGBA", (s, s))
    gd = ImageDraw.Draw(grad)
    for y in range(s):
        t = y / s
        gd.line((0, y, s, y), fill=(int(24 + 70 * t), int(28 + 10 * t), int(70 + 90 * t), 255))
    img.paste(grad, (0, 0), mask)
    # A handheld: two side pads around a screen.
    d.rounded_rectangle((210, 330, 330, 690), radius=60, fill=(0, 190, 230, 255))
    d.rounded_rectangle((694, 330, 814, 690), radius=60, fill=(255, 70, 85, 255))
    d.rectangle((330, 330, 694, 690), fill=(20, 22, 30, 255))
    d.rectangle((350, 350, 674, 670), fill=(36, 40, 58, 255))
    # "360" on the screen, an arrow, "NX" under it.
    d.text((512, 455), "360", font=font(150), fill=(255, 255, 255, 255), anchor="mm")
    d.polygon([(472, 540), (552, 540), (512, 585)], fill=(255, 200, 60, 255))
    d.text((512, 625), "NX", font=font(70), fill=(255, 200, 60, 255), anchor="mm")
    return img.resize((size, size), Image.LANCZOS)


def main(out):
    os.makedirs(out, exist_ok=True)
    for base in (16, 32, 128, 256, 512):
        draw(base).save(os.path.join(out, f"icon_{base}x{base}.png"))
        draw(base * 2).save(os.path.join(out, f"icon_{base}x{base}@2x.png"))


if __name__ == "__main__":
    main(sys.argv[1])
