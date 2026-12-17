import argparse
import json
import math
from pathlib import Path

from PIL import Image, ImageChops


LUT = Path(__file__).resolve().parents[1] / "Textures/standard_color.png"
BAYER = (
    (0, 32, 8, 40, 2, 34, 10, 42),
    (48, 16, 56, 24, 50, 18, 58, 26),
    (12, 44, 4, 36, 14, 46, 6, 38),
    (60, 28, 52, 20, 62, 30, 54, 22),
    (3, 35, 11, 43, 1, 33, 9, 41),
    (51, 19, 59, 27, 49, 17, 57, 25),
    (15, 47, 7, 39, 13, 45, 5, 37),
    (63, 31, 55, 23, 61, 29, 53, 21),
)


def curve(value, exposure, contrast):
    color = value / 255
    if exposure == 0 and contrast == 1:
        return color
    gain = 2 ** exposure
    raised = color * gain / (1 + color * (gain - 1))
    return min(1, max(0, (raised - 0.5) * contrast + 0.5))


def axis(rank, offset, colors):
    threshold = rank * 4 / 255
    brightness = 1.0625 - threshold * 0.125
    return [math.floor(min(1, value * brightness) * 15 + offset) for value in colors]


def shadow_gains(gamma):
    gains = []
    for peak in range(256):
        t = max(0, min(1, (peak / 255 - 0.1) / 0.3))
        weight = 1 - t * t * (3 - 2 * t)
        gain = (max(1, peak) / 255) ** (gamma - 1)
        gains.append(1 + (gain - 1) * weight)
    return gains


def apply(source, pitch=None, *, exposure=0, contrast=1, shadow_gamma=1):
    pitch = pitch or max(1, (source.height + 180) // 360)
    colors = [curve(value, exposure, contrast) for value in range(256)]
    rounded = [axis(rank, 0.5, colors) for rank in range(64)]
    floored = [axis(rank, 0, colors) for rank in range(64)]
    gains = shadow_gains(shadow_gamma)
    with Image.open(LUT) as image:
        palette = image.convert("RGB").load()
    pixels = source.convert("RGB").load()
    width = (source.width + pitch - 1) // pitch
    height = (source.height + pitch - 1) // pitch
    grid = Image.new("RGB", (width, height))
    output = grid.load()
    for y in range(height):
        sample_y = min(source.height - 1, y * pitch + pitch // 2)
        for x in range(width):
            sample_x = min(source.width - 1, x * pitch + pitch // 2)
            red, green, blue = pixels[sample_x, sample_y]
            rank = BAYER[y % 8][x % 8]
            gain = gains[max(red, green, blue)]
            if gain != 1:
                values = [curve(channel * gain, exposure, contrast) for channel in (red, green, blue)]
                r, g = axis(rank, 0.5, values[:2])
                b, = axis(rank, 0, values[2:])
                output[x, y] = palette[b * 16 + r, g]
                continue
            column = floored[rank][blue] * 16 + rounded[rank][red]
            output[x, y] = palette[column, rounded[rank][green]]
    expanded = grid.resize((width * pitch, height * pitch), Image.Resampling.NEAREST)
    return expanded.crop((0, 0, source.width, source.height))


def nearest(source):
    levels = [math.floor(value / 255 * 15 + 0.5) for value in range(256)]
    with Image.open(LUT) as image:
        palette = image.convert("RGB").load()
    table = {}
    snapped = source.convert("RGB")
    pixels = snapped.load()
    for y in range(snapped.height):
        for x in range(snapped.width):
            color = pixels[x, y]
            if color not in table:
                red, green, blue = (levels[channel] for channel in color)
                table[color] = palette[blue * 16 + red, green]
            pixels[x, y] = table[color]
    return snapped


def peak_difference(expected, actual):
    red, green, blue = ImageChops.difference(expected.convert("RGB"), actual.convert("RGB")).split()
    return ImageChops.lighter(red, ImageChops.lighter(green, blue))


def masked_difference(dithered, snapped, actual):
    if not dithered.size == snapped.size == actual.size:
        raise ValueError("Image sizes do not match.")
    off_dither = peak_difference(dithered, actual)
    off_both = ImageChops.darker(off_dither, peak_difference(snapped, actual))
    total = actual.width * actual.height
    mismatched = total - off_both.histogram()[0]
    return {"pixels": total, "mismatched": mismatched, "snapped": total - off_dither.histogram()[0] - mismatched}


def difference(expected, actual):
    if expected.size != actual.size:
        raise ValueError("Image sizes do not match.")
    delta = ImageChops.difference(expected.convert("RGB"), actual.convert("RGB"))
    red, green, blue = delta.split()
    maximum = ImageChops.lighter(red, ImageChops.lighter(green, blue))
    total = expected.width * expected.height
    return {"pixels": total, "mismatched": total - maximum.histogram()[0], "max_error": maximum.getextrema()[1]}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("--compare", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--exposure", type=float, default=0)
    parser.add_argument("--contrast", type=float, default=1)
    parser.add_argument("--shadow-gamma", type=float, default=1)
    arguments = parser.parse_args()
    with Image.open(arguments.input) as screenshot:
        reference = apply(screenshot, exposure=arguments.exposure, contrast=arguments.contrast,
                          shadow_gamma=arguments.shadow_gamma)
    if arguments.output:
        with arguments.output.open("xb") as output:
            reference.save(output, format="PNG")
    if arguments.compare:
        with Image.open(arguments.compare) as candidate:
            result = difference(reference, candidate)
        print(json.dumps(result))
        raise SystemExit(int(result["mismatched"] != 0))
