import hashlib
from io import BytesIO
from pathlib import Path
from zipfile import ZIP_STORED, ZipFile, ZipInfo

import retro_assets


ROOT = Path(__file__).resolve().parent
MOD = {
    "retro.mod": "823f1ba6601e99cbeb7e5243c4c3215a69f3d920a7517b21db9173f61433af5a",
    "info.json": "1ad34e467acd94a479ae9efc229775b8721de1a367f67f746ccb184b70396656",
    "scripts/mods/retro/retro.lua": "78f4fd681c59b36502678bfb5c6f340cc50b168360420813605f5497812d3ec8",
    "scripts/mods/retro/retro_data.lua": "10b5e1bbfbb48ce6077ff192141956f7a2671f0421b4edbe8082d92cfc11d6ad",
    "scripts/mods/retro/retro_localization.lua": "018c43e1abb97dc1a2666af38cfaa05195bb50bd6a2619525054a86917c53e14",
}
LICENSES = {
    "LICENSE-APACHE": "62c7a1e35f56406896d7aa7ca52d0cc0d272ac022b5d2796e7d6905db8a3636a",
    "LICENSE-MIT": "ad649b6115fdfd63d67502d677845fa0297da18292840e9ba52218ec8ebfec51",
    "LICENSE-DXC-MS": "e249948c6c7b0007e90638ad749d0e89c84634dcc8c28436a52b8b2dbce4a31e",
    "NOTICE": "7ca6b493b9f563f620ab09c6d101d22ca54a33afca5331fba76a6314629df85f",
}
DXGI = "binaries/dxgi.dll"
INI = "binaries/ReShade.ini"
PROFILE = "binaries/Retro/"
FOLDER = "mods/retro/"
ARCHIVE_LIMIT = 40 * 1024 * 1024


def libraries():
    return {DXGI: retro_assets.SETUP, **{PROFILE + name: pin for name, pin in retro_assets.DXC.items()}}


def mod_files():
    files = {}
    notices = ROOT if (ROOT / "NOTICE").is_file() else ROOT.parent
    for name, pin in {**MOD, **LICENSES}.items():
        root = ROOT / FOLDER if name in MOD else notices
        path = root / name
        if not path.is_file() or path.resolve() != path:
            raise ValueError(f"Missing or linked mod file {name}.")
        files[name] = retro_assets.verify(path.read_bytes().replace(b"\r\n", b"\n"), pin, name)
    return files


def installed_ini(graphics):
    return graphics["ReShade.ini"].replace(b".\\", b".\\Retro\\")


def content(graphics):
    files = {FOLDER + name: data for name, data in mod_files().items()}
    files.update({PROFILE + name: data for name, data in graphics.items()})
    files[INI] = installed_ini(graphics)
    return files


def encode(files):
    with BytesIO() as buffer:
        with ZipFile(buffer, "w", compression=ZIP_STORED, allowZip64=False) as bundle:
            for name in sorted(files):
                entry = ZipInfo(name)
                entry.create_system = 3
                entry.external_attr = 0o100644 << 16
                bundle.writestr(entry, files[name])
        return buffer.getvalue()


def decode(archive, expected, pins):
    if len(archive) > ARCHIVE_LIMIT:
        raise ValueError("Oversized retro archive.")
    with ZipFile(BytesIO(archive)) as bundle:
        if bundle.namelist() != sorted([*pins, *expected]):
            raise ValueError("Unexpected files in retro.zip.")
        result = {}
        for entry in bundle.infolist():
            name = entry.filename
            library = pins.get(name)
            limit = library.dll_limit if library else retro_assets.LIMIT
            if entry.compress_type != ZIP_STORED or entry.file_size > limit:
                raise ValueError("Unexpected encoding or size in retro.zip.")
            pin = library.dll_hash if library else hashlib.sha256(expected[name]).hexdigest()
            result[name] = retro_assets.verify(bundle.read(entry), pin, name)
    if encode(result) != archive:
        raise ValueError("Noncanonical retro archive.")
    return result


def assemble(graphics, offline, work, archive=None):
    files = content(graphics)
    pins = libraries()
    if archive is not None:
        if not archive.is_file() or archive.is_symlink() or archive.stat().st_size > ARCHIVE_LIMIT:
            raise ValueError("Expected a regular retro.zip.")
        data = archive.read_bytes()
    else:
        dxgi = retro_assets.obtain(retro_assets.SETUP, offline, work=work)
        compilers = retro_assets.obtain_all(tuple(retro_assets.DXC.values()), offline, work=work)
        runtime = dict(zip((PROFILE + name for name in retro_assets.DXC), compilers))
        data = encode({**files, DXGI: dxgi, **runtime})
    return data, decode(data, files, pins)
