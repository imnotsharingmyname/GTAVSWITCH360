# GTAVSWITCH360 (2026-12-16): the HOME menu icon from the player's own disc art (the Play disc's nxeart package, its
# 420x320 dashboard tile nxeslot.jpg): a centred square, 256x256 as the forwarder wants it.
#   python3 make_icon.py <nxeslot.jpg> <icon256.jpg>
import sys

from PIL import Image


def main(src, dst):
    image = Image.open(src).convert("RGB")
    width, height = image.size
    side = min(width, height)
    left = (width - side) // 2 + (5 if width - side > 10 else 0)
    top = (height - side) // 2
    image.crop((left, top, left + side, top + side)).resize((256, 256), Image.LANCZOS).save(dst, "JPEG", quality=95)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
