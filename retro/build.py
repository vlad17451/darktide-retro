import argparse
import hashlib
import os
from pathlib import Path
import sys
import tempfile
from zipfile import BadZipFile


ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import retro_install
import retro_package


def build(destination, offline):
    graphics = retro_install.payload("on", preset="particles")
    parent = destination.parent
    if parent.resolve() != parent:
        raise ValueError("Use a regular output directory.")
    parent.mkdir(parents=True, exist_ok=True)
    data, _ = retro_package.assemble(graphics, offline, parent)
    if os.path.lexists(destination):
        if retro_install.regular(destination).read_bytes() != data:
            raise ValueError("A different archive already exists. Choose a new output directory.")
    else:
        with tempfile.TemporaryDirectory(dir=parent) as folder:
            staged = Path(folder) / "retro.zip"
            staged.write_bytes(data)
            os.link(staged, destination)
    expected = hashlib.sha256(data).hexdigest()
    if retro_install.digest(destination) != expected:
        raise ValueError("Written retro.zip failed verification.")
    return expected


def main():
    parser = argparse.ArgumentParser(description="Build a verified Darktide Retro archive for decktide.")
    parser.add_argument("--output", type=Path, default=ROOT.parent / "build")
    parser.add_argument("--offline", type=Path, help="Use the pinned ReShade setup and DirectX Shader Compiler archives in this folder.")
    parser.add_argument("--yes", action="store_true", help="Write the archive.")
    args = parser.parse_args()
    destination = args.output.expanduser().absolute() / "retro.zip"
    if not args.yes:
        print(f"Plan only. Add --yes to build {destination}.")
        return
    try:
        print(build(destination, args.offline), " ", destination, sep="")
    except (ValueError, OSError, BadZipFile) as error:
        parser.exit(1, f"Build refused. {error}\n")


if __name__ == "__main__":
    main()
