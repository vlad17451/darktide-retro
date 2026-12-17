from contextlib import contextmanager, redirect_stdout
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import retro_install as installer


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def snapshot(root):
    return {str(path.relative_to(root)): path.read_bytes() if path.is_file() else None for path in root.rglob("*")}


@contextmanager
def fixture_compilers(app):
    assets = app.retro_assets
    fixtures = {name: pin._replace(dll_hash=app.sha(pin.member.encode())) for name, pin in assets.DXC.items()}
    verify = assets.verify

    def accept_native_manifest(data, pin, name):
        return data if name == "native manifest" else verify(data, pin, name)

    with patch.dict(assets.DXC, fixtures):
        with patch.object(assets, "verify", accept_native_manifest):
            profiles = {key: app.sha(app.payload(key[1], preset=key[0])["manifest.json"]) for key in app.NATIVE_PROFILES}
        obtain_all = patch.object(assets, "obtain_all", side_effect=lambda pins, *args, **kw: [pin.member.encode() for pin in pins])
        with patch.dict(app.NATIVE_PROFILES, profiles), obtain_all as compilers:
            yield compilers


class InstallerTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory())).resolve()
        self.steam = self.root / "steamapps/common/Game Files"
        self.private = self.root / "private copy"
        self.config = self.root / "steamapps/compatdata/1361210" / installer.PROTON / installer.SETTINGS
        self.original = b"master_render_settings = {}\r\nrender_settings = { bloom_enabled = true }\r\n"
        write(self.config, self.original)
        self.exe = b"fixture"
        write(self.steam / "binaries/Darktide.exe", self.exe)
        self.enterContext(patch.object(installer, "GAME_HASH", hashlib.sha256(self.exe).hexdigest()))
        decode = installer.retro_package.decode
        fixture = installer.retro_assets.SETUP._replace(dll_hash=installer.sha(installer.retro_assets.SETUP.member.encode()))
        self.enterContext(patch.object(installer.retro_package, "decode", side_effect=lambda data, expected, pins: decode(
            data, expected, {**pins, installer.retro_package.DXGI: fixture})))
        self.assets = self.enterContext(patch.object(installer.retro_assets, "obtain",
                                                     side_effect=lambda pin, *args, **kw: pin.member.encode()))
        self.enterContext(patch.object(installer, "reject_running"))
        if not installer.RELEASE.exists():
            folder = self.root / "release"
            self.enterContext(patch.object(installer, "RELEASE", folder))
            pins = (installer.PROFILE_HASH, *installer.MATERIAL_PROFILES.values(), *installer.NATIVE_PROFILES.values())
            code = "\n".join(pins).encode()
            for platform, name in installer.LAUNCHERS.items():
                write(folder / name, code)
                self.enterContext(patch.dict(installer.CURRENT_LAUNCHERS, {platform: installer.sha(code)}))
        self.released_profiles = dict(installer.NATIVE_PROFILES)
        self.compilers = self.enterContext(fixture_compilers(installer))
        self.args = ["--steam", str(self.steam)]

    def run_plan(self, *args, platform="linux"):
        capture = io.StringIO()
        with redirect_stdout(capture):
            installer.run(platform, [*self.args, *args])
        return capture.getvalue()

    def test_plan_does_not_download_or_write_and_every_run_restores_exactly(self):
        before = snapshot(self.root)
        plan = self.run_plan()
        self.assertIn("640", plan)
        self.assertIn("d3dcompiler_47", plan)
        self.assertIn("Start with Particles", plan)
        self.assets.assert_not_called()
        self.assertEqual(before, snapshot(self.root))
        installed = self.run_plan("--yes")
        self.assertIn('WINEDLLOVERRIDES="d3dcompiler_47=n;dxgi=n,b" %command%', installed)
        binaries = self.steam / "binaries"
        self.assertTrue((binaries / "dxgi.dll").is_file())
        self.assertTrue((binaries / "d3dcompiler_47.dll").is_file())
        self.assertTrue((binaries / "Retro/Shaders/PaletteDither.fx").is_file())
        self.assertIn(r"PresetPath=.\Retro\Particles.ini", (binaries / "ReShade.ini").read_text())
        self.assertEqual((binaries / "Retro/Particles.ini").read_text().splitlines()[0], "Techniques=PaletteDither@PaletteDither.fx")
        self.assertEqual((binaries / "Retro/Foundry.ini").read_text().splitlines()[0], "Techniques=Foundry@Foundry.fx")
        self.assertIn(b"fsr_quality = 0", self.config.read_bytes())
        self.assertIn(b"bloom_enabled = true", self.config.read_bytes())
        applied = snapshot(self.root)
        self.run_plan("--yes")
        self.run_plan("--rollback")
        self.assertEqual(applied, snapshot(self.root))
        self.assertEqual(self.assets.call_count, 2)
        self.run_plan("--rollback", "--yes")
        self.run_plan("--rollback", "--yes")
        self.assertEqual(before, snapshot(self.root))

    def test_does_not_overwrite_an_unrelated_installation_or_link(self):
        binaries = self.steam / "binaries"
        for name in ("DXGI.DLL", "Reshade.INI", "ReShade.log", "Retro", "D3DCompiler_47.dll"):
            conflict = binaries / name
            conflict.write_bytes(b"foreign")
            before = snapshot(self.root)
            with self.subTest(name=name), self.assertRaises(ValueError):
                self.run_plan("--yes")
            self.assertEqual(before, snapshot(self.root))
            conflict.unlink()
        (binaries / "dxgi.dll").symlink_to(self.root / "dangling")
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        self.assets.assert_not_called()

    def test_mod_install_preserves_bom_crlf_existing_order_and_later_edits(self):
        order = self.steam / installer.ORDER
        initial = b"\xef\xbb\xbfone\r\n  -- retro\r\ntwo\r\n"
        write(order, initial)
        before = snapshot(self.root)
        self.run_plan("--yes")
        self.assertEqual(order.read_bytes(), initial.replace(b"  -- retro", b"retro"))
        self.run_plan("--rollback", "--yes")
        self.assertEqual(before, snapshot(self.root))
        self.run_plan("--yes")
        order.write_bytes(order.read_bytes() + b"three\r\n")
        self.run_plan("--rollback", "--yes")
        self.assertEqual(order.read_bytes(), initial + b"three\r\n")
        order.write_bytes(b"one\ntwo")
        self.run_plan("--yes")
        self.assertEqual(order.read_bytes(), b"one\ntwo\nretro\n")
        order.write_bytes(b"one\ntwo\n-- retro\nthree\n")
        self.run_plan("--yes")
        self.assertIn(b"-- retro", order.read_bytes())
        self.run_plan("--rollback", "--yes")
        self.assertEqual(order.read_bytes(), b"one\ntwo\nthree\n")

    def test_install_rejects_conflicting_mod_and_duplicate_or_linked_load_order(self):
        order = self.steam / installer.ORDER
        for data in (b"one\nretro\n--retro", b"retro\n\0nothing"):
            write(order, data)
            before = snapshot(self.root)
            with self.assertRaises(ValueError):
                self.run_plan("--yes")
            self.assertEqual(snapshot(self.root), before)
        order.unlink()
        order.symlink_to(self.config)
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        order.unlink()
        write(self.steam / "mods/RETRO/entry", b"original")
        with self.assertRaisesRegex(ValueError, "conflict"):
            self.run_plan("--yes")
        self.assets.assert_not_called()

    def test_supplied_zip_is_the_installation_payload_on_both_platforms(self):
        self.args.extend(("--config", str(self.config)))
        archive = self.root / "retro.zip"
        graphics = installer.payload("on", preset="particles")
        data, files = installer.retro_package.assemble(graphics, None, self.root)
        archive.write_bytes(data)
        before = snapshot(self.root)
        for platform in ("linux", "windows"):
            with self.subTest(platform=platform):
                self.assets.reset_mock()
                self.run_plan("--yes", "--zip", str(archive), platform=platform)
                self.assertEqual(self.assets.call_count, int(platform == "linux"))
                for name, expected in files.items():
                    self.assertEqual((self.steam / name).read_bytes(), expected)
                self.run_plan("--rollback", "--yes", platform=platform)
                self.assertEqual(before, snapshot(self.root))
        archive.write_bytes(installer.retro_package.encode({**files, "binaries/dxgi.dll": b"other"}))
        self.assets.reset_mock()
        before = snapshot(self.root)
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            self.run_plan("--zip", str(archive))
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            self.run_plan("--zip", str(archive), "--yes")
        self.assertEqual(before, snapshot(self.root))
        self.assets.assert_not_called()

    def test_shader_compiler_is_installed_next_to_the_particles_addon_and_removed_on_rollback(self):
        before = snapshot(self.root)
        self.assertIn("dxc_2026_11_26.zip", self.run_plan())
        self.compilers.assert_not_called()
        self.run_plan("--yes")
        self.compilers.assert_called_once()
        folder = self.steam / "binaries/Retro"
        receipt = json.loads((self.steam / ".foundry-backup/receipt.json").read_bytes())
        manifest = json.loads((folder / "manifest.json").read_bytes())
        for name, pin in installer.retro_assets.DXC.items():
            self.assertTrue(name.startswith("Addons/"))
            self.assertEqual(installer.digest(folder / name), pin.dll_hash)
            self.assertEqual(receipt["files"][name], pin.dll_hash)
            self.assertEqual(manifest["files"][name], pin.dll_hash)
        self.run_plan("--rollback", "--yes")
        self.assertEqual(before, snapshot(self.root))

    def test_changed_shader_compiler_blocks_reinstall_and_is_preserved_on_rollback(self):
        self.run_plan("--yes")
        compiler = self.steam / "binaries/Retro/Addons/dxcompiler.dll"
        compiler.write_bytes(b"replaced compiler")
        with self.assertRaisesRegex(ValueError, "shader compiler changed"):
            self.run_plan("--yes")
        self.run_plan("--rollback", "--yes")
        self.assertEqual([path.name for path in (self.steam / "binaries").iterdir()], ["Darktide.exe"])
        self.assertIn(b"replaced compiler", snapshot(self.root).values())

    def test_changed_mod_file_is_preserved_outside_the_game(self):
        self.run_plan("--yes")
        path = self.steam / "mods/retro/retro.mod"
        path.write_bytes(b"modified mod")
        with self.assertRaisesRegex(ValueError, "mod changed"):
            self.run_plan("--yes")
        self.run_plan("--rollback", "--yes")
        self.assertFalse(path.exists())
        self.assertIn(b"modified mod", snapshot(self.root).values())

    def test_new_steam_executable_is_accepted_only_for_standard_installations(self):
        with patch.object(installer, "GAME_HASH", "0" * 64), patch.object(installer, "STEAM_GAME_HASH", installer.sha(self.exe)):
            for platform in ("linux", "windows"):
                self.args = ["--steam", str(self.steam), "--config", str(self.config)]
                before = snapshot(self.root)
                self.run_plan("--yes", platform=platform)
                self.run_plan("--rollback", "--yes", platform=platform)
                self.assertEqual(snapshot(self.root), before)
                self.prepare_private(platform)
                with self.assertRaisesRegex(ValueError, "build"):
                    self.run_plan(platform=platform)

    def test_wrong_build_damaged_config_and_foreign_targets_are_rejected(self):
        with patch.object(installer, "GAME_HASH", "0" * 64), self.assertRaisesRegex(ValueError, "build"):
            self.run_plan("--yes")
        self.config.write_bytes(b"render_settings = {")
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        other = self.root / "other"
        self.config.rename(other)
        self.config.symlink_to(other)
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        self.assets.assert_not_called()

    def test_failure_mid_install_restores_every_file(self):
        before = snapshot(self.root)
        publish = installer.publish_file

        def interrupted(path, data):
            if path.name == "dxgi.dll":
                raise OSError("interrupted")
            publish(path, data)

        with patch.object(installer, "publish_file", interrupted), self.assertRaises(OSError):
            self.run_plan("--yes")
        self.assertEqual(before, snapshot(self.root))
        self.assets.side_effect = ValueError("bad download")
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        self.assertEqual(before, snapshot(self.root))

    def test_preserves_user_changes_and_generated_cache_outside_the_game_on_rollback(self):
        self.run_plan("--yes")
        binaries = self.steam / "binaries"
        write(binaries / "ReShade.log", b"log")
        write(binaries / "Retro/Cache/shader", b"generated")
        write(binaries / "Retro/Foundry.ini", b"preferences")
        self.config.write_bytes(b"post-install game settings")
        self.run_plan("--rollback", "--yes")
        self.assertEqual(self.config.read_bytes(), self.original)
        self.assertEqual([p.name for p in binaries.iterdir()], ["Darktide.exe"])
        files = snapshot(self.root).values()
        for value in (b"post-install game settings", b"preferences", b"log"):
            self.assertIn(value, files)

    def test_rollback_rejects_modified_proxy_and_corrupt_backup(self):
        self.run_plan("--yes")
        dxgi = self.steam / "binaries/dxgi.dll"
        installed = dxgi.read_bytes()
        dxgi.write_bytes(b"replaced")
        with self.assertRaises(ValueError):
            self.run_plan("--rollback", "--yes")
        dxgi.write_bytes(installed)
        backup, = self.steam.rglob("original-config")
        backup.write_bytes(b"invalid")
        with self.assertRaises(ValueError):
            self.run_plan("--rollback", "--yes")
        self.assertEqual(dxgi.read_bytes(), installed)

    def prepare_private(self, platform="linux"):
        self.args = ["--private", str(self.private)]
        write(self.private / "game/binaries/Darktide.exe", self.exe)
        order = b"one\ntwo\n"
        write(self.private / "game" / installer.ORDER, order)
        protected = {installer.ORDER: installer.sha(order), "mods/one/one.mod": "a" * 64}
        if platform == "windows":
            protected = [f"{pin} {name}" for name, pin in protected.items()]
        marker = dict(product="PrivateTide", build="27237733", protected=protected)
        write(self.private / ".private-tide.json", json.dumps(marker).encode())
        sub = Path("compatdata") / installer.PROTON if platform == "linux" else Path("APPDATA")
        cfg = self.private / "state" / sub / installer.SETTINGS
        write(cfg, self.original)
        entry = installer.LAUNCHERS[platform]
        code = (installer.RELEASE / entry).read_bytes()
        write(self.private / "launcher" / entry, code)
        index = {"build": "27237733", "files": [{"path": entry, "sha256": installer.sha(code)}]}
        index["files"].append({"path": "payload/" + installer.ORDER, "sha256": installer.sha(order)})
        write(self.private / "launcher/package.json", json.dumps(index).encode())
        return cfg

    def test_private_install_targets_only_its_own_prefix_and_uses_a_verified_launcher(self):
        for system in ("linux", "windows"):
            cfg = self.prepare_private(system)
            before = snapshot(self.root)
            self.run_plan("--yes", platform=system)
            binary = self.private / "game/binaries"
            self.assertFalse((binary / "ReShade.ini").exists())
            self.assertTrue((binary / "Retro/manifest.json").is_file())
            mod = self.private / "game/mods/retro/retro.mod"
            order = self.private / "game" / installer.ORDER
            self.assertEqual(order.read_bytes(), b"one\ntwo\nretro\n")
            index = json.loads((self.private / "launcher/package.json").read_bytes())
            self.assertEqual(index["files"][1]["sha256"], installer.digest(order))
            protected = json.loads((self.private / ".private-tide.json").read_bytes())["protected"]
            if system == "windows":
                protected = {row.split(" ", 1)[1]: row[:64] for row in protected}
                self.assertEqual(list(protected), sorted(protected))
            self.assertEqual(protected["mods/one/one.mod"], "a" * 64)
            self.assertEqual(protected[installer.ORDER], installer.digest(order))
            self.assertEqual(protected["mods/retro/retro.mod"], installer.digest(mod))
            self.assertEqual((binary / "d3dcompiler_47.dll").exists(), system == "linux")
            self.assertEqual(self.config.read_bytes(), self.original)
            self.assertIn(b"fsr_enabled = false", cfg.read_bytes())
            self.run_plan("--rollback", "--yes", platform=system)
            self.assertEqual(before, snapshot(self.root))

    def test_upgrade_and_rollback_only_a_recognized_private_launcher(self):
        self.prepare_private()
        entry = installer.LAUNCHERS["linux"]
        launcher = self.private / "launcher" / entry
        launcher.write_bytes(b"old")
        index = self.private / "launcher/package.json"
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        payload = json.loads(index.read_bytes())
        payload["files"][0]["sha256"] = installer.sha(b"old")
        index.write_text(json.dumps(payload))
        with self.assertRaises(ValueError):
            self.run_plan("--yes")
        before = snapshot(self.root)
        with patch.dict(installer.LEGACY, linux=installer.sha(b"old")):
            self.run_plan("--yes")
        self.assertEqual(launcher.read_bytes(), (installer.RELEASE / entry).read_bytes())
        self.assertEqual(json.loads(index.read_bytes())["files"][0]["sha256"], installer.sha(launcher.read_bytes()))
        self.run_plan("--rollback", "--yes")
        self.assertEqual(before, snapshot(self.root))

    def test_private_changes_require_matching_protected_order_and_index(self):
        for platform in ("linux", "windows"):
            self.prepare_private(platform)
            order = self.private / "game" / installer.ORDER
            order.write_bytes(b"unexpected\n")
            with self.assertRaisesRegex(ValueError, "index"):
                self.run_plan("--yes", platform=platform)
            index = self.private / "launcher/package.json"
            package = json.loads(index.read_bytes())
            package["files"][1]["sha256"] = installer.digest(order)
            index.write_text(json.dumps(package))
            with self.assertRaisesRegex(ValueError, "registration"):
                self.run_plan("--yes", platform=platform)
        self.assets.assert_not_called()

    def test_windows_uses_system_compiler_and_selected_appdata(self):
        roaming = self.root / "Roaming"
        write(roaming / installer.SETTINGS, self.original)
        with patch.dict(os.environ, APPDATA=str(roaming)):
            before = snapshot(self.root)
            self.run_plan("--yes", platform="windows")
            self.assertFalse((self.steam / "binaries/d3dcompiler_47.dll").exists())
            self.assertEqual(self.assets.call_count, 1)
            self.assertEqual(self.config.read_bytes(), self.original)
            self.assertIn(b"fsr_enabled = false", (roaming / installer.SETTINGS).read_bytes())
            self.run_plan("--rollback", "--yes", platform="windows")
            self.assertEqual(before, snapshot(self.root))

    def test_bundled_surfaces_are_pinned_for_both_modes_and_rollback_from_either_copy(self):
        addon = installer.ROOT / installer.MATERIAL_FILE
        self.assertEqual(installer.digest(addon), installer.retro_assets.MATERIALS_SHA256)
        for platform in ("linux", "windows"):
            launcher = (installer.RELEASE / installer.LAUNCHERS[platform]).read_bytes()
            for entry in (installer.PROFILE_HASH, *installer.MATERIAL_PROFILES.values(), *self.released_profiles.values()):
                self.assertIn(entry.encode(), launcher)
            for private in (True, False):
                for mode in ("on", "off"):
                    with self.subTest(platform=platform, private=private, mode=mode):
                        if private:
                            self.prepare_private(platform)
                        else:
                            self.args = ["--steam", str(self.steam), "--config", str(self.config)]
                        game = self.private / "game" if private else self.steam
                        folder = game / "binaries/Retro"
                        before = snapshot(self.root)
                        options = ["--materials", mode]
                        self.assertIn(f"Flat shading: {mode}", self.run_plan(*options, platform=platform))
                        self.assertEqual(before, snapshot(self.root))
                        self.run_plan(*options, "--yes", platform=platform)
                        material = folder / installer.MATERIAL_FILE
                        self.assertEqual(material.read_bytes(), addon.read_bytes())
                        self.assertEqual(installer.digest(folder / "manifest.json"), installer.NATIVE_PROFILES["particles", mode])
                        self.assertEqual(installer.digest(folder / installer.PARTICLE_FILE), installer.retro_assets.PARTICLES_SHA256)
                        expected = b"DisabledAddons=Materials@Materials.addon64"
                        for path in [folder] if private else [folder, game / "binaries"]:
                            self.assertEqual(expected in (path / "ReShade.ini").read_bytes(), mode == "off")
                        self.run_plan(*options, "--yes", platform=platform)
                        self.run_plan("--yes", platform=platform)
                        installed = snapshot(self.root)
                        with self.assertRaisesRegex(ValueError, "rollback"):
                            self.run_plan("--materials", "on" if mode == "off" else "off", "--yes", platform=platform)
                        self.assertEqual(installed, snapshot(self.root))
                        material.write_bytes(b"modified")
                        with self.assertRaisesRegex(ValueError, "changed|SHA-256"):
                            self.run_plan("--yes", platform=platform)
                        material.write_bytes(addon.read_bytes())
                        self.run_plan("--rollback", "--yes", platform=platform)
                        self.assertEqual(before, snapshot(self.root))

    def test_wrong_bundled_binary_is_rejected_even_in_disabled_mode(self):
        read = installer.source
        def changed(name):
            return b"modified" if name == installer.MATERIAL_FILE else read(name)

        before = snapshot(self.root)
        with patch.object(installer, "source", side_effect=changed):
            with self.assertRaisesRegex(ValueError, "SHA-256"):
                self.run_plan("--materials", "off", "--yes")
        self.assertEqual(before, snapshot(self.root))
        self.assets.assert_not_called()

    def test_upgrade_and_restore_the_first_foundry_launchers(self):
        for platform in ("linux", "windows"):
            with self.subTest(platform=platform):
                self.prepare_private(platform)
                entry = installer.LAUNCHERS[platform]
                launcher = self.private / "launcher" / entry
                index = self.private / "launcher/package.json"
                launcher.write_bytes(b"first version")
                pin = installer.digest(launcher)
                package = json.loads(index.read_bytes())
                package["files"][0]["sha256"] = pin
                index.write_text(json.dumps(package))
                before = snapshot(self.root)
                with patch.dict(installer.FIRST_FOUNDRY, {platform: pin}):
                    self.run_plan("--yes", platform=platform)
                self.assertIn(installer.MATERIAL_PROFILES[installer.DEFAULT_MATERIALS].encode(), launcher.read_bytes())
                self.assertEqual(json.loads(index.read_bytes())["files"][0]["sha256"], installer.digest(launcher))
                self.run_plan("--rollback", "--yes", platform=platform)
                self.assertEqual(before, snapshot(self.root))

    def test_startup_presets_remain_switchable_without_replacing_the_backup(self):
        before = snapshot(self.root)
        for (preset, mode), pin in installer.NATIVE_PROFILES.items():
            options = ["--preset", preset, "--materials", mode]
            name = installer.PRESETS[preset]
            self.assertIn(f"Installed {name}", self.run_plan(*options, "--yes"))
            folder = self.steam / "binaries/Retro"
            self.assertEqual(installer.digest(folder / "manifest.json"), pin)
            self.assertIn(f"StartupPresetPath=.\\{name}.ini", (folder / "ReShade.ini").read_text())
            self.assertIn(b"fsr_enabled = false", self.config.read_bytes())
            self.assertIn("already installed", self.run_plan(*options))
            other = "particles" if preset == "foundry" else "foundry"
            with self.assertRaisesRegex(ValueError, "rollback"):
                self.run_plan("--preset", other, "--yes")
            self.run_plan("--rollback", "--yes")
            self.assertEqual(before, snapshot(self.root))

    def test_tampered_particle_files_fail_before_download(self):
        read = installer.source
        for filename in ("Particles.ini", installer.PARTICLE_FILE):
            with patch.object(installer, "source", side_effect=lambda name: b"changed" if name == filename else read(name)):
                with self.assertRaisesRegex(ValueError, "SHA-256"):
                    self.run_plan("--yes")
            self.assets.assert_not_called()

    def test_legacy_presets_can_still_be_checked_and_rolled_back(self):
        before = snapshot(self.root)
        payload = installer.payload
        edit = installer.retro_settings.preset
        for installed in (None, "on", "off"):
            with patch.object(installer, "payload", side_effect=lambda mode, **kwargs: payload(installed)), \
                    patch.object(installer.retro_settings, "preset", side_effect=lambda data, **kwargs: edit(data, native=False)):
                self.run_plan("--yes")
            shutil.rmtree(self.steam / "mods")
            receipt = self.steam / ".foundry-backup/receipt.json"
            legacy = json.loads(receipt.read_bytes())
            legacy["version"] = 1
            del legacy["created_mods"], legacy["changes"]["order"]
            receipt.write_text(json.dumps(legacy))
            self.assertIn("already installed", self.run_plan())
            with self.assertRaisesRegex(ValueError, "rollback"):
                self.run_plan("--preset", "particles", "--yes")
            if installed is None:
                with self.assertRaisesRegex(ValueError, "rollback"):
                    self.run_plan("--materials", "on", "--yes")
            self.run_plan("--rollback", "--yes")
            self.assertEqual(before, snapshot(self.root))

    def test_reserved_names_come_from_the_release_manifest(self):
        manifest = installer.RELEASE / "manifest.json"
        if manifest.exists():
            names = json.loads(manifest.read_bytes())["retro_reserved"]
            self.assertEqual(set(installer.RESERVED), {name.casefold() for name in names})
        self.assertTrue({"dxgi.dll", "d3dcompiler_47.dll", "reshade.ini", "reshade.log", "retro"} <= set(installer.RESERVED))

    def prepare_legacy_private(self, platform):
        cfg = self.prepare_private(platform)
        launcher = self.private / "launcher" / installer.LAUNCHERS[platform]
        index = self.private / "launcher/package.json"
        launcher.write_bytes(b"old")
        pin = installer.digest(launcher)
        package = json.loads(index.read_bytes())
        package["files"][0]["sha256"] = pin
        index.write_text(json.dumps(package))
        self.enterContext(patch.dict(installer.LEGACY, {platform: pin}))
        return cfg, launcher, index

    def test_retry_after_interrupted_rollback_restores_the_launcher_and_index_together(self):
        publish = installer.publish_file
        for platform in ("linux", "windows"):
            for target in ("launcher", "index"):
                with self.subTest(platform=platform, target=target):
                    self.private = self.root / f"private {platform} {target}"
                    _, launcher, index = self.prepare_legacy_private(platform)
                    before = snapshot(self.private)
                    self.run_plan("--yes", platform=platform)
                    interrupted = launcher if target == "launcher" else index

                    def fail_write(path, data):
                        if path == interrupted:
                            raise OSError("interrupted")
                        publish(path, data)

                    with patch.object(installer, "publish_file", fail_write), self.assertRaisesRegex(OSError, "interrupted"):
                        self.run_plan("--rollback", "--yes", platform=platform)
                    self.assertTrue((self.private / "state/.foundry-backup/receipt.json").is_file())
                    self.run_plan("--rollback", "--yes", platform=platform)
                    self.assertEqual(before, snapshot(self.private))

    def remove_private_graphics(self):
        binaries = self.private / "game/binaries"
        for path in binaries.iterdir():
            if path.name != "Darktide.exe":
                shutil.rmtree(path) if path.is_dir() else path.unlink()
        return binaries

    def test_rollback_finishes_a_previous_restore_with_only_the_index_pending(self):
        _, launcher, _ = self.prepare_legacy_private("linux")
        before = snapshot(self.private)
        self.run_plan("--yes")
        self.remove_private_graphics()
        launcher.write_bytes((self.private / "state/.foundry-backup/original-launcher").read_bytes())
        self.run_plan("--rollback", "--yes")
        self.assertEqual(before, snapshot(self.private))

    def test_rollback_after_privatetide_replaced_the_game_restores_only_the_settings(self):
        for platform in ("linux", "windows"):
            with self.subTest(platform=platform):
                self.private = self.root / f"reinstalled {platform}"
                cfg, launcher, index = self.prepare_legacy_private(platform)
                self.run_plan("--yes", platform=platform)
                binaries = self.remove_private_graphics()
                launcher.write_bytes(b"reinstalled")
                package = json.loads(index.read_bytes())
                package["files"][0]["sha256"] = installer.sha(b"reinstalled")
                index.write_text(json.dumps(package))
                reinstalled = snapshot(self.private / "launcher")
                with self.assertRaisesRegex(ValueError, "Run --rollback first"):
                    self.run_plan("--yes", platform=platform)
                before = snapshot(self.private)
                plan = self.run_plan("--rollback", platform=platform)
                self.assertIn("Keep the replacement PrivateTide launcher and package index", plan)
                self.assertEqual(before, snapshot(self.private))
                self.run_plan("--rollback", "--yes", platform=platform)
                self.assertEqual(cfg.read_bytes(), self.original)
                self.assertEqual(reinstalled, snapshot(self.private / "launcher"))
                self.assertEqual([path.name for path in binaries.iterdir()], ["Darktide.exe"])
                self.assertEqual(sorted(path.name for path in (self.private / "state").iterdir()),
                                 ["APPDATA" if platform == "windows" else "compatdata"])

    def test_rollback_still_refuses_a_partially_replaced_private_copy(self):
        _, launcher, _ = self.prepare_legacy_private("linux")
        self.run_plan("--yes")
        shutil.rmtree(self.private / "game/binaries/Retro")
        launcher.write_bytes(b"reinstalled")
        before = snapshot(self.root)
        with self.assertRaisesRegex(ValueError, "PrivateTide updated"):
            self.run_plan("--rollback", "--yes")
        self.assertEqual(before, snapshot(self.root))
