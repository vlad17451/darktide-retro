#!/usr/bin/env bash
set -euo pipefail
apply=0
if [[ ${1:-} == --yes ]]; then
    apply=1
    shift
fi
module=Materials
if [[ ${1:-} == --particles ]]; then
    module=Particles
    shift
fi
if [[ $# -ne 1 && ( $# -ne 3 || $2 != --offline ) ]]; then
    printf 'Usage: %s [--yes] [--particles] OUTPUT_DIRECTORY [--offline ARCHIVES]\n' "$0" >&2
    exit 2
fi
output="$(realpath -m -- "$1")"
archives=""
if [[ $# -eq 3 ]]; then
    archives="$(realpath -e -- "$3")"
    [[ -d "$archives" ]]
fi
if [[ $apply == 0 ]]; then
    printf 'Build the x64 ReShade add-on with verified tools in an isolated work directory.\n'
    printf 'Output %s/%s.addon64. Pass --yes to write files.\n' "$output" "$module"
    exit 0
fi
cd -- "$(dirname -- "$0")/../.."
mkdir -p -- "$output"
work="$(mktemp -d "$output/.materials-build-XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT
export TMPDIR="$work"
tools="$work/tools"
mkdir -- "$tools"
source retro/native/material_tools.sh
if [[ $module == Particles ]]; then
    build_particles
else
    build_surfaces
fi
expected="$(python3 -IB -c 'import sys; sys.path.insert(0, "retro"); import retro_assets; print(getattr(retro_assets, sys.argv[1].upper() + "_SHA256"))' "$module")"
printf '%s  %s\n' "$expected" "$work/$module.addon64" | sha256sum --check -
target="$output/$module.addon64"
if [[ -L "$target" || -e "$target" ]]; then
    if [[ ! -f "$target" || -L "$target" ]] || ! cmp -s "$target" "$work/$module.addon64"; then
        printf 'Refusing to replace a different add-on. Choose an empty output directory.\n' >&2
        exit 1
    fi
else
    ln -- "$work/$module.addon64" "$target"
fi
sha256sum "$target"
