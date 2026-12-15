from pathlib import Path
import json
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parent


def compile_shader(compiler, output, source, entry):
    subprocess.run([compiler, "-T", "ps_6_0", "-E", entry, "-WX", "-O3", "-Qstrip_debug", "-Qstrip_reflect",
                    "-Vn", entry, "-Fh", output / (entry + ".h"), source], check=True)


def record(name, material, program, targets):
    pixel, vertex = material["shaders"]
    ps_size, vs_size = material["sizes"]
    if not re.fullmatch("[a-z]+", name) or not all(re.fullmatch("[0-9a-f]{64}", h) for h in (pixel, vertex)):
        raise ValueError("Invalid material identifier.")
    if not all(type(n) is int and 0 < n <= 1 << 20 for n in (ps_size, vs_size)):
        raise ValueError("Invalid shader size.")
    if targets not in (1, 6, 7):
        raise ValueError("Invalid color attachment count.")
    return (f'    {{"{name}", "{pixel}", "{vertex}", {targets}, {ps_size}, {vs_size}, '
            f'{{{program}, sizeof({program})}}}},\n')


def generate(compiler, output, probes=None):
    surfaces = json.loads((ROOT / "materials.json").read_bytes())
    tables = {"surfaces": []}
    programs = []
    for name, pair in surfaces.items():
        entry = "shade_" + name
        tables["surfaces"].append(record(name, pair, entry, 6 if probes else 7))
        compile_shader(compiler, output, ROOT / f"retro_{name}.hlsl", entry)
        programs.append(entry)
    if probes:
        for name, item in json.loads((probes / "retro_materials.json").read_bytes()).items():
            group = item["probe"]
            if group not in ("marker", "swatch", "outfit"):
                raise ValueError("Unknown material probe.")
            entry = "mark_" + name
            table = tables.setdefault(group, [])
            table.append(record(name, surfaces.get(name, item), entry, item["targets"]))
            compile_shader(compiler, output, probes / "retro_marker.hlsl", entry)
            programs.append(entry)
    with (output / "programs.h").open("x") as header:
        for entry in programs:
            header.write(f'#include "{entry}.h"\n')
    with (output / "materials.inc").open("x") as header:
        for group, entries in tables.items():
            header.write(f"constinit Material {group}[] = {{\n")
            header.writelines(entries)
            header.write("};\n")


if __name__ == "__main__":
    generate(*map(Path, sys.argv[1:]))
