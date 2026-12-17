from pathlib import Path
import math
import os
import re
import shutil
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from palette_reference import BAYER


ROOT = Path(__file__).resolve().parents[1]
COMPILER = shutil.which("clang++") or shutil.which("g++")
DXC = Path(os.environ["RETRO_DXC_BIN"]) / "dxc" if "RETRO_DXC_BIN" in os.environ else shutil.which("dxc")
COLOUR_SHADER = """
float4 main(float4 position : SV_Position, float4 colour : COLOR0) : SV_Target
{
    return colour;
}
"""
INSTRUCTION = re.compile(r"^  (%[\w.]+) = (.*?)\s*(?:;.*)?$")
STORE = re.compile(r"^  call void @dx\.op\.storeOutput\.f32\(i32 5, i32 0, i32 0, i8 ([0-3]), float ([^)]+)\)")
CALL = re.compile(r"^call \S+ @dx\.op\.(\w+)\.\w+\((.*)\)$")
CAST = re.compile(r"^(fptosi|uitofp|sitofp) \w+ (\S+) to \w+$")
SELECT = re.compile(r"^select i1 (\S+), float (\S+), float (\S+)$")
COMPARE = re.compile(r"^fcmp (?:fast )?(\w+) float (\S+), (\S+)$")
ARITHMETIC = re.compile(r"^(fadd|fsub|fmul|fdiv|and|or|xor|shl|lshr) (?:fast |nuw |nsw )*(?:float|i32|i1) (\S+), (\S+)$")
QUAD = ((0, 0), (1, 0), (0, 1), (1, 1))


def single(value):
    return struct.unpack("<f", struct.pack("<f", value))[0] if math.isfinite(value) else value


def literal(text):
    if text.startswith("0x"):
        return single(struct.unpack(">d", bytes.fromhex(text[2:]))[0])
    if text in ("true", "false"):
        return text == "true"
    return float(text) if any(mark in text for mark in ".en") else int(text)


def derivative(lanes, opcode):
    if opcode in (83, 84):
        step = (1, 0) if opcode == 83 else (2, 0)
        return [lanes[step[0]] - lanes[step[1]]] * 4
    if opcode == 85:
        return [lanes[1] - lanes[0], lanes[1] - lanes[0], lanes[3] - lanes[2], lanes[3] - lanes[2]]
    return [lanes[2] - lanes[0], lanes[3] - lanes[1], lanes[2] - lanes[0], lanes[3] - lanes[1]]


def divide(left, right):
    if right == 0:
        return math.nan if left == 0 else math.copysign(math.inf, left)
    return left / right


def execute(text, origin, inputs, require_finite=False):
    values = {}

    def read(token):
        return values[token] if token.startswith("%") else [literal(token)] * 4

    def lane_wise(function, *arguments):
        return [function(*parts) for parts in zip(*arguments)]

    unary = {6: abs, 27: math.floor, 21: lambda value: single(2 ** value), 23: lambda value: single(math.log2(value))}
    compare = {"ogt": lambda a, b: a > b, "oge": lambda a, b: a >= b, "olt": lambda a, b: a < b, "ole": lambda a, b: a <= b}
    arithmetic = {"fadd": lambda a, b: single(a + b), "fsub": lambda a, b: single(a - b), "fmul": lambda a, b: single(a * b),
                  "fdiv": lambda a, b: single(divide(a, b)), "and": lambda a, b: a & b, "or": lambda a, b: a | b,
                  "xor": lambda a, b: a ^ b, "shl": lambda a, b: a << b, "lshr": lambda a, b: a >> b}
    outputs = [None] * 4
    body = text[text.index("define void @"):]
    for line in body.splitlines()[1:]:
        if line == "}":
            break
        store = STORE.match(line)
        if store:
            outputs[int(store.group(1))] = read(store.group(2))
            continue
        found = INSTRUCTION.match(line)
        if not found:
            continue
        name, right = found.groups()
        call = CALL.match(right)
        cast = CAST.match(right)
        select = SELECT.match(right)
        comparison = COMPARE.match(right)
        operation = ARITHMETIC.match(right)
        if call:
            family, arguments = call.group(1), [part.split(" ")[-1] for part in call.group(2).split(", ")]
            opcode = int(arguments[0])
            if family == "loadInput":
                element, channel = int(arguments[1]), int(arguments[3])
                values[name] = [single(inputs(element, channel, origin[0] + dx + 0.5, origin[1] + dy + 0.5)) for dx, dy in QUAD]
            elif family == "unary" and opcode in (83, 84, 85, 86):
                values[name] = [single(value) for value in derivative(read(arguments[1]), opcode)]
            elif family == "unary":
                values[name] = lane_wise(unary[opcode], read(arguments[1]))
            elif family == "binary" and opcode in (35, 36):
                values[name] = lane_wise(max if opcode == 35 else min, read(arguments[1]), read(arguments[2]))
            else:
                raise AssertionError(f"unsupported call: {right}")
        elif cast:
            convert = (lambda value: int(value)) if cast.group(1) == "fptosi" else (lambda value: single(float(value)))
            values[name] = lane_wise(convert, read(cast.group(2)))
        elif select:
            values[name] = lane_wise(lambda chosen, left, right: left if chosen else right, *map(read, select.groups()))
        elif comparison:
            values[name] = lane_wise(compare[comparison.group(1)], read(comparison.group(2)), read(comparison.group(3)))
        elif operation:
            values[name] = lane_wise(arithmetic[operation.group(1)], read(operation.group(2)), read(operation.group(3)))
        else:
            raise AssertionError(f"unsupported instruction: {right}")
        if require_finite and not all(math.isfinite(value) for value in values[name]):
            raise AssertionError(f"non-finite intermediate: {name}")
    return [tuple(outputs[channel][lane] for channel in range(4)) for lane in range(4)]


