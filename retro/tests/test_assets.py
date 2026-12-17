import hashlib
from io import BytesIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZIP_DEFLATED, ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import retro_assets


def digest(data):
    return hashlib.sha256(data).hexdigest()


class AssetTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.dll = b"64-bit test file"
        output = BytesIO(b"setup")
        output.seek(0, 2)
        with ZipFile(output, "w") as archive:
            archive.writestr("ReShade32.dll", b"unused")
            archive.writestr("ReShade64.dll", self.dll)
        self.data = output.getvalue()
        self.installer = self.root / retro_assets.SETUP.name
        self.installer.write_bytes(self.data)
        self.pin = retro_assets.SETUP._replace(archive_hash=digest(self.data), dll_hash=digest(self.dll))

    def test_extracts_only_a_matching_x64_dll_without_running_the_installer(self):
        with patch.object(retro_assets, "download") as network:
            self.assertEqual(retro_assets.obtain(self.pin, self.root), self.dll)
        network.assert_not_called()
        self.assertEqual(list(self.root.iterdir()), [self.installer])

    def test_checks_download_and_payload_independently(self):
        for key in ("archive_hash", "dll_hash"):
            pin = self.pin._replace(**{key: "0" * 64})
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "SHA-256"):
                retro_assets.obtain(pin, self.root)

    def test_requires_native_dx12_compiler_from_the_redist_directory(self):
        self.assertEqual(retro_assets.OVERRIDES, "d3dcompiler_47=n;dxgi=n,b")
        self.assertIn("api.nuget.org", retro_assets.COMPILER.url)
        self.assertEqual(retro_assets.COMPILER.member, "c/Redist/D3D/x64/d3dcompiler_47.dll")
        package = self.root / retro_assets.COMPILER.name
        with ZipFile(package, "w") as archive:
            archive.writestr("c/bin/x64/d3dcompiler_47.dll", b"wrong")
            archive.writestr(retro_assets.COMPILER.member, self.dll)
        pin = retro_assets.COMPILER._replace(archive_hash=digest(package.read_bytes()), dll_hash=digest(self.dll))
        self.assertEqual(retro_assets.obtain(pin, self.root), self.dll)

    def test_never_falls_back_to_network_for_a_missing_offline_source(self):
        with patch.object(retro_assets, "download") as network, self.assertRaises(FileNotFoundError):
            retro_assets.obtain(retro_assets.COMPILER, self.root)
        network.assert_not_called()

    def test_uses_a_bounded_verified_download_when_no_offline_directory_is_given(self):
        def download(command, **options):
            self.assertEqual(command[-1], self.pin.url)
            self.assertIn("--disable", command)
            self.assertIn("=https", command)
            self.assertIn(str(retro_assets.LIMIT), command)
            self.assertTrue(options["check"])
            options["stdout"].write(self.data)

        with patch.object(retro_assets.subprocess, "run", side_effect=download) as request:
            self.assertEqual(retro_assets.obtain(self.pin), self.dll)
        request.assert_called_once()

    def make_compiler_release(self, compiler=b"compiler", signer=b"signer"):
        release = self.root / retro_assets.DXCOMPILER.name
        with ZipFile(release, "w", compression=ZIP_DEFLATED) as archive:
            archive.writestr("bin\\arm64\\dxcompiler.dll", b"arm64")
            archive.writestr("bin\\x64\\dxcompiler.dll", compiler)
            archive.writestr("bin\\x64\\dxil.dll", signer)
            archive.writestr("LICENSE-MS.txt", b"terms")
        archive_hash = digest(release.read_bytes())
        return [pin._replace(archive_hash=archive_hash, dll_hash=digest(data))
                for pin, data in ((retro_assets.DXCOMPILER, compiler), (retro_assets.DXIL, signer))]

    def test_obtains_both_compiler_libraries_from_one_release_with_backslash_paths(self):
        pins = self.make_compiler_release()
        self.assertEqual(retro_assets.DXCOMPILER.name, "dxc_2026_11_26.zip")
        self.assertEqual(list(retro_assets.DXC.values()), [retro_assets.DXCOMPILER, retro_assets.DXIL])
        with patch.object(retro_assets, "download") as network:
            self.assertEqual(retro_assets.obtain_all(pins, self.root), [b"compiler", b"signer"])
        network.assert_not_called()
        mixed = [pins[0], self.pin]
        with self.assertRaisesRegex(ValueError, "one pinned archive"):
            retro_assets.obtain_all(mixed, self.root)
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            retro_assets.obtain_all([pins[0], pins[1]._replace(dll_hash="0" * 64)], self.root)

    def test_compiler_limits_admit_the_release_but_still_bound_each_member(self):
        large = bytes(retro_assets.LIMIT + 1)
        compiler, signer = self.make_compiler_release(compiler=large, signer=large)
        self.assertEqual(retro_assets.obtain(compiler, self.root), large)
        with self.assertRaisesRegex(ValueError, "library size"):
            retro_assets.obtain(signer, self.root)
        with self.assertRaisesRegex(ValueError, "library size"):
            retro_assets.obtain(compiler._replace(dll_limit=retro_assets.LIMIT), self.root)
        with self.assertRaisesRegex(ValueError, "size limit"):
            retro_assets.obtain(compiler._replace(archive_limit=1024), self.root)
        self.assertEqual(retro_assets.SETUP.archive_limit, retro_assets.LIMIT)
        self.assertGreater(retro_assets.COMPILER.archive_limit, retro_assets.DXCOMPILER.archive_limit)
