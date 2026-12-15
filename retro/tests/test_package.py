from io import BytesIO
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile, ZipInfo

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import retro_assets
import retro_install
import retro_package as package


class PackageTests(unittest.TestCase):
    def setUp(self):
        self.work = Path(self.enterContext(TemporaryDirectory())).resolve()
        self.graphics = retro_install.payload("on", preset="particles")
        self.bundle = package.content(self.graphics)
        self.dll = b"test runtime"
        self.files = {**self.bundle, package.DXGI: self.dll}
        self.pin = retro_install.sha(self.dll)

    def test_archive_is_reproducible_and_contains_a_single_mod_and_graphics_target(self):
        first = package.encode(self.files)
        self.assertEqual(first, package.encode(dict(reversed(self.files.items()))))
        self.assertEqual(package.decode(first, self.bundle, self.pin), self.files)
        self.assertNotIn("binaries/d3dcompiler_47.dll", self.files)
        self.assertTrue(all(name.startswith(("binaries/", "mods/retro/")) for name in self.files))
        self.assertNotIn("mods/mod_load_order.txt", self.files)
        for name in ("LICENSE-APACHE", "LICENSE-MIT", "NOTICE", "retro.mod", "info.json", "scripts/mods/retro/retro.lua"):
            self.assertIn("mods/retro/" + name, self.files)
        self.assertIn(rb"StartupPresetPath=.\Retro\Particles.ini", self.files[package.INI])
        self.assertIn(rb"AddonPath=.\Retro\Addons", self.files[package.INI])
        self.assertNotIn(b"DisabledAddons", self.files[package.INI])
        self.assertEqual(self.files["binaries/Retro/Particles.ini"].splitlines()[0], b"Techniques=")
        for name in ("Particles", "Materials"):
            self.assertIn(f"binaries/Retro/Addons/{name}.addon64", self.files)

    def test_rejects_tampering_and_unlisted_members_before_extraction(self):
        for name in (package.DXGI, package.INI, "mods/retro/retro.mod", "binaries/Retro/Particles.ini",
                     "mods/retro/../../extra", "binaries/retro/particles.ini", "binaries/d3dcompiler_47.dll"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                package.decode(package.encode({**self.files, name: b"unexpected"}), self.bundle, self.pin)
        with self.assertRaisesRegex(ValueError, "Unexpected files"):
            package.decode(package.encode(self.bundle), self.bundle, self.pin)
        with self.assertRaisesRegex(ValueError, "Noncanonical"):
            package.decode(package.encode(self.files) + b"extra", self.bundle, self.pin)
        self.assertFalse(list(self.work.iterdir()))

    def test_rejects_link_metadata_and_linked_archive(self):
        output = BytesIO()
        with ZipFile(output, "w") as bundle:
            for name, data in sorted(self.files.items()):
                entry = ZipInfo(name)
                entry.create_system = 3
                entry.external_attr = (0o120777 if name == package.DXGI else 0o100644) << 16
                bundle.writestr(entry, data)
        with self.assertRaisesRegex(ValueError, "Noncanonical"):
            package.decode(output.getvalue(), self.bundle, self.pin)
        path = self.work / "retro.zip"
        path.write_bytes(package.encode(self.files))
        alias = self.work / "alias.zip"
        alias.symlink_to(path)
        with self.assertRaisesRegex(ValueError, "regular"):
            package.assemble(self.graphics, None, self.work, alias)

    def test_provided_zip_skips_the_network_and_checks_the_runtime_pin(self):
        path = self.work / "retro.zip"
        path.write_bytes(package.encode(self.files))
        with patch.object(retro_assets, "obtain") as download:
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                package.assemble(self.graphics, None, self.work, path)
            with patch.object(retro_assets, "SETUP", retro_assets.SETUP._replace(dll_hash=self.pin)):
                data, files = package.assemble(self.graphics, None, self.work, path)
            self.assertEqual(data, path.read_bytes())
            self.assertEqual(files, self.files)
            download.assert_not_called()
