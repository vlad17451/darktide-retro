import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
from typing import NamedTuple
from zipfile import ZipFile


LIMIT = 16 * 1024 * 1024


class Asset(NamedTuple):
    url: str
    archive_hash: str
    member: str
    dll_hash: str
    archive_limit: int = LIMIT
    dll_limit: int = LIMIT

    @property
    def name(self):
        return self.url.rsplit("/", 1)[-1]


SETUP = Asset(
    "https://reshade.me/downloads/ReShade_Setup_6.9.0_Addon.exe",
    "838cff900d7a3f43825ec53bdeb48cf16db0583096005b05d144f0336312bddc",
    "ReShade64.dll",
    "3077d9683d2a567dc86c2d936d817b6e9cb7bdd31f060eb8223f6abd6addc75b",
)
COMPILER = Asset(
    "https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.cpp/10.0.26100.9457/"
    "microsoft.windows.sdk.cpp.10.0.26100.9457.nupkg",
    "1c8b332abba402808880ddba4d70e663f834ded44cf4771a2c191e9485e7cdcd",
    "c/Redist/D3D/x64/d3dcompiler_47.dll",
    "1da540a0ddbc54de4142570c8ec4a4566ef610fce72c181efb55a9332c480790",
    160 * 1024 * 1024,
)
DXC_RELEASE = "https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip"
DXC_ARCHIVE_SHA256 = "c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113"
DXC_ARCHIVE_LIMIT = 32 * 1024 * 1024
DXCOMPILER = Asset(
    DXC_RELEASE, DXC_ARCHIVE_SHA256, "bin/x64/dxcompiler.dll",
    "518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238", DXC_ARCHIVE_LIMIT, 24 * 1024 * 1024,
)
DXIL = Asset(
    DXC_RELEASE, DXC_ARCHIVE_SHA256, "bin/x64/dxil.dll",
    "5f85c590a2580c261c8969d1667b8ffeb9bd4bb4e983e067ec880ae4e7039b85", DXC_ARCHIVE_LIMIT,
)
DXC = {"Addons/dxcompiler.dll": DXCOMPILER, "Addons/dxil.dll": DXIL}
LEGACY_MATERIALS_SHA256 = "e16649365b020462790fce49cd6a26105852c4a652521f2d38cded038c73af98"
MATERIALS_SHA256 = "88c29ca24bea18840380fa1431cef0de6f434451cf4f354dab8ddfd1d3b90139"
PARTICLES_SHA256 = "2131d8bbc72bc45b60038bfac971f39fe32e42c829bbc54bb7e813d388045505"
OVERRIDES = "d3dcompiler_47=n;dxgi=n,b"


def verify(data, expected, name):
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"SHA-256 mismatch for {name}.")
    return data


def download(url, package, limit):
    curl = str(Path(os.environ["SystemRoot"]) / "System32/curl.exe") if os.name == "nt" else "curl"
    command = [curl, "--disable", "--fail", "--silent", "--show-error", "--location",
               "--proto", "=https", "--proto-redir", "=https", "--max-time", "300",
               "--max-filesize", str(limit), url]
    try:
        subprocess.run(command, stdout=package, check=True, timeout=310)
    except subprocess.SubprocessError as error:
        raise ValueError("Download failed. Check the connection or use --offline with verified archives.") from error


def obtain(pin, offline=None, *, work=None):
    return obtain_all((pin,), offline, work=work)[0]


def obtain_all(pins, offline=None, *, work=None):
    source, *_ = pins
    archives = {(pin.url, pin.archive_hash, pin.archive_limit) for pin in pins}
    if len(archives) != 1:
        raise ValueError("Libraries obtained together must come from one pinned archive.")
    limit = source.archive_limit
    with tempfile.TemporaryFile(dir=work) as package:
        if offline is None:
            download(source.url, package, limit)
        else:
            with (offline / source.name).open("rb") as stream:
                while chunk := stream.read(1024 * 1024):
                    if package.tell() + len(chunk) > limit:
                        raise ValueError(f"Archive exceeds the size limit for {source.name}.")
                    package.write(chunk)
        if package.tell() > limit:
            raise ValueError(f"Download exceeds the size limit for {source.name}.")
        package.seek(0)
        if hashlib.file_digest(package, "sha256").hexdigest() != source.archive_hash:
            raise ValueError(f"SHA-256 mismatch for {source.name}.")
        with ZipFile(package) as archive:
            entries = {entry.filename.replace("\\", "/"): entry for entry in archive.infolist()}
            libraries = []
            for pin in pins:
                entry = entries.get(pin.member)
                if entry is None:
                    raise ValueError(f"Missing {pin.member} in {source.name}.")
                if entry.file_size > pin.dll_limit:
                    raise ValueError(f"Unexpected library size for {pin.member}.")
                libraries.append(verify(archive.read(entry), pin.dll_hash, pin.member))
    return libraries