def expected(colour, mode, threshold, floor, grid):
    peak = max(*colour[:3], 0.0)
    glow = peak / (peak + 1)
    cover = max(colour[3], glow) if mode == "premultiplied" else glow
    dense = cover * 100 >= floor
    lit = dense and cover > threshold
    channels = 4 if mode == "premultiplied" else 3
    result = []
    for channel in range(4):
        if channel >= channels:
            result.append(colour[channel])
            continue
        smooth = colour[channel] if dense else 0.0
        door = max(colour[channel], 0.0) / cover if lit else 0.0
        result.append((smooth * (100 - grid) + door * grid) / 100)
    return tuple(result)


@unittest.skipUnless(COMPILER, "C++20 compiler required")
class TransparencyGridTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = TemporaryDirectory()
        cls.driver = Path(cls.folder.name) / "particle_dither"
        subprocess.run([COMPILER, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "native",
                        ROOT / "tests/particle_dither.cpp", "-o", cls.driver], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def patch(self, listing, mode, cell, floor, *grid):
        return subprocess.run([self.driver, listing, mode, str(cell), str(floor), *map(str, grid)], capture_output=True,
                              text=True)

    def colour_listing(self):
        if not DXC or not Path(DXC).is_file():
            self.skipTest("DXC required on PATH or in RETRO_DXC_BIN")
        folder = Path(self.folder.name)
        listing = folder / "colour.ll"
        if listing.is_file():
            return listing
        environment = {**os.environ, "LD_LIBRARY_PATH": str(Path(DXC).resolve().parents[1] / "lib")}
        (folder / "colour.hlsl").write_text(COLOUR_SHADER)
        subprocess.run([DXC, "-T", "ps_6_0", "-E", "main", "-Fo", folder / "colour.bin", folder / "colour.hlsl"],
                       env=environment, check=True, stdout=subprocess.DEVNULL)
        listing.write_text(subprocess.run([DXC, "-dumpbin", folder / "colour.bin"], env=environment, check=True,
                                          capture_output=True, text=True).stdout)
        return listing

    def variant(self, *arguments):
        return subprocess.run([self.driver, "--variant", *map(str, arguments)], capture_output=True, text=True,
                              check=True).stdout.strip()

    def test_full_grid_keeps_the_rc11_cache_names_and_weaker_grids_get_their_own(self):
        for mode, cell, rate, floor in (("premultiplied", 4, 4, 0), ("additive", 8, 4, 25), ("premultiplied", 9, 1, 0)):
            self.assertEqual(self.variant(mode, cell, rate, floor), self.variant(mode, cell, rate, floor, 100))
        self.assertEqual(self.variant("premultiplied", 4, 4, 0, 100), "pre-screen-door-1")
        self.assertEqual(self.variant("additive", 8, 4, 25, 100), "add-f25-c8-screen-door-2")
        names = {self.variant(mode, cell, 4, floor, grid)
                 for mode in ("premultiplied", "additive") for cell in (4, 8) for floor in (0, 25)
                 for grid in (0, 25, 50, 100)}
        self.assertEqual(len(names), 2 * 2 * 2 * 4)
        self.assertEqual(self.variant("premultiplied", 8, 4, 25, 50), "pre-f25-g50-c8-screen-door-2")

    def rendered(self, listing, mode, cell, floor, grid, colour):
        result = self.patch(listing, mode, cell, floor, grid)
        self.assertEqual(result.returncode, 0, (mode, cell, floor, grid))
        size = cell or 1
        pixels = []
        for row in range(0, 8 * size, max(size, 2)):
            for column in range(0, 8 * size, max(size, 2)):
                lanes = execute(result.stdout, (column, row),
                                lambda element, channel, x, y: colour[channel] if element else (x, y, 0.0, 1.0)[channel],
                                require_finite=grid < 100)
                for (dx, dy), output in zip(QUAD, lanes):
                    x, y = (column + dx) // size, (row + dy) // size
                    pixels.append((x, y, output))
        return pixels

    def test_executed_grid_mixes_the_original_and_the_screen_door_at_every_pixel(self):
        listing = self.colour_listing()
        colours = {"premultiplied": ((0.15, 0.1, 0.05, 0.5), (0.03, 0.02, 0.01, 0.12), (2.0, 1.0, 0.5, 0.25), (0.0,) * 4),
                   "additive": ((1.0, 0.5, 0.0, 0.7), (0.1, 0.05, 0.0, 1.0), (-0.5, 0.6, 0.2, 1.0), (0.0,) * 4)}
        for mode in ("premultiplied", "additive"):
            for cell in (0, 8):
                for floor in (0, 25):
                    for grid in (0, 25, 50, 75, 100):
                        for colour in colours[mode]:
                            for x, y, output in self.rendered(listing, mode, cell, floor, grid, colour):
                                threshold = (BAYER[y % 8][x % 8] + 0.5) / 64
                                reference = expected(colour, mode, threshold, floor, grid)
                                case = (mode, cell, floor, grid, colour, x, y, output, reference)
                                self.assertTrue(all(math.isfinite(channel) for channel in output), case)
                                for found, wanted in zip(output, reference):
                                    self.assertLessEqual(abs(found - wanted), 1e-5 * max(1.0, abs(wanted)), case)

    def test_full_grid_writes_the_rc11_ir_and_out_of_range_grids_are_refused(self):
        listing = self.colour_listing()
        for mode in ("premultiplied", "additive"):
            for cell, floor in ((0, 0), (0, 25), (3, 0), (8, 25), (16, 0)):
                rc11 = self.patch(listing, mode, cell, floor)
                full = self.patch(listing, mode, cell, floor, 100)
                self.assertEqual((rc11.returncode, full.returncode), (0, 0), (mode, cell, floor))
                self.assertEqual(full.stdout, rc11.stdout, (mode, cell, floor))
                for grid in (0, 50):
                    self.assertNotEqual(self.patch(listing, mode, cell, floor, grid).stdout, rc11.stdout, (mode, cell, floor, grid))
                self.assertEqual(self.patch(listing, mode, cell, floor, 101).returncode, 3, (mode, cell, floor))
        self.assertEqual(self.patch(listing, "premultiplied", 17, 0, 50).returncode, 3)
        self.assertEqual(self.patch(listing, "premultiplied", 0, 91, 50).returncode, 3)

    def test_every_grid_keeps_the_average_blend_and_the_hue_of_each_pixel(self):
        listing = self.colour_listing()
        background = (0.2, 0.4, 0.6)
        for mode, colour in (("premultiplied", (0.15, 0.1, 0.05, 0.5)), ("premultiplied", (0.06, 0.12, 0.03, 0.3)),
                             ("additive", (0.6, 0.3, 0.1, 0.7))):
            exact = [colour[channel] + (1 - colour[3] if mode == "premultiplied" else 1) * background[channel]
                     for channel in range(3)]
            for grid in (0, 25, 50, 75, 100):
                pixels = [output for _, _, output in self.rendered(listing, mode, 0, 0, grid, colour)]
                for output in pixels:
                    if mode == "premultiplied" and output[3] > 0:
                        hue = [output[channel] / output[3] for channel in range(3)]
                        self.assertEqual([round(value, 5) for value in hue],
                                         [round(colour[channel] / colour[3], 5) for channel in range(3)], (grid, output))
                    if mode == "additive":
                        self.assertEqual(output[3], single(colour[3]))
                coverage = [output[3] if mode == "premultiplied" else 0.0 for output in pixels]
                blended = [sum(output[channel] + (1 - alpha) * background[channel] for output, alpha in zip(pixels, coverage))
                           / len(pixels) for channel in range(3)]
                for found, wanted in zip(blended, exact):
                    self.assertLessEqual(abs(found - wanted), wanted * grid / 100 / 32 + 1e-5, (mode, colour, grid))


if __name__ == "__main__":
    unittest.main()
