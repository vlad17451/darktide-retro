import hashlib
from io import BytesIO
from pathlib import Path
from zipfile import ZIP_STORED, ZipFile, ZipInfo

import retro_assets


ROOT = Path(__file__).resolve().parent
MOD = {
    "retro.mod": "1b86f9b80339fd57e9ab8484d4c058dc1f9613447c9d868d2c706e9d6b52838f",
    "info.json": "7f762633498c26bed76eb155737b0d6a184dc9c2262a0fcd3aebda77e8ce4d3b",
    "scripts/mods/retro/retro.lua": "1beee96b2d66eb03c3778cecac719c4f268c091194f8edd31017ec01fe835725",
}
LICENSES = {
    "LICENSE-APACHE": "62c7a1e35f56406896d7aa7ca52d0cc0d272ac022b5d2796e7d6905db8a3636a",
    "LICENSE-MIT": "ad649b6115fdfd63d67502d677845fa0297da18292840e9ba52218ec8ebfec51",
    "NOTICE": "86104c81f6cdafa8c83d121c01619cec98492ead1caef6346cf36553d215db10",
}
DXGI = "binaries/dxgi.dll"
INI = "binaries/ReShade.ini"
PROFILE = "binaries/Retro/"
FOLDER = "mods/retro/"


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


def decode(archive, expected, dxgi_pin):
    if len(archive) > 2 * retro_assets.LIMIT:
        raise ValueError("Oversized retro archive.")
    with ZipFile(BytesIO(archive)) as bundle:
        if bundle.namelist() != sorted([DXGI, *expected]):
            raise ValueError("Unexpected files in retro.zip.")
        result = {}
        for entry in bundle.infolist():
            name = entry.filename
            if entry.compress_type != ZIP_STORED or entry.file_size > retro_assets.LIMIT:
                raise ValueError("Unexpected encoding or size in retro.zip.")
            pin = dxgi_pin if name == DXGI else hashlib.sha256(expected[name]).hexdigest()
            result[name] = retro_assets.verify(bundle.read(entry), pin, name)
    if encode(result) != archive:
        raise ValueError("Noncanonical retro archive.")
    return result


def assemble(graphics, offline, work, archive=None):
    files = content(graphics)
    if archive is not None:
        if not archive.is_file() or archive.is_symlink() or archive.stat().st_size > 2 * retro_assets.LIMIT:
            raise ValueError("Expected a regular retro.zip.")
        data = archive.read_bytes()
    else:
        dxgi = retro_assets.obtain(retro_assets.SETUP, offline, work=work)
        data = encode({**files, DXGI: dxgi})
    return data, decode(data, files, retro_assets.SETUP.dll_hash)
