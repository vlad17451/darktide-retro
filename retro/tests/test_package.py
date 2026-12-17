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
        self.compiler = package.PROFILE + "Addons/dxcompiler.dll"
        self.signer = package.PROFILE + "Addons/dxil.dll"
        self.runtime = {package.DXGI: self.dll, self.compiler: b"test compiler", self.signer: b"test signer"}
        self.files = {**self.bundle, **self.runtime}
        self.pin = {name: library._replace(dll_hash=retro_install.sha(self.runtime[name]))
                    for name, library in package.libraries().items()}

    def test_archive_is_reproducible_and_contains_a_single_mod_and_graphics_target(self):
        first = package.encode(self.files)
        self.assertEqual(first, package.encode(dict(reversed(self.files.items()))))
        self.assertEqual(package.decode(first, self.bundle, self.pin), self.files)
        self.assertNotIn("binaries/d3dcompiler_47.dll", self.files)
        self.assertTrue(all(name.startswith(("binaries/", "mods/retro/")) for name in self.files))
        self.assertNotIn("mods/mod_load_order.txt", self.files)
        for name in ("LICENSE-APACHE", "LICENSE-MIT", "LICENSE-DXC-MS", "NOTICE", "retro.mod", "info.json", "scripts/mods/retro/retro.lua",
                     "scripts/mods/retro/retro_data.lua", "scripts/mods/retro/retro_localization.lua"):
            self.assertIn("mods/retro/" + name, self.files)
        self.assertIn(rb"StartupPresetPath=.\Retro\Particles.ini", self.files[package.INI])
        self.assertIn(rb"AddonPath=.\Retro\Addons", self.files[package.INI])
        self.assertNotIn(b"DisabledAddons", self.files[package.INI])
        self.assertEqual(self.files["binaries/Retro/Particles.ini"].splitlines()[0], b"Techniques=PaletteDither@PaletteDither.fx")
        for name in ("Particles", "Materials"):
            self.assertIn(f"binaries/Retro/Addons/{name}.addon64", self.files)
        self.assertEqual(set(package.libraries()), {package.DXGI, self.compiler, self.signer})

    def test_shader_compiler_is_pinned_to_the_official_x64_release(self):
        libraries = package.libraries()
        compiler, signer = libraries[self.compiler], libraries[self.signer]
        release = "https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip"
        for library in (compiler, signer):
            self.assertEqual(library.url, release)
            self.assertEqual(library.archive_hash, "c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113")
            self.assertGreaterEqual(library.archive_limit, 32522444)
        self.assertEqual(compiler.member, "bin/x64/dxcompiler.dll")
        self.assertEqual(compiler.dll_hash, "518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238")
        self.assertEqual(signer.member, "bin/x64/dxil.dll")
        self.assertEqual(signer.dll_hash, "5f85c590a2580c261c8969d1667b8ffeb9bd4bb4e983e067ec880ae4e7039b85")
        self.assertGreaterEqual(compiler.dll_limit, 22462304)
        self.assertGreaterEqual(signer.dll_limit, 2070824)
        self.assertGreaterEqual(package.ARCHIVE_LIMIT, 31 * 1024 * 1024)
        self.assertEqual(libraries[package.DXGI].dll_limit, retro_assets.LIMIT)

    def test_only_the_shader_compiler_may_exceed_the_member_limit(self):
        large = bytes(retro_assets.LIMIT + 1)
        pins = {**self.pin, self.compiler: self.pin[self.compiler]._replace(dll_hash=retro_install.sha(large))}
        files = {**self.files, self.compiler: large}
        self.assertEqual(package.decode(package.encode(files), self.bundle, pins), files)
        for name in (package.DXGI, self.signer):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "size"):
                oversized = {**pins, name: pins[name]._replace(dll_hash=retro_install.sha(large))}
                package.decode(package.encode({**files, name: large}), self.bundle, oversized)
        limited = {**pins, self.compiler: pins[self.compiler]._replace(dll_limit=retro_assets.LIMIT)}
        with self.assertRaisesRegex(ValueError, "size"):
            package.decode(package.encode(files), self.bundle, limited)
        with patch.object(package, "ARCHIVE_LIMIT", retro_assets.LIMIT):
            with self.assertRaisesRegex(ValueError, "Oversized"):
                package.decode(package.encode(files), self.bundle, pins)

    def test_assemble_places_the_obtained_compiler_beside_the_addons(self):
        def obtain_all(pins, offline, *, work):
            self.assertEqual(pins, tuple(retro_assets.DXC.values()))
            return [self.runtime[self.compiler], self.runtime[self.signer]]

        with patch.object(retro_assets, "obtain", return_value=self.dll), \
                patch.object(retro_assets, "obtain_all", side_effect=obtain_all) as compilers, \
                patch.object(package, "libraries", return_value=self.pin):
            data, files = package.assemble(self.graphics, self.work, self.work)
        compilers.assert_called_once()
        self.assertEqual(files, self.files)
        self.assertEqual(data, package.encode(self.files))

    def test_rejects_tampering_and_unlisted_members_before_extraction(self):
        for name in (package.DXGI, package.INI, "mods/retro/retro.mod", "binaries/Retro/Particles.ini", self.compiler, self.signer,
                     "mods/retro/../../extra", "binaries/retro/particles.ini", "binaries/d3dcompiler_47.dll"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                package.decode(package.encode({**self.files, name: b"unexpected"}), self.bundle, self.pin)
        with self.assertRaisesRegex(ValueError, "Unexpected files"):
            package.decode(package.encode(self.bundle), self.bundle, self.pin)
        for name in self.runtime:
            with self.subTest(missing=name), self.assertRaisesRegex(ValueError, "Unexpected files"):
                package.decode(package.encode({key: value for key, value in self.files.items() if key != name}), self.bundle, self.pin)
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
            with patch.object(package, "libraries", return_value=self.pin):
                data, files = package.assemble(self.graphics, None, self.work, path)
            self.assertEqual(data, path.read_bytes())
            self.assertEqual(files, self.files)
            download.assert_not_called()
