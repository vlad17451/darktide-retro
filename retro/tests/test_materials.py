import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch


NATIVE = Path(__file__).resolve().parents[1] / "native"
COMPILER = shutil.which("clang++") or shutil.which("g++")
sys.path.insert(0, str(NATIVE))
import material_programs


class MaterialProgramTests(unittest.TestCase):
    def setUp(self):
        self.output = Path(self.enterContext(TemporaryDirectory()))
        self.sources = json.loads((NATIVE / "materials.json").read_bytes())

    def test_public_table_contains_only_the_four_geometric_shaders(self):
        with patch.object(material_programs, "compile_shader") as compiler, \
                patch.object(material_programs, "compile_template", return_value=""):
            material_programs.generate("compiler", self.output)
        table = (self.output / "materials.inc").read_text()
        programs = (self.output / "programs.h").read_text()
        self.assertEqual(set(self.sources), {"skin", "wrap", "walker", "terrain"})
        self.assertEqual(compiler.call_count, 8)
        self.assertNotIn("mark_", table + programs)
        for name, fields in self.sources.items():
            entry = "shade_" + name
            compiler.assert_any_call("compiler", self.output, NATIVE / f"retro_{name}.hlsl", entry)
            compiler.assert_any_call("compiler", self.output, NATIVE / f"retro_{name}.hlsl", entry, nearest=True)
            self.assertIn(f'#include "{entry}.h"', programs)
            self.assertIn(f'#include "{entry}_pixels.h"', programs)
            self.assertIn(f'{{{entry}_pixels, sizeof({entry}_pixels)}}, {entry}_reads', table)
            pixel, vertex = fields["shaders"]
            self.assertIn(f'"{pixel}", "{vertex}", 7, ', table)
            self.assertTrue((NATIVE / f"retro_{name}.hlsl").is_file())

    def test_probes_use_only_their_original_programs(self):
        (self.output / "retro_materials.json").write_text("{}")
        with patch.object(material_programs, "compile_shader") as compiler:
            material_programs.generate("compiler", self.output, self.output)
        self.assertEqual(compiler.call_count, 4)
        self.assertNotIn("_pixels", (self.output / "programs.h").read_text())
        self.assertNotIn("_reads", (self.output / "materials.inc").read_text())

    @unittest.skipUnless(COMPILER, "C++20 compiler required")
    def test_live_material_switches_and_rgb_only_patch(self):
        target = self.output / "nearest"
        subprocess.run([COMPILER, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", NATIVE,
                        NATIVE.parent / "tests/nearest.cpp", "-o", target], check=True)
        subprocess.run([target], check=True)

    @unittest.skipUnless(shutil.which("dxc"), "DXC required")
    def test_nearest_color_reads_leave_fabric_alpha_and_all_seven_targets(self):
        material_programs.generate("dxc", self.output)
        for name in self.sources:
            layers = 3 if name == "terrain" else 1
            for pixels in (True, False):
                with self.subTest(material=name, pixels=pixels):
                    suffix = "_pixels" if pixels else ""
                    shader = (self.output / f"shade_{name}{suffix}.h").read_text()
                    self.assertEqual(shader.count("call %dx.types.ResRet.f32 @dx.op.textureLoad."), layers if pixels else 0)
                    biased = shader.count("call %dx.types.ResRet.f32 @dx.op.sampleBias.")
                    self.assertEqual(biased, int(name == "wrap") if pixels else layers)
                    self.assertEqual("call void @dx.op.discard" in shader, name == "wrap")
                    for target in range(7):
                        self.assertIn(f"call void @dx.op.storeOutput.f32(i32 5, i32 {target},", shader)

    def test_incomplete_shader_identities_and_wrong_attachments_are_rejected(self):
        item = self.sources["terrain"]
        for change in ({"sizes": [0, 10]}, {"sizes": [1, False]}, {"shaders": ["x" * 64, "0" * 64]},
                       {"shaders": ["0" * 64, "a" * 32]}, {"shaders": ["0" * 64]}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                material_programs.record("ground", {**item, **change}, "shade_ground", 7)
        with self.assertRaises(ValueError):
            material_programs.record("ground", item, "shade_ground", 2)
        with self.assertRaises(ValueError):
            material_programs.record("../ground", item, "shade_ground", 7)

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux cross-build only.")
    def test_build_plan_and_wrong_offline_archive_never_create_a_library(self):
        script = NATIVE / "build_materials.sh"
        destination = self.output / "new build"
        result = subprocess.run([script, destination], cwd=self.output, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--yes", result.stdout)
        self.assertFalse(destination.exists())
        (self.output / "reshade-api.tar.gz").write_bytes(b"unverified")
        result = subprocess.run([script, "--yes", destination, "--offline", self.output],
                                cwd=self.output, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((destination / "Materials.addon64").exists())
