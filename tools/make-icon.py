"""Generate the Android launcher icon set from icon.jpg in the project root.

Legacy mipmap PNGs keep the full frame; the adaptive icon uses a solid colour
background plus the artwork drawn inside the 72dp/108dp safe zone, so no part of
the art is clipped by the launcher's mask.
"""
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "icon.jpg"
RES = ROOT / "android/app/src/main/res"
DENSITIES = {"mdpi": 1.0, "hdpi": 1.5, "xhdpi": 2.0, "xxhdpi": 3.0, "xxxhdpi": 4.0}
BACKGROUND = "#0B1A16"
FOREGROUND_SCALE = 0.72


def resized(image: Image.Image, size: int) -> Image.Image:
    return image.resize((size, size), Image.LANCZOS)


def circle(image: Image.Image, size: int) -> Image.Image:
    masked = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, size - 1, size - 1), fill=255)
    masked.paste(resized(image, size), (0, 0), mask)
    return masked


def foreground(image: Image.Image, size: int) -> Image.Image:
    layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    inner = round(size * FOREGROUND_SCALE)
    offset = (size - inner) // 2
    layer.paste(resized(image, inner), (offset, offset))
    return layer


def adaptive_xml(round_icon: bool) -> str:
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
        '    <background android:drawable="@color/ic_launcher_background" />\n'
        '    <foreground android:drawable="@mipmap/ic_launcher_foreground" />\n'
        '</adaptive-icon>\n'
    )


def main() -> None:
    art = Image.open(SOURCE).convert("RGBA")
    if art.width != art.height:
        side = min(art.size)
        art = art.crop(((art.width - side) // 2, (art.height - side) // 2,
                        (art.width + side) // 2, (art.height + side) // 2))

    for density, scale in DENSITIES.items():
        directory = RES / f"mipmap-{density}"
        directory.mkdir(parents=True, exist_ok=True)
        legacy = int(48 * scale)
        resized(art, legacy).save(directory / "ic_launcher.png")
        circle(art, legacy).save(directory / "ic_launcher_round.png")
        foreground(art, int(108 * scale)).save(directory / "ic_launcher_foreground.png")

    adaptive = RES / "mipmap-anydpi-v26"
    adaptive.mkdir(parents=True, exist_ok=True)
    (adaptive / "ic_launcher.xml").write_text(adaptive_xml(False), encoding="utf-8")
    (adaptive / "ic_launcher_round.xml").write_text(adaptive_xml(True), encoding="utf-8")

    values = RES / "values"
    values.mkdir(parents=True, exist_ok=True)
    (values / "colors.xml").write_text(
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<resources>\n'
        f'    <color name="ic_launcher_background">{BACKGROUND}</color>\n'
        '</resources>\n',
        encoding="utf-8")
    print(f"icons written to {RES}")


if __name__ == "__main__":
    main()
