import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import retro_install as installer
from test_install import fixture_compilers


class EntryTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory())).resolve()
        self.folder = self.root / "script files"
        self.folder.mkdir()
        self.game = self.root / "Game Files"
        self.binaries = self.game / "binaries"
        self.binaries.mkdir(parents=True)
        self.exe = self.binaries / "Darktide.exe"
        self.exe.write_bytes(b"test file")
        self.settings = self.root / "Game Data/user_settings.config"
        self.settings.parent.mkdir()
        self.original = b"master_render_settings = {}\nrender_settings = {}\n"
        self.settings.write_bytes(self.original)
        for file in ("retro.sh", "retro.ps1"):
            shutil.copy2(ROOT / file, self.folder / file)
        wrapper = (
            "import sys\n"
            f"sys.path.insert(0, {str(ROOT)!r})\n"
            "import retro_install as app\n"
            f"app.GAME_HASH = {installer.digest(self.exe)!r}\n"
            "app.reject_running = lambda: None\n"
        )
        if "RETRO_TEST_ARCHIVES" in os.environ:
            wrapper += "app.run(sys.argv[1], sys.argv[2:])\n"
        else:
            self.compilers = self.enterContext(fixture_compilers(installer))
            wrapper += "app.retro_assets.obtain = lambda pin, *args, **kw: pin.name.encode()\n"
            wrapper += ("decode = app.retro_package.decode\n"
                        "fixture = app.retro_assets.SETUP._replace(dll_hash=app.sha(app.retro_assets.SETUP.name.encode()))\n"
                        "app.retro_package.decode = lambda data, files, pins: decode(data, files, {**pins, app.retro_package.DXGI: fixture})\n"
                        f"sys.path.insert(0, {str(Path(__file__).resolve().parent)!r})\n"
                        "from test_install import fixture_compilers\n"
                        "with fixture_compilers(app):\n"
                        "    app.run(sys.argv[1], sys.argv[2:])\n")
        (self.folder / "retro_install.py").write_text(wrapper)
        self.env = dict(os.environ, HOME=str(self.root), POWERSHELL_TELEMETRY_OPTOUT="1", POWERSHELL_UPDATECHECK="Off",
                        DOTNET_CLI_TELEMETRY_OPTOUT="1", DOTNET_CLI_HOME=str(self.root))
        self.arguments = ["--steam", str(self.game), "--config", str(self.settings),
                          "--offline", os.environ.get("RETRO_TEST_ARCHIVES", str(self.root))]
        if "RETRO_TEST_ARCHIVES" in os.environ:
            self.archive = self.root / "retro.zip"
            payload = installer.payload("on", preset="particles")
            data, _ = installer.retro_package.assemble(payload, Path(os.environ["RETRO_TEST_ARCHIVES"]), self.root)
            self.archive.write_bytes(data)
            self.arguments.extend(("--zip", str(self.archive)))

    def run_entry(self, executable):
        selected = os.environ.get("RETRO_TEST_MATERIALS")
        modes = ((selected, None),) if selected else ((None, None), ("on", "foundry"), ("off", "particles"))
        for mode, preset in modes:
            with self.subTest(materials=mode, preset=preset):
                self.exercise_mode(executable, mode, preset)

    def exercise_mode(self, executable, selected, preset):
        def invoke(*options):
            proc = subprocess.run([*executable, *self.arguments, *options], cwd=self.root, env=self.env,
                                  capture_output=True, text=True, timeout=90)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            return proc.stdout

        options = ["--materials", selected] if selected else []
        if preset:
            options.extend(["--preset", preset])
        startup = preset or installer.DEFAULT_PRESET
        mode = selected or installer.DEFAULT_MATERIALS
        self.assertIn("Plan only", invoke(*options))
        self.assertEqual(list(self.binaries.iterdir()), [self.exe])
        self.assertEqual(self.settings.read_bytes(), self.original)
        self.assertIn(f"Installed {installer.PRESETS[startup]}", invoke(*options, "--yes"))
        installed = self.binaries / "Retro" / installer.MATERIAL_FILE
        self.assertTrue(installed.is_file())
        self.assertEqual(installer.digest(installed), installer.retro_assets.MATERIALS_SHA256)
        manifest = self.binaries / "Retro/manifest.json"
        self.assertEqual(installer.digest(manifest), installer.NATIVE_PROFILES[startup, mode])
        self.assertEqual(installer.digest(manifest.parent / installer.PARTICLE_FILE), installer.retro_assets.PARTICLES_SHA256)
        for name, pin in installer.retro_assets.DXC.items():
            self.assertEqual(installer.digest(manifest.parent / name), pin.dll_hash)
        self.assertEqual((self.game / "mods/mod_load_order.txt").read_bytes(), b"retro\n")
        for name, data in installer.retro_package.mod_files().items():
            self.assertEqual((self.game / "mods/retro" / name).read_bytes(), data)
        disabled = b"DisabledAddons=Materials@Materials.addon64"
        self.assertEqual(disabled in (self.binaries / "ReShade.ini").read_bytes(), mode == "off")
        self.assertIn("already installed", invoke("--yes"))
        self.assertIn(b"fsr_quality = 0", self.settings.read_bytes())
        self.assertTrue((self.binaries / "dxgi.dll").exists())
        self.assertEqual((self.binaries / "d3dcompiler_47.dll").exists(), executable[0] == "bash")
        if "RETRO_TEST_ARCHIVES" in os.environ:
            manifest = json.loads((ROOT / "manifest.json").read_bytes())
            self.assertEqual(installer.digest(self.binaries / "dxgi.dll"), manifest["dxgi"])
            if executable[0] == "bash":
                self.assertEqual(installer.digest(self.binaries / "d3dcompiler_47.dll"), manifest["compiler"])
        self.assertIn("Plan only", invoke("--rollback"))
        self.assertTrue((self.binaries / "dxgi.dll").exists())
        self.assertIn("Rolled back", invoke("--rollback", "--yes"))
        self.assertEqual(list(self.binaries.iterdir()), [self.exe])
        self.assertEqual(list(self.game.iterdir()), [self.binaries])
        self.assertEqual(self.settings.read_bytes(), self.original)

    def test_bash(self):
        self.run_entry(["bash", str(self.folder / "retro.sh")])

    def test_powershell(self):
        self.run_entry(["pwsh", "-NoProfile", "-NonInteractive", "-File", str(self.folder / "retro.ps1")])
