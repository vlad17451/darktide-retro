import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
from typing import NamedTuple
from zipfile import ZipFile


class Asset(NamedTuple):
    url: str
    archive_hash: str
    member: str
    dll_hash: str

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
)
LEGACY_MATERIALS_SHA256 = "e16649365b020462790fce49cd6a26105852c4a652521f2d38cded038c73af98"
MATERIALS_SHA256 = "b172188da5e17f8e4baea7cf2d3a760ab89b6399ea706aae9761219001ba4811"
PARTICLES_SHA256 = "5cf9b6209ec0b982256d3368ff499aec42a12d0824d2a5ae2f78659889bce1c9"
OVERRIDES = "d3dcompiler_47=n;dxgi=n,b"
LIMIT = 16 * 1024 * 1024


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
    limit = 160 * 1024 * 1024 if pin.name.endswith(".nupkg") else LIMIT
    with tempfile.TemporaryFile(dir=work) as package:
        if offline is None:
            download(pin.url, package, limit)
        else:
            with (offline / pin.name).open("rb") as source:
                while chunk := source.read(1024 * 1024):
                    if package.tell() + len(chunk) > limit:
                        raise ValueError(f"Archive exceeds the size limit for {pin.name}.")
                    package.write(chunk)
        if package.tell() > limit:
            raise ValueError(f"Download exceeds the size limit for {pin.name}.")
        package.seek(0)
        if hashlib.file_digest(package, "sha256").hexdigest() != pin.archive_hash:
            raise ValueError(f"SHA-256 mismatch for {pin.name}.")
        with ZipFile(package) as archive:
            if archive.getinfo(pin.member).file_size > LIMIT:
                raise ValueError(f"Unexpected library size for {pin.member}.")
            dll = archive.read(pin.member)
    return verify(dll, pin.dll_hash, pin.member)
