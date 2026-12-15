#!/usr/bin/env bash
set -euo pipefail
if [[ $# -ne 3 || $1 != --yes ]]; then
    printf 'Usage: %s --yes RESHADE_SOURCE DXC\n' "$0"
    exit 2
fi
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
source_dir="$2/source"
compiler="$3"
[[ -r "$source_dir/effect_parser.hpp" && -x "$compiler" ]] || {
    printf 'Missing ReShade FX sources or DXC.\n' >&2
    exit 1
}
command -v g++ >/dev/null
work="$(mktemp -d "$root/.effect-test-XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT
g++ -std=c++17 -O1 -DNDEBUG -I"$source_dir" "$root/tests/compile_effect.cpp" \
    "$source_dir"/effect_{codegen_hlsl,expression,lexer,parser_exp,parser_stmt,preprocessor,symbol_table}.cpp \
    -o "$work/check_effect"
for resolution in "640 360" "1280 720" "1366 768" "1920 1080" "2560 1440"; do
    read -r width height <<<"$resolution"
    for pass in "Foundry Grade 1" "PaletteDither Dither 2"; do
        read -r effect entry loads <<<"$pass"
        "$work/check_effect" "$root/Shaders/$effect.fx" "$width" "$height" "$work/$effect.hlsl"
        "$compiler" -T vs_6_0 -E F__ScreenTriangle -WX -O3 -Fo "$work/screen.vs" "$work/$effect.hlsl"
        "$compiler" -T ps_6_0 -E "F__$entry" -WX -O3 -Fo "$work/pixel.ps" -Fc "$work/pixel.asm" "$work/$effect.hlsl"
        [[ $(grep -Ec 'call .*@dx.op.textureLoad' "$work/pixel.asm") == "$loads" ]]
        if grep -Eq 'call .*@dx.op.sample' "$work/pixel.asm"; then exit 1; fi
        printf '%s %sx%s passed\n' "$effect" "$width" "$height"
    done
done
