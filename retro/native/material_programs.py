from pathlib import Path
import json
import re
import subprocess
import sys


ROOT = Path(__file__).resolve().parent


def compile_shader(compiler, output, source, entry, *, nearest=False):
    symbol = entry + "_pixels" if nearest else entry
    defines = ["-DRETRO_PIXEL_TEXTURES"] if nearest else []
    subprocess.run([compiler, "-T", "ps_6_0", "-E", entry, "-WX", "-O3", "-Qstrip_debug", "-Qstrip_reflect",
                    *defines, "-Vn", symbol, "-Fh", output / (symbol + ".h"), source], check=True)


def compile_template(compiler, output):
    listing = output / "nearest.ll"
    subprocess.run([compiler, "-T", "ps_6_0", "-E", "nearest_template", "-WX", "-O3", "-Qstrip_debug",
                    "-Qstrip_reflect", "-Fc", listing, "-Fo", output / "nearest.dxil",
                    ROOT / "nearest_template.hlsl"], check=True)
    text = listing.read_text()
    inputs = re.findall(r"^  (%\d+) = call float @dx\.op\.loadInput\.f32\(i32 4, i32 0, i32 0, i8 (\d),", text, re.M)
    texture, = re.findall(r"^  (%\d+) = call %dx.types.Handle @dx\.op\.createHandle\(", text, re.M)
    rgb, = re.findall(r"^  (%\d+) = call %dx.types.ResRet.f32 @dx\.op\.textureLoad\.f32\(", text, re.M)
    if [index for _, index in inputs] != ["0", "1", "2"]:
        raise ValueError("Expected UV and minimum mip as the template inputs.")
    start = text.rindex("\n", 0, text.index(" = call %dx.types.Dimensions @dx.op.getDimensions(")) + 1
    end = text.index("\n", text.index(f"  {rgb} = call"))
    body = "".join(line.split("  ;", 1)[0] + "\n" for line in text[start:end].splitlines())
    names = {inputs[0][0]: "%{u}", inputs[1][0]: "%{v}", inputs[2][0]: "%{minimum}",
             texture: "%{texture}", rgb: "%px.{result}.rgb"}
    for number in re.findall(r"^  %(\d+) = ", body, re.M):
        names.setdefault("%" + number, "%px.{result}." + number)
    return re.sub(r"%\d+", lambda match: names[match[0]], body)


def color_read(template, read):
    u, v = read["uv"]
    result, texture, sampler = read["result"], read["texture"], read["sampler"]
    bias, minimum = read["bias"], read["minimum"]
    if not all(type(value) is int and value > 0 for value in (result, texture, sampler, u, v, bias, minimum)):
        raise ValueError("Invalid base color operands.")
    sample = (f"  %{result} = call %dx.types.ResRet.f32 @dx.op.sampleBias.f32(i32 61, %dx.types.Handle %{texture}, "
              f"%dx.types.Handle %{sampler}, float %{u}, float %{v}, float undef, float undef, "
              f"i32 0, i32 0, i32 undef, float %{bias}, float %{minimum})")
    channels = "".join(f"  %{result + channel + 1} = extractvalue %dx.types.ResRet.f32 %{result}, {channel}\n"
                       for channel in range(3))
    nearest = template.format(result=result, texture=texture, u=u, v=v, minimum=minimum)
    nearest += channels.replace(f" %{result},", f" %px.{result}.rgb,")
    return "    {" + ", ".join(map(json.dumps, (sample, channels, nearest))) + "},\n"


def record(name, material, program, targets, *, pixels=False):
    pixel, vertex = material["shaders"]
    ps_size, vs_size = material["sizes"]
    if not re.fullmatch("[a-z]+", name) or not all(re.fullmatch("[0-9a-f]{64}", h) for h in (pixel, vertex)):
        raise ValueError("Invalid material identifier.")
    if not all(type(n) is int and 0 < n <= 1 << 20 for n in (ps_size, vs_size)):
        raise ValueError("Invalid shader size.")
    if targets not in (1, 6, 7):
        raise ValueError("Invalid color attachment count.")
    extra = f', {{{program}_pixels, sizeof({program}_pixels)}}, {program}_reads' if pixels else ""
    return (f'    {{"{name}", "{pixel}", "{vertex}", {targets}, {ps_size}, {vs_size}, '
            f'{{{program}, sizeof({program})}}{extra}}},\n')


def generate(compiler, output, probes=None):
    surfaces = json.loads((ROOT / "materials.json").read_bytes())
    tables = {"surfaces": []}
    programs = []
    reads = []
    if not probes:
        template = compile_template(compiler, output)
    for name, pair in surfaces.items():
        entry = "shade_" + name
        tables["surfaces"].append(record(name, pair, entry, 6 if probes else 7, pixels=not probes))
        compile_shader(compiler, output, ROOT / f"retro_{name}.hlsl", entry)
        programs.append(entry)
        if probes:
            continue
        compile_shader(compiler, output, ROOT / f"retro_{name}.hlsl", entry, nearest=True)
        programs.append(entry + "_pixels")
        reads.append(f"constexpr nearest::Read {entry}_reads[] = {{\n")
        reads.extend(color_read(template, item) for item in pair["base_color_reads"])
        reads.append("};\n")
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
        header.writelines(reads)
        for group, entries in tables.items():
            header.write(f"constinit Material {group}[] = {{\n")
            header.writelines(entries)
            header.write("};\n")


if __name__ == "__main__":
    generate(*map(Path, sys.argv[1:]))
