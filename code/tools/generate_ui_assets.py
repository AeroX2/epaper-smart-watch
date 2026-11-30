"""Generate 1-bit firmware fonts and icons from the checked-in source assets.

Run from the repository root with Python 3 after installing Pillow and CairoSVG:
    python code/tools/generate_ui_assets.py

The generated C++ is checked in, so these Python packages are not build-time
dependencies for PlatformIO.
"""

from __future__ import annotations

import io
from pathlib import Path

import cairosvg
from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
FONT_DIR = ROOT / "assets" / "fonts"
ICON_DIR = ROOT / "assets" / "icons"
HEADER = ROOT / "include" / "watch_assets.h"
SOURCE = ROOT / "src" / "watch_assets.cpp"
FIRST = 32
LAST = 126

FONT_SPECS = [
    ("Ui16", "AtkinsonHyperlegibleNext-Regular.ttf", 16),
    ("Ui20", "AtkinsonHyperlegibleNext-Regular.ttf", 20),  # notification body
    ("Bold22", "AtkinsonHyperlegibleNext-ExtraBold.ttf", 22),
    ("Bold36", "AtkinsonHyperlegibleNext-ExtraBold.ttf", 36),
    # Mountain lake clock face and Shore apps.
    ("LakeReading18", "archivo/Archivo-ExtraBold.ttf", 18),
    ("LakeDate20", "archivo/Archivo-ExtraBold.ttf", 20),
    # Large numerals only: '-', '.', '/', '0'-'9', ':'.
    ("LakeClock62", "archivo/Archivo-ExtraBold.ttf", 62, 0, (45, 58)),
    # Mountain lake clock face, Barlow. A fourth value is tracking: extra
    # pixels added to every advance, for spaced capitals; an optional fifth
    # is an inclusive (first, last) ASCII range.
    ("LakeDay14", "barlow/Barlow-Bold.ttf", 14, 2),
    ("LakeNext16", "barlow/Barlow-SemiBold.ttf", 16),
    ("LakeFigure18", "barlow/BarlowCondensed-SemiBold.ttf", 18),
    # Clock hours and minutes only: '0'-'9'.
    ("LakeTime80", "barlow/BarlowCondensed-Bold.ttf", 80, 0, (48, 57)),
]

ICON_NAMES = [
    "message-circle",
    "timer",
    "alarm-clock",
    "music",
    "activity",
    "settings",
    "bluetooth",
    "smartphone",
    "camera",
]


def cpp_bytes(values: list[int], indent: str = "    ") -> str:
    if not values:
        return indent + "0x00,"
    lines = []
    for start in range(0, len(values), 12):
        chunk = values[start : start + 12]
        lines.append(indent + ", ".join(f"0x{x:02X}" for x in chunk) + ",")
    return "\n".join(lines)


