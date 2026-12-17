from pathlib import Path
import re
import shutil
import subprocess
from tempfile import TemporaryDirectory
import unittest


ROOT = Path(__file__).resolve().parents[1]
COMPILER = shutil.which("clang++") or shutil.which("g++")


class ParticleTests(unittest.TestCase):
    @unittest.skipUnless(COMPILER, "C++20 compiler required")
    def test_particle_signatures_and_load_order(self):
        with TemporaryDirectory() as folder:
            for name in ("particle_signature", "particle_update", "mod_order", "patch_backlog", "quiet_gate", "hud_mode", "mod_settings"):
                with self.subTest(name=name):
                    target = Path(folder) / name
                    subprocess.run([COMPILER, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "native",
                                    ROOT / "tests" / f"{name}.cpp", "-o", target], check=True)
                    subprocess.run([target], check=True)

    @unittest.skipUnless(shutil.which("luajit"), "LuaJIT required")
    def test_mod_options_offer_exactly_the_settings_the_add_ons_read(self):
        result = subprocess.run(["luajit", ROOT / "tests/mod_options.lua", f"{ROOT / 'mods'}/"],
                                check=True, capture_output=True, text=True)
        self.assertEqual(result.stdout, "mod options ok\n")
        data = (ROOT / "mods/retro/scripts/mods/retro/retro_data.lua").read_text()
        offered = set(re.findall(r'setting_id = "(\w+)"', data)) | set(re.findall(r'cell\("(\w+)"', data))
        read = set(re.findall(r'key == "(\w+)"', (ROOT / "native/mod_settings.hpp").read_text()))
        self.assertEqual(offered, read)
        self.assertIn('value = "clean"', data)

    @unittest.skipUnless(shutil.which("bash"), "Linux cross-build only")
    def test_build_plan_selects_only_the_particle_addon(self):
        with TemporaryDirectory() as folder:
            target = Path(folder) / "module"
            result = subprocess.run(["bash", ROOT / "native/build_materials.sh", "--particles", target],
                                    check=True, capture_output=True, text=True)
            self.assertIn("Particles.addon64", result.stdout)
            self.assertNotIn("Materials.addon64", result.stdout)
            self.assertFalse(target.exists())
