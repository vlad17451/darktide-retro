import hashlib
from pathlib import Path
import sys
import unittest

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import palette_reference


class PaletteTests(unittest.TestCase):
    def test_default_uses_only_the_original_grade_and_neutral_shadow_controls(self):
        root = palette_reference.LUT.parents[1]
        preset = (root / "Foundry.ini").read_text()
        self.assertEqual(preset.splitlines()[0], "Techniques=Foundry@Foundry.fx")
        neutral, optional = preset.split("[PaletteDither.fx]")
        self.assertIn("[Foundry.fx]\nExposure=0.000000\nContrast=1.000000\nShadowGamma=1.000000", neutral)
        self.assertIn("Exposure=2.000000\nContrast=1.125000", optional)
        self.assertIn("float3(15.0, 19.0, 15.0)", (root / "Shaders/Foundry.fx").read_text())
        for shader in ("Foundry", "PaletteDither"):
            self.assertIn("RetroSample", (root / f"Shaders/{shader}.fx").read_text())

    def test_particles_preset_dithers_every_native_pixel_with_the_one_stop_curve(self):
        root = palette_reference.LUT.parents[1]
        preset = (root / "Particles.ini").read_text()
        self.assertEqual(preset.splitlines()[0], "Techniques=PaletteDither@PaletteDither.fx")
        self.assertIn("[PaletteDither.fx]\nExposure=1.000000\nContrast=1.125000\nShadowGamma=1.000000", preset)
        self.assertIn("#define RETRO_PITCH 1u", (root / "Shaders/PaletteDither.fx").read_text())
        source = Image.new("RGB", (16, 16), (120, 120, 120))
        actual = palette_reference.apply(source, 1, exposure=1, contrast=1.125)
        self.assertEqual(actual.crop((0, 0, 8, 8)).tobytes(), actual.crop((8, 8, 16, 16)).tobytes())
        self.assertGreater(len(actual.crop((0, 0, 8, 8)).getcolors()), 1)

    def test_original_table(self):
        lut = palette_reference.LUT
        self.assertEqual(hashlib.sha256(lut.read_bytes()).hexdigest(),
                         "7489b9326f337e63b040e2a83d220a257803f5ac716e5d8bf095b4f8ab86d7ed")
        with Image.open(lut) as table:
            self.assertEqual(table.size, (256, 16))
            self.assertEqual(len(table.getcolors(4096)), 4096)

    def test_first_cell_rounds_red_and_green_at_half_but_floors_blue(self):
        source = Image.new("RGB", (2, 2), (8, 24, 15))
        result = palette_reference.apply(source, 2)
        with Image.open(palette_reference.LUT) as table:
            self.assertEqual(result.getcolors(), [(4, table.getpixel((1, 2))[:3])])

    def test_coarse_bayer_repeats_every_eight_cells(self):
        source = Image.new("RGB", (32, 32), (120, 120, 120))
        actual = palette_reference.apply(source, 2)
        self.assertEqual(actual.crop((0, 0, 16, 16)).tobytes(), actual.crop((16, 16, 32, 32)).tobytes())
        self.assertNotEqual(actual.getpixel((0, 0)), actual.getpixel((2, 0)))
        self.assertEqual(palette_reference.difference(actual, actual)["mismatched"], 0)
        changed = actual.copy()
        changed.putpixel((0, 1), (0, 0, 0))
        self.assertEqual(palette_reference.difference(actual, changed)["mismatched"], 1)

    def test_all_ranks_follow_the_source_bayer_matrix(self):
        def quadrant(x, y):
            return ((x ^ y) & 1) * 2 + (y & 1)

        for y in range(8):
            for x in range(8):
                rank = sum(quadrant(x >> bit, y >> bit) << (4 - 2 * bit) for bit in range(3))
                self.assertEqual(rank, palette_reference.BAYER[y][x])

    def test_curve_is_neutral_at_zero_stops_and_unit_contrast(self):
        for value in range(256):
            self.assertEqual(palette_reference.curve(value, 0, 1), value / 255)
        self.assertEqual(palette_reference.curve(0, 2, 1.125), 0)
        self.assertEqual(palette_reference.curve(255, 2, 1.125), 1)
        self.assertGreater(palette_reference.curve(25, 2, 1.125), 25 / 255)
        dark = Image.new("RGB", (16, 16), (18, 21, 9))
        self.assertNotEqual(palette_reference.apply(dark).tobytes(),
                            palette_reference.apply(dark, exposure=2, contrast=1.125).tobytes())

    def test_shadow_gamma_preserves_black_hue_and_highlights(self):
        gain = palette_reference.shadow_gains(0.8)
        self.assertGreater(gain[22], 1)
        self.assertEqual(gain[130:], [1] * 126)
        for color in ((0, 0, 0), (135, 7, 55), (255, 255, 255)):
            source = Image.new("RGB", (32, 32), color)
            control = palette_reference.apply(source, 2)
            lifted = palette_reference.apply(source, 2, shadow_gamma=0.8)
            self.assertEqual(control.tobytes(), lifted.tobytes())
        dark = Image.new("RGB", (32, 32), (18, 21, 9))
        self.assertNotEqual(palette_reference.apply(dark, 2).tobytes(),
                            palette_reference.apply(dark, 2, shadow_gamma=0.8).tobytes())

    def test_gui_pixels_snap_to_the_nearest_lattice_colour_without_noise(self):
        source = Image.new("RGB", (16, 16), (120, 120, 120))
        source.paste((8, 24, 25), (0, 0, 16, 8))
        snapped = palette_reference.nearest(source)
        with Image.open(palette_reference.LUT) as table:
            self.assertEqual(snapped.crop((0, 0, 16, 8)).getcolors(), [(128, table.getpixel((1 * 16 + 0, 1))[:3])])
            self.assertEqual(snapped.crop((0, 8, 16, 16)).getcolors(), [(128, table.getpixel((7 * 16 + 7, 7))[:3])])
        dithered = palette_reference.apply(source, 1, exposure=1, contrast=1.125)
        self.assertGreater(len(dithered.crop((0, 8, 16, 16)).getcolors()), 1)

    def test_masked_difference_accepts_dithered_scene_with_snapped_gui(self):
        source = Image.new("RGB", (16, 16), (120, 120, 120))
        dithered = palette_reference.apply(source, 1, exposure=1, contrast=1.125)
        snapped = palette_reference.nearest(source)
        presented = dithered.copy()
        presented.paste(snapped.crop((0, 0, 4, 2)), (0, 0))
        result = palette_reference.masked_difference(dithered, snapped, presented)
        expected_snapped = sum(dithered.getpixel((x, y)) != snapped.getpixel((x, y)) for x in range(4) for y in range(2))
        self.assertEqual(result, {"pixels": 256, "mismatched": 0, "snapped": expected_snapped})
        self.assertGreater(expected_snapped, 0)
        presented.putpixel((15, 15), (1, 2, 3))
        self.assertEqual(palette_reference.masked_difference(dithered, snapped, presented)["mismatched"], 1)