def pack_image(image: Image.Image) -> list[int]:
    mono = image.convert("L")
    width, height = mono.size
    packed: list[int] = []
    for y in range(height):
        for byte_x in range((width + 7) // 8):
            value = 0
            for bit in range(8):
                x = byte_x * 8 + bit
                if x < width and mono.getpixel((x, y)) >= 128:
                    value |= 0x80 >> bit
            packed.append(value)
    return packed


def solid_colon_dots(image: Image.Image) -> Image.Image:
    """At small sizes a colon's dots threshold to one or two stray pixels and
    almost vanish next to 2-pixel digit strokes. Make each dot at least a
    solid 2x2 square, keeping the top dot's top row and the bottom dot on the
    baseline (the image's last row)."""
    width, height = image.size
    on = [[image.getpixel((x, y)) >= 128 for x in range(width)] for y in range(height)]
    rows = [y for y in range(height) if any(on[y])]
    if not rows or width < 2:
        return image
    # Split the inked rows into the two dots at the first gap.
    groups: list[list[int]] = [[rows[0]]]
    for y in rows[1:]:
        if y == groups[-1][-1] + 1:
            groups[-1].append(y)
        else:
            groups.append([y])
    if len(groups) != 2:
        return image
    result = image.copy()
    for index, group in enumerate(groups):
        cols = [x for y in group for x in range(width) if on[y][x]]
        if len(group) >= 2 and max(cols) - min(cols) >= 1 and \
                sum(on[y][x] for y in group for x in range(width)) >= 4:
            continue  # already a solid dot
        x0 = min(min(cols), width - 2)
        y0 = group[0] if index == 0 else min(group[-1], height - 1) - 1
        y0 = max(0, min(y0, height - 2))
        for y in range(height):
            if y in group:
                for x in range(width):
                    result.putpixel((x, y), 0)
        for y in (y0, y0 + 1):
            for x in (x0, x0 + 1):
                result.putpixel((x, y), 255)
    return result


def render_font(
    symbol: str,
    filename: str,
    size: int,
    tracking: int = 0,
    char_range: tuple[int, int] = (FIRST, LAST),
):
    first, last = char_range
    assert 0 <= first <= last <= 255, f"{symbol}: invalid char_range {char_range}"
    font = ImageFont.truetype(str(FONT_DIR / filename), size)
    ascent, descent = font.getmetrics()
    assert 0 <= size <= 255, f"{symbol}: size {size} out of uint8 range"
    assert 0 <= ascent <= 255, f"{symbol}: ascent {ascent} out of uint8 range"
    assert 0 <= descent <= 255, f"{symbol}: descent {descent} out of uint8 range"
    glyphs = []
    bitmap: list[int] = []
    for codepoint in range(first, last + 1):
        character = chr(codepoint)
        left, top, right, bottom = font.getbbox(character, anchor="ls")
        width = max(0, right - left)
        height = max(0, bottom - top)
        offset = len(bitmap)
        if width and height:
            image = Image.new("L", (width, height), 0)
            ImageDraw.Draw(image).text(
                (-left, -top), character, font=font, fill=255, anchor="ls"
            )
            if character == ":":
                image = solid_colon_dots(image)
            bitmap.extend(pack_image(image))
        advance = max(1, round(font.getlength(character))) + tracking
        assert 0 <= width <= 255, f"{symbol} {character!r}: width {width}"
        assert 0 <= height <= 255, f"{symbol} {character!r}: height {height}"
        assert -128 <= left <= 127, f"{symbol} {character!r}: x_offset {left}"
        assert -128 <= top <= 127, f"{symbol} {character!r}: y_offset {top}"
        assert 0 <= advance <= 255, f"{symbol} {character!r}: x_advance {advance}"
        glyphs.append((offset, width, height, left, top, advance))
    return symbol, first, last, size, ascent, descent, glyphs, bitmap


def render_icon(name: str, size: int) -> Image.Image:
    svg = (ICON_DIR / f"{name}.svg").read_bytes()
    png = cairosvg.svg2png(
        bytestring=svg,
        output_width=size * 4,
        output_height=size * 4,
    )
    image = Image.open(io.BytesIO(png)).convert("RGBA")
    alpha = image.getchannel("A")
    alpha = alpha.resize((size, size), Image.Resampling.LANCZOS)
    return alpha.point(lambda value: 255 if value >= 72 else 0)


def main() -> None:
    fonts = [render_font(*spec) for spec in FONT_SPECS]
    icons = []
    icon_bitmap: list[int] = []
    for name in ICON_NAMES:
        for size in (16, 28):
            offset = len(icon_bitmap)
            icon_bitmap.extend(pack_image(render_icon(name, size)))
            icons.append((name, size, offset))

    header = """// Generated by code/tools/generate_ui_assets.py. Do not edit by hand.
#pragma once

#include <Arduino.h>

struct BitmapGlyph {
  uint32_t bitmap_offset;
  uint8_t width;
  uint8_t height;
  int8_t x_offset;
  int8_t y_offset;
  uint8_t x_advance;
};

struct BitmapFont {
  const uint8_t* bitmap;
  const BitmapGlyph* glyphs;
  uint8_t first_character;
  uint8_t last_character;
  uint8_t pixel_size;
  uint8_t ascent;
  uint8_t descent;
};

enum class WatchIcon : uint8_t {
  Notifications,
  Timer,
  Alarms,
  Music,
  Activity,
  Settings,
  Bluetooth,
  Phone,
  Camera,
  Count,
};

struct BitmapIcon {
  uint32_t bitmap_offset;
  uint8_t width;
  uint8_t height;
};

namespace WatchAssets {
"""
    for symbol, *_ in fonts:
        header += f"extern const BitmapFont {symbol};\n"
    header += """
const BitmapIcon& icon(WatchIcon icon, uint8_t size);
const uint8_t* iconBitmap();
}  // namespace WatchAssets
"""

    source = """// Generated by code/tools/generate_ui_assets.py. Do not edit by hand.
#include "watch_assets.h"

namespace {
"""
    for symbol, first, last, size, ascent, descent, glyphs, bitmap in fonts:
        source += f"\nconstexpr uint8_t {symbol}_BITMAP[] = {{\n{cpp_bytes(bitmap)}\n}};\n"
        source += f"constexpr BitmapGlyph {symbol}_GLYPHS[] = {{\n"
        for offset, width, height, left, top, advance in glyphs:
            source += (
                f"    {{{offset}, {width}, {height}, {left}, {top}, {advance}}},\n"
            )
        source += "};\n"
    source += f"\nconstexpr uint8_t ICON_BITMAP[] = {{\n{cpp_bytes(icon_bitmap)}\n}};\n"
    source += "constexpr BitmapIcon ICONS_16[] = {\n"
    for _, size, offset in icons:
        if size == 16:
            source += f"    {{{offset}, 16, 16}},\n"
    source += "};\nconstexpr BitmapIcon ICONS_28[] = {\n"
    for _, size, offset in icons:
        if size == 28:
            source += f"    {{{offset}, 28, 28}},\n"
    source += "};\n\n}  // namespace\n\nnamespace WatchAssets {\n"
    for symbol, first, last, size, ascent, descent, *_ in fonts:
        source += (
            f"const BitmapFont {symbol} = {{{symbol}_BITMAP, {symbol}_GLYPHS, "
            f"{first}, {last}, {size}, {ascent}, {descent}}};\n"
        )
    source += """

const BitmapIcon& icon(WatchIcon value, uint8_t size) {
  const uint8_t index = static_cast<uint8_t>(value);
  return size <= 16 ? ICONS_16[index] : ICONS_28[index];
}

const uint8_t* iconBitmap() {
  return ICON_BITMAP;
}
}  // namespace WatchAssets
"""

    HEADER.write_text(header, encoding="utf-8", newline="\n")
    SOURCE.write_text(source, encoding="utf-8", newline="\n")
    print(f"Generated {HEADER.relative_to(ROOT)} and {SOURCE.relative_to(ROOT)}")
    print(f"Font bitmaps: {sum(len(font[-1]) for font in fonts):,} bytes")
    print(f"Icon bitmaps: {len(icon_bitmap):,} bytes")


if __name__ == "__main__":
    main()
