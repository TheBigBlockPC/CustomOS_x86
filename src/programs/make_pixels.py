"""Convert the local JPEG to packed RGB888 and write the demo's dimensions."""
from argparse import ArgumentParser
from pathlib import Path

parser = ArgumentParser(description=__doc__)
parser.add_argument("raw", type=Path)
parser.add_argument("header", type=Path)
parser.add_argument("--image", type=Path,
                    default=Path(__file__).resolve().parents[2] / "image.jpg")
args = parser.parse_args()

if args.image.exists():
    try:
        from PIL import Image
    except ImportError:
        parser.exit(1, "Pillow is required to decode image.jpg. Install it with python -m pip install Pillow.\n")
    with Image.open(args.image) as source:
        rgb = source.convert("RGB")
        width, height = rgb.size
        pixels = rgb.tobytes()
else:
    width, height = 256, 128
    shades = ((x ^ (y * 2) ^ ((x * y) >> 5)) & 255
              for y in range(height) for x in range(width))
    pixels = bytes(channel for shade in shades for channel in (shade, shade, shade))

args.raw.write_bytes(pixels)
args.header.parent.mkdir(parents=True, exist_ok=True)
args.header.write_text(
    f"#define PIXELS_WIDTH {width}\n#define PIXELS_HEIGHT {height}\n",
    encoding="ascii",
)
