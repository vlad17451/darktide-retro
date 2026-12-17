import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import signal
import stat
import sys
import tempfile
from zipfile import BadZipFile

ROOT = Path(__file__).resolve().parent
RELEASE = ROOT.parent / "release"
sys.path.insert(0, str(ROOT))
import retro_assets
import retro_order
import retro_package
import retro_settings


BUILD = "27237733"
GAME_HASH = "2db1037360ea99b7b5744a65ade37876e48d612c9adf2f90cd686ac819a13be7"
STEAM_BUILD = "27321032"
STEAM_GAME_HASH = "ae683a17ec0b008d49251348c7d96b2942e1026eefe60a50e842a660cd4c97bc"
DEFAULT_MATERIALS = "on"
DEFAULT_PRESET = "particles"
PRESETS = {"particles": "Particles", "foundry": "Foundry"}
MATERIAL_PROFILES = {
    "off": "201d3f89b4f4ef2717cd53fd9e03c56ba7bea38a71a60a0c261d883753b0aecb",
    "on": "d6bb6b6321694a0951108d8b7a0a958b407d56c54e58a957bca564dc093b43af",
}
NATIVE_PROFILES = {
    ("particles", "on"): "8b59145ad1631549e13613919909c80cb8a4c7539936081289bab69c5ccc8ffa",
    ("particles", "off"): "e236bf9581d382f909e4ea20b376310c2bf2935d8f622a02f7e95e3b28816152",
    ("foundry", "on"): "64109bd8c328b54d376230289ac9aef07f6275275078e6e2c5d317be23865e5e",
    ("foundry", "off"): "dfdb2a0c7fb548e46538c59674a9ef401e414443987dfd3cf2d63357ad416dae",
}
MATERIAL_FILE = "Addons/Materials.addon64"
PARTICLE_FILE = "Addons/Particles.addon64"
PROFILE_HASH = "87d48a1274ae6d7273aa157c977dbd261a94982b262cc6c14cb50b602773b703"
PROTON = Path("pfx/drive_c/users/steamuser/AppData/Roaming")
SETTINGS = Path("Fatshark/Darktide/user_settings.config")
LAUNCHERS = {"linux": "linux/app.py", "windows": "windows/Package.ps1"}
MOD_OPTIONS_LAUNCHERS = {
    "linux": "5dc4502cbcbaf30455af88e4aeed0a544996e278595ca76e439e154e3bc77ac8",
    "windows": "7bfc854eb09a2aa354e9fefa08fd735a464450dfb30dea22a862df06bb10c580",
}
PIXEL_TEXTURE_LAUNCHERS = {
    "linux": "dcf1e0b5939655eb21c182559bddf8fa7fa80dda2fbf268a51de22440e0ac5cf",
    "windows": "ebe2b3c2c47afb7241eb37bf2e56031dbc572f08737178343b81896e4fb546d8",
}
CURRENT_LAUNCHERS = {
    "linux": "9c4e156214b46024781c2e9ee970cde0612015002af50d3c1728472007b8c9ea",
    "windows": "5c7ef19b13735819f651bdff9bcf77be12ed3434b5f7bd4c9eaf524841522273",
}
FIRST_PARTICLES = {
    "linux": "0d4e3720a7cb180efbf3a4efad25a2fe5b0aa46ac46f630a42e53c37ddf1c6bd",
    "windows": "e0c12a3db6e6fd3f8ef2078e161114146e4f70651f468df38c37ab1c89327af0",
}
FACET_LAUNCHERS = {
    "linux": "da58ae583073a87483547f35f308c2dc26c8d0a8245855222ef7a9497675f0cc",
    "windows": "da38763c7b4abfada4eb32a3dd04afbdbe923f217d4228521f9a38b1a00f707d",
}
FIRST_FOUNDRY = {
    "linux": "81b4816372faf538d96e7c42c6f001baa2545ef11a6b12d0ba8dda691ce05098",
    "windows": "dafe88724009712ccde308ad7bd562e95b88d288887995874e88da24dd54a5af",
}
FLAT_SURFACES = {
    "linux": "bd63b36088d3e1f46b43057358662d8dfb2670814010b285063c0496e920654b",
    "windows": "78cb9888f259c4906cafddbfbae99838221ca9c151dbde218833fa4b7b58829d",
}
FOUNDRY_GUARD = {
    "linux": "85f6a575520b9f47f78661e956e39d020b3ff07e7b8ed4fef0cf4b2c90d5314f",
    "windows": "e6a21abbf03b28684ffb1b15dd29b35bbecd199f2f5b80166822347468869e64",
}
LEGACY = {
    "linux": "9a342aa1b61babd8aa706cee0a1d3d6c7c7d3f655c7fb6c74db576d69ede37fd",
    "windows": "7802f072c0a26916404a26e4503f336b395b16cd2aa0aba27baa028a138a418f",
}
RESERVED = ("dxgi.dll", "d3dcompiler_47.dll", "reshade.ini", "reshade.log", "retro")
ORDER = "mods/mod_load_order.txt"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def digest(path):
    with regular(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def regular(path, *, directory=False):
    expected = path.is_dir() if directory else path.is_file()
    if not expected or path.resolve() != path or path.is_symlink():
        raise ValueError(f"Missing or linked path: {path}")
    if not directory and path.stat().st_nlink != 1:
        raise ValueError(f"Refusing a hard link: {path}")
    return path


def source(name):
    data = regular(ROOT / name).read_bytes()
    return data if name.endswith((".png", ".addon64")) else data.replace(b"\r\n", b"\n")


def payload(materials=None, *, preset=None):
    data = retro_assets.verify(source("manifest.json"), PROFILE_HASH, "retro manifest")
    manifest = json.loads(data)
    if (manifest["dxgi"], manifest["compiler"]) != (retro_assets.SETUP.dll_hash, retro_assets.COMPILER.dll_hash):
        raise ValueError("The runtime and profile pins differ.")
    files = {name: retro_assets.verify(source(name), pin, name) for name, pin in manifest["files"].items()}
    if materials is not None:
        pin = retro_assets.MATERIALS_SHA256 if preset else retro_assets.LEGACY_MATERIALS_SHA256
        addon = MATERIAL_FILE if preset else "legacy/Materials.addon64"
        files[MATERIAL_FILE] = retro_assets.verify(source(addon), pin, addon)
        if materials == "off":
            disabled = b"[ADDON]\nDisabledAddons=Materials@Materials.addon64\n"
            files["ReShade.ini"] = files["ReShade.ini"].replace(b"[ADDON]\n", disabled, 1)
        manifest["files"][MATERIAL_FILE] = pin
        manifest["files"]["ReShade.ini"] = sha(files["ReShade.ini"])
        if preset is None:
            data = (json.dumps(manifest, indent=2) + "\n").encode()
            retro_assets.verify(data, MATERIAL_PROFILES[materials], "surface manifest")
    if preset is not None:
        files["Particles.ini"] = source("Particles.ini")
        files[PARTICLE_FILE] = retro_assets.verify(source(PARTICLE_FILE), retro_assets.PARTICLES_SHA256, PARTICLE_FILE)
        startup = PRESETS[preset].encode() + b".ini"
        files["ReShade.ini"] = files["ReShade.ini"].replace(b"Foundry.ini", startup)
        manifest["files"] = {name: sha(value) for name, value in files.items()}
        manifest["files"].update({name: pin.dll_hash for name, pin in retro_assets.DXC.items()})
        data = (json.dumps(manifest, indent=2) + "\n").encode()
        retro_assets.verify(data, NATIVE_PROFILES[preset, materials], "native manifest")
    return {**files, "manifest.json": data}


def reject_running():
    if os.name != "posix":
        return
    for path in Path("/proc").glob("[0-9]*/comm"):
        try:
            name = path.read_bytes().strip().lower()
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue
        if name in (b"darktide.exe", b"darktide"):
            raise ValueError("Close Darktide before changing this preset.")


@contextmanager
def exclusive(parent):
    if os.name != "posix":
        yield
        return
    import fcntl
    fd = os.open(parent, os.O_DIRECTORY | os.O_RDONLY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield
    finally:
        os.close(fd)


def publish_file(path, data):
    mode = stat.S_IMODE(regular(path).stat().st_mode) if os.path.lexists(path) else 0o600
    with tempfile.TemporaryDirectory(dir=path.parent, prefix=".retro-") as folder:
        target = Path(folder) / "new"
        with target.open("xb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        target.chmod(mode)
        os.replace(target, path)


def extend_profiles(platform, previous):
    if platform == "linux":
        pins = "".join(f'    "{pin}",\n' for pin in NATIVE_PROFILES.values())
        block = f"RETRO_NATIVE = (\n{pins})\nRETRO_SURFACES = "
        code = previous.replace(b"RETRO_SURFACES = ", block.encode(), 1)
        return code.replace(b"RETRO_SURFACES, RETRO_DISABLED):", b"RETRO_SURFACES, RETRO_DISABLED, *RETRO_NATIVE):", 1)
    pins = ",\n".join(f"    '{pin}'" for pin in NATIVE_PROFILES.values())
    block = f"$script:OfflineRetroNative = @(\n{pins}\n)\n$script:OfflineRetroSurfaces = "
    code = previous.replace(b"$script:OfflineRetroSurfaces = ", block.encode(), 1)
    old = b"$verified = (Get-OfflineHash $manifest) -cin "
    new = b" + $script:OfflineRetroNative\n    $verified = (Get-OfflineHash $manifest) -cin $profiles"
    return code.replace(old, b"$profiles = ", 1).replace(b"$script:OfflineRetroDisabled)\n", b"$script:OfflineRetroDisabled)" + new + b"\n", 1)


def supported_launcher(platform, installed):
    pin = sha(installed)
    if pin == CURRENT_LAUNCHERS[platform]:
        return installed
    source = RELEASE / LAUNCHERS[platform]
    previous = (LEGACY, FIRST_FOUNDRY, FLAT_SURFACES, FOUNDRY_GUARD, FIRST_PARTICLES, MOD_OPTIONS_LAUNCHERS,
                PIXEL_TEXTURE_LAUNCHERS)
    if pin == FACET_LAUNCHERS[platform]:
        candidate = extend_profiles(platform, installed)
    elif pin in (version[platform] for version in previous) and source.is_file():
        candidate = regular(source).read_bytes().replace(b"\r\n", b"\n")
    else:
        raise ValueError("Unknown PrivateTide launcher. Install the matching PrivateTide release first.")
    return retro_assets.verify(candidate, CURRENT_LAUNCHERS[platform], "PrivateTide launcher")


def private_changes(platform, paths, order):
    installed = regular(paths["launcher"]).read_bytes()
    candidate = supported_launcher(platform, installed)
    package = json.loads(regular(paths["index"]).read_bytes())
    order_pin = digest(paths["order"])
    for name, pin, replacement in ((LAUNCHERS[platform], sha(installed), candidate), ("payload/" + ORDER, order_pin, order)):
        entries = [row for row in package["files"] if row["path"] == name]
        if package["build"] != BUILD or len(entries) != 1 or entries[0]["sha256"] != pin:
            raise ValueError(f"{name} does not match the PrivateTide index.")
        entries[0]["sha256"] = sha(replacement)
    marker = json.loads(regular(paths["marker"]).read_bytes())
    protected = marker["protected"]
    if platform == "windows":
        rows = [row.split(" ", 1) for row in protected]
        protected = {name: pin for pin, name in rows}
        if len(protected) != len(rows):
            raise ValueError("Duplicate protected files.")
    if protected.get(ORDER) != order_pin or any(name.startswith(retro_package.FOLDER) for name in protected):
        raise ValueError("PrivateTide mod registration does not match the installation.")
    protected[ORDER] = sha(order)
    protected.update({retro_package.FOLDER + name: sha(data) for name, data in retro_package.mod_files().items()})
    if platform == "windows":
        marker["protected"] = [f"{protected[name]} {name}" for name in sorted(protected)]
    changes = {"index": (json.dumps(package, indent=2) + "\n").encode(), "marker": (json.dumps(marker, indent=2) + "\n").encode()}
    if candidate != installed:
        changes["launcher"] = candidate
    return changes


class Deployment:
    def __init__(self, args, platform):
        self.platform = platform
        self.materials = args.materials
        self.preset = args.preset
        self.private = args.private is not None
        self.root = regular((args.private or args.steam).expanduser().absolute(), directory=True)
        game = self.root / "game" if self.private else self.root
        self.binary = regular(game / "binaries", directory=True)
        state = self.root / "state" if self.private else self.root
        self.backup = regular(state, directory=True) / ".foundry-backup"
        self.folder = self.binary / "Retro"
        self.mod = game / "mods/retro"
        self.paths = {"order": game / ORDER}
        if self.private:
            self.paths["marker"] = self.root / ".private-tide.json"
            marker = json.loads(regular(self.paths["marker"]).read_bytes())
            if marker.get("product") != "PrivateTide" or (not args.rollback and marker.get("build") != BUILD):
                raise ValueError("Select a matching PrivateTide installation root.")
            if args.config:
                raise ValueError("The private configuration always stays under the selected state directory.")
            self.paths["launcher"] = self.root / "launcher" / LAUNCHERS[platform]
            self.paths["index"] = self.root / "launcher/package.json"
            base = state / "compatdata" / PROTON if platform == "linux" else state / "APPDATA"
            config = base / SETTINGS
        elif args.config:
            config = args.config.expanduser().absolute()
        elif platform == "linux":
            config = self.root.parent.parent / "compatdata/1361210" / PROTON / SETTINGS
        else:
            config = Path(os.environ["APPDATA"]).absolute() / SETTINGS
        if config.name != SETTINGS.name or config.is_relative_to(self.binary):
            raise ValueError("Select the game's user_settings.config.")
        if not self.private and (self.root.parent / ".private-tide.json").exists():
            raise ValueError("Use --private with the PrivateTide root.")
        self.paths["config"] = config
        self.proxies = {"dxgi.dll": retro_assets.SETUP}
        if platform == "linux":
            self.proxies["d3dcompiler_47.dll"] = retro_assets.COMPILER
        self.identity = dict(platform=platform, private=self.private, root=str(self.root), config=str(config))

    def prepare(self):
        executable = digest(self.binary / "Darktide.exe")
        current_steam = not self.private and executable == STEAM_GAME_HASH
        if executable != GAME_HASH and not current_steam:
            builds = BUILD if self.private else f"{STEAM_BUILD} or {BUILD}"
            raise ValueError(f"Expected Darktide build {builds}.")
        conflict = next((item for item in self.binary.iterdir() if item.name.casefold() in RESERVED), None)
        if conflict:
            raise ValueError(f"Existing graphics file or directory, refusing to overwrite: {conflict}")
        mods = self.mod.parent
        if os.path.lexists(mods):
            for path in regular(mods, directory=True).iterdir():
                if path.name.casefold() in ("retro", "mod_load_order.txt") and path != self.paths["order"]:
                    raise ValueError(f"Existing mod or load order conflict: {path}")
        order = self.paths["order"]
        current = regular(order).read_bytes() if os.path.lexists(order) else b""
        files = payload(self.materials or DEFAULT_MATERIALS, preset=self.preset or DEFAULT_PRESET)
        changes = {"config": retro_settings.preset(regular(self.paths["config"]).read_bytes()), "order": retro_order.enable(current)}
        retro_package.mod_files()
        if self.private:
            changes.update(private_changes(self.platform, self.paths, changes["order"]))
        return files, changes

    def private_graphics_missing(self):
        return self.private and not any(item.name.casefold() in RESERVED for item in self.binary.iterdir())

    def kept_originals(self, record):
        originals = record["originals"]
        if "index" not in originals or not self.private_graphics_missing():
            return originals
        index = self.paths["index"]
        if index.is_file() and digest(index) in (originals["index"], record["changes"]["index"]):
            return originals
        return {"config": originals["config"]}

    def read_backup(self):
        regular(self.backup, directory=True)
        record = json.loads(regular(self.backup / "receipt.json").read_bytes())
        if record["identity"] != self.identity or record["version"] not in (1, 2):
            raise ValueError("This backup belongs to a different target or configuration.")
        keys = set(record["originals"])
        expected = {"config"}
        if self.private and "launcher" in keys:
            expected.update(("launcher", "index"))
        if record["version"] == 2:
            if self.private:
                expected.update(("index", "marker", "order"))
            elif "order" in keys:
                expected.add("order")
            if set(record["changes"]) != expected | {"order"} or type(record["created_mods"]) is not bool:
                raise ValueError("Unexpected mod backup entries.")
            for path in (self.mod.parent, self.mod):
                if os.path.lexists(path):
                    regular(path, directory=True)
            if os.path.lexists(self.paths["order"]):
                retro_order.entries(regular(self.paths["order"]).read_bytes())
        if keys != expected:
            raise ValueError("Unexpected backup entries.")
        if set(record["proxies"]) != self.proxies.keys():
            raise ValueError("Unexpected backup libraries.")
        for key, pin in record["originals"].items():
            if digest(self.backup / ("original-" + key)) != pin:
                raise ValueError("Corrupt original file in backup.")
        for key, pin in self.kept_originals(record).items():
            path = self.paths[key]
            if os.path.lexists(path):
                current = digest(path)
                mutable = key == "config" or (key == "order" and not self.private)
                if not mutable and current not in (pin, record["changes"][key]):
                    raise ValueError(f"PrivateTide updated {path.name}. Refusing to replace it.")
        for name, pin in record["proxies"].items():
            path = self.binary / name
            if os.path.lexists(path) and digest(path) != pin:
                raise ValueError(f"Another installation replaced {name}.")
        return record

    def install(self, files, changes, offline, archive):
        originals = {key: regular(self.paths[key]).read_bytes() for key in changes if os.path.lexists(self.paths[key])}
        defaults = payload(DEFAULT_MATERIALS, preset=DEFAULT_PRESET)
        data, package = retro_package.assemble(defaults, offline, self.backup.parent, archive)
        print(f"Verified retro.zip (SHA-256 {sha(data)}).")
        libraries = {"dxgi.dll": package[retro_package.DXGI]}
        if self.platform == "linux":
            libraries["d3dcompiler_47.dll"] = retro_assets.obtain(retro_assets.COMPILER, offline, work=self.backup.parent)
        files = {name: package[retro_package.PROFILE + name] if value == defaults.get(name) else value
                 for name, value in files.items()}
        if self.prepare() != (files, changes) or any(self.paths[k].read_bytes() != v for k, v in originals.items()):
            raise ValueError("Installation changed during download.")
        if "order" not in originals and os.path.lexists(self.paths["order"]):
            raise ValueError("The load order changed during download.")
        reject_running()
        ini = package[retro_package.INI] if files == defaults else retro_package.installed_ini(files)
        files = {**files, **{name: package[retro_package.PROFILE + name] for name in retro_assets.DXC}}
        record = dict(version=2, identity=self.identity, created_mods=not self.mod.parent.exists(),
                      originals={k: sha(v) for k, v in originals.items()},
                      changes={k: sha(v) for k, v in changes.items()}, proxies={k: sha(v) for k, v in libraries.items()},
                      files={name: sha(data) for name, data in files.items()}, ini=sha(ini))
        with tempfile.TemporaryDirectory(dir=self.backup.parent, prefix=".foundry-") as staging:
            journal = Path(staging) / "backup"
            journal.mkdir(mode=0o700)
            for key, data in originals.items():
                publish_file(journal / ("original-" + key), data)
            publish_file(journal / "receipt.json", (json.dumps(record, indent=2) + "\n").encode())
            journal.rename(self.backup)
        try:
            self.mod.mkdir(mode=0o700, parents=True)
            for name in retro_package.mod_files():
                path = self.mod / name
                path.parent.mkdir(exist_ok=True, parents=True)
                publish_file(path, package[retro_package.FOLDER + name])
            self.folder.mkdir(mode=0o700)
            for name, data in files.items():
                path = self.folder / name
                path.parent.mkdir(exist_ok=True)
                publish_file(path, data)
            for name in ("Cache", "Addons"):
                (self.folder / name).mkdir(exist_ok=True)
            if not self.private:
                publish_file(self.binary / "ReShade.ini", ini)
            for key, data in changes.items():
                publish_file(self.paths[key], data)
            for name, data in reversed(list(libraries.items())):
                publish_file(self.binary / name, data)
            self.check_applied(self.read_backup())
        except BaseException:
            self.restore(self.read_backup())
            raise

    def check_applied(self, record):
        for name in self.proxies:
            regular(self.binary / name)
        regular(self.folder, directory=True)
        if record["version"] == 2:
            for name, pin in {**retro_package.MOD, **retro_package.LICENSES}.items():
                if digest(self.mod / name) != pin:
                    raise ValueError("Installed retro mod changed. Run --rollback first.")
        manifest = record["files"]["manifest.json"]
        known = {PROFILE_HASH: (None, None), **{pin: (None, mode) for mode, pin in MATERIAL_PROFILES.items()}}
        known.update({pin: key for key, pin in NATIVE_PROFILES.items()})
        if manifest not in known:
            raise ValueError("Unrecognized profile in the active backup.")
        preset, materials = known[manifest]
        if self.preset and self.preset != preset:
            raise ValueError("Run --rollback before changing the startup preset.")
        if self.materials and materials != self.materials:
            raise ValueError("Run --rollback before changing the active material profile.")
        files = payload(materials, preset=preset)
        for name, data in files.items():
            path = self.folder / name
            if name in ("Foundry.ini", "Particles.ini") and not self.private:
                regular(path)
                continue
            if digest(path) != sha(data):
                raise ValueError("Installed effect changed. Roll back before installing again.")
        if preset is not None:
            for name, pin in retro_assets.DXC.items():
                if digest(self.folder / name) != pin.dll_hash:
                    raise ValueError("Installed shader compiler changed. Roll back before installing again.")
        if not self.private:
            regular(self.binary / "ReShade.ini")
        for key, pin in record["changes"].items():
            if key == "order" and not self.private:
                retro_order.entries(regular(self.paths[key]).read_bytes())
                continue
            if key != "config" and digest(self.paths[key]) != pin:
                raise ValueError("Incomplete installation. Run --rollback first.")
        config = regular(self.paths["config"]).read_bytes()
        if retro_settings.preset(config, native=preset is not None) != config:
            raise ValueError("Game settings changed. Run --rollback before reinstalling.")
        return PRESETS.get(preset, "Foundry")

    def restore_mod(self, record):
        if not self.private:
            order = self.paths["order"]
            if os.path.lexists(order):
                current = regular(order).read_bytes()
                existed = "order" in record["originals"]
                original = (self.backup / "original-order").read_bytes() if existed else b""
                data = retro_order.restore(original, current)
                if not data and not existed:
                    order.unlink()
                elif data != current:
                    publish_file(order, data)
        if self.mod.exists():
            for name, pin in {**retro_package.MOD, **retro_package.LICENSES}.items():
                path = self.mod / name
                if path.is_file() and path.resolve() == path and digest(path) == pin:
                    path.unlink()
            for path in (self.mod / "scripts/mods/retro", self.mod / "scripts/mods", self.mod / "scripts", self.mod):
                if path.is_dir() and path.resolve() == path and not any(path.iterdir()):
                    path.rmdir()
            if self.mod.exists():
                self.mod.rename(self.backup / "last-mod")
        if record["created_mods"] and self.mod.parent.is_dir() and not any(self.mod.parent.iterdir()):
            self.mod.parent.rmdir()

    def restore(self, record):
        restored = self.kept_originals(record)
        if os.path.lexists(self.folder):
            regular(self.folder, directory=True)
        managed = {name: self.binary / name for name in self.proxies}
        if not self.private:
            managed.update({name: self.binary / name for name in ("ReShade.ini", "ReShade.log")})
        for path in managed.values():
            if os.path.lexists(path):
                regular(path)
        for key in restored:
            path = self.paths[key]
            regular(path.parent, directory=True)
            if key == "config" and path.exists() and digest(path) not in (record["changes"][key], record["originals"][key]):
                saved = self.backup / "last-config"
                if not os.path.lexists(saved):
                    publish_file(saved, path.read_bytes())
        for key, pin in restored.items():
            if key == "order" and not self.private:
                continue
            path = self.paths[key]
            if not path.exists() or digest(path) != pin:
                publish_file(path, (self.backup / ("original-" + key)).read_bytes())
            if digest(path) != pin:
                raise ValueError(f"Unable to restore {path.name}. Backup retained.")
        if record["version"] == 2 and (not self.private or "marker" in restored):
            self.restore_mod(record)
        for name, path in managed.items():
            if not path.exists():
                continue
            if name == "ReShade.log" or (name == "ReShade.ini" and digest(path) != record["ini"]):
                path.rename(self.backup / name)
            else:
                path.unlink()
        if self.folder.exists():
            for path in self.folder.rglob("*"):
                name = path.relative_to(self.folder).as_posix()
                if not path.is_symlink() and name in record["files"] and digest(path) == record["files"][name]:
                    path.unlink()
            for name in ("Shaders", "Textures", "Addons", "Cache"):
                path = self.folder / name
                if path.is_dir() and not path.is_symlink() and not any(path.iterdir()):
                    path.rmdir()
            if any(self.folder.iterdir()):
                self.folder.rename(self.backup / "last-Retro")
            else:
                self.folder.rmdir()
        expected = {"receipt.json", *("original-" + key for key in record["originals"])}
        if {p.name for p in self.backup.iterdir()} != expected:
            history = Path(tempfile.mkdtemp(prefix=".foundry-history-", dir=self.backup.parent))
            self.backup.rename(history / "saved")
            print(f"Preserved changes made after installation in {history}")
            return
        with tempfile.TemporaryDirectory(dir=self.backup.parent, prefix=".foundry-") as folder:
            self.backup.rename(Path(folder) / "restored")

    def execute(self, args):
        print(f"Target: {self.root}\nConfiguration: {self.paths['config']}\nBackup: {self.backup}")
        active = os.path.lexists(self.backup)
        if args.rollback:
            if not active:
                print("No active retro backup. Nothing to roll back.")
                return
            record = self.read_backup()
            if self.private_graphics_missing() and "index" not in self.kept_originals(record):
                print("Restore the saved settings. Keep the replacement PrivateTide launcher and package index.")
            else:
                print("Remove installed graphics files and restore the original settings and any saved launcher and index.")
            if args.yes:
                self.restore(record)
                print("Rolled back.")
            if not self.private and self.platform == "linux":
                print("Remove the extra WINEDLLOVERRIDES launch option if you added it for ReShade.")
            return
        if active:
            if self.private_graphics_missing():
                raise ValueError("PrivateTide replaced the game copy after the retro installation. Run --rollback first.")
            current = self.check_applied(self.read_backup())
            print(f"{current} is already installed. Original backup retained.")
        else:
            files, changes = self.prepare()
            startup = PRESETS[self.preset or DEFAULT_PRESET]
            if args.zip and not args.yes:
                defaults = payload(DEFAULT_MATERIALS, preset=DEFAULT_PRESET)
                data, _ = retro_package.assemble(defaults, None, self.backup.parent, args.zip)
                print(f"Verified retro.zip (SHA-256 {sha(data)}).")
            print("Install the verified retro.zip and enable retro in mods/mod_load_order.txt.")
            print("Native 1280x720 window, FSR and temporal AA off, LOD 0.5, lighting unchanged.")
            print(f"Start with {startup}. Switch between Particles and Foundry (640x360 grid) in ReShade.")
            print(f"Install {PARTICLE_FILE} (SHA-256 {retro_assets.PARTICLES_SHA256}).")
            for name, pin in retro_assets.DXC.items():
                print(f"Verify {pin.name} and install {name} (SHA-256 {pin.dll_hash}).")
            print(f"Flat shading: {self.materials or DEFAULT_MATERIALS}. Install {MATERIAL_FILE} (SHA-256 {retro_assets.MATERIALS_SHA256}).")
            for name, pin in self.proxies.items():
                print(f"Verify {pin.name} and install {name} (SHA-256 {pin.dll_hash}).")
            if "launcher" in changes:
                print("Back up and update the recognized PrivateTide launcher and package index.")
            if args.yes:
                self.install(files, changes, args.offline, args.zip)
                print(f"Installed {startup}.")
        if not self.private and self.platform == "linux":
            print(f'Steam Proton launch option: WINEDLLOVERRIDES="{retro_assets.OVERRIDES}" %command%')


def run(platform, arguments):
    parser = argparse.ArgumentParser(allow_abbrev=False, description="Plan, install or roll back retro graphics on one Darktide copy.")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--steam", type=Path, metavar="GAME", help="Game directory containing binaries")
    target.add_argument("--private", type=Path, metavar="ROOT", help="PrivateTide root containing game, launcher and state")
    parser.add_argument("--config", type=Path, help="Explicit Steam user_settings.config")
    parser.add_argument("--offline", type=Path, metavar="FOLDER", help="Use pinned archives in this directory only")
    parser.add_argument("--zip", type=Path, metavar="FILE", help="Use a matching release retro.zip instead of building it locally")
    parser.add_argument("--preset", choices=PRESETS, help=f"Startup preset (default {DEFAULT_PRESET})")
    parser.add_argument("--materials", choices=MATERIAL_PROFILES,
                        help=f"Flat shading on supported materials (default {DEFAULT_MATERIALS})")
    parser.add_argument("--rollback", action="store_true", help="Restore the original files")
    parser.add_argument("--yes", action="store_true", help="Apply the plan. Otherwise no changes or downloads.")
    if not arguments:
        parser.print_help()
        return
    args = parser.parse_args(arguments)
    deployment = Deployment(args, platform)
    if not args.yes:
        print("Plan only. Add --yes to apply.")
        deployment.execute(args)
        return
    if hasattr(os, "getuid") and os.getuid() == 0:
        raise ValueError("Run without sudo.")
    with exclusive(deployment.root.parent):
        reject_running()
        deployment.execute(args)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    try:
        run(sys.argv[1], sys.argv[2:])
    except (ValueError, OSError, RuntimeError, KeyError, TypeError, BadZipFile) as error:
        sys.exit(f"Retro installation refused. {error}")
