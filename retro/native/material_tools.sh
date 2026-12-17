api="$tools/api/include"
llvm="$tools/llvm-mingw/bin"
prepare_archive() {
    local directory="$1" filename="$2" hash="$3" url="$4"
    if [[ -d "$tools/$directory" && ! -L "$tools/$directory" ]]; then
        return
    fi
    local archive="${archives:-$tools}/$filename"
    if [[ ! -e "$archive" ]]; then
        if [[ -n "${archives:-}" ]]; then
            printf 'Missing offline archive %s\n' "$filename" >&2
            return 1
        fi
        archive="$work/$filename"
        curl --disable --proto '=https' --proto-redir '=https' -fsSL --max-time 300 --max-filesize 167772160 "$url" -o "$archive"
    fi
    [[ ! -L "$archive" && -f "$archive" ]]
    printf '%s  %s\n' "$hash" "$archive" | sha256sum --check -
    mkdir -- "$work/$directory"
    tar -xf "$archive" --strip-components=1 --no-same-owner -C "$work/$directory"
    mv -T -- "$work/$directory" "$tools/$directory"
}
prepare_archive api reshade-api.tar.gz bf784b8cc8df23c49490d5c9babe5f02654944acee2060ce359e7e641aa11565 \
    https://codeload.github.com/crosire/reshade/tar.gz/dc744a0c73d8a0b98e99e88199b9b341f0830833
prepare_archive llvm-mingw llvm-mingw.tar.xz a6e2251b0e80035795726afe6b8f5be7c095826ff28434188ce18c4b82f0802b \
    https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64.tar.xz
prepare_archive dxc dxc.tar.gz 71ee050836a94a9086dd8dfae37c7aa82e7bec55743f4601c3c38d6fb648f005 \
    https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/linux_dxc_2026_11_25.x86_x64.tar.gz
[[ -x "$llvm/clang++" && -x "$llvm/x86_64-w64-mingw32-clang++" && -x "$tools/dxc/bin/dxc" ]]
grep -qx '#define RESHADE_API_VERSION 21' "$api/reshade.hpp"
common=(-std=c++20 -O2 -DNOMINMAX -Wall -Wextra -Werror -isystem "$api")
build_addon() {
    local name="$1"
    shift
    "$llvm/x86_64-w64-mingw32-clang++" "${common[@]}" -fms-extensions -fno-ident -Wno-pragma-pack \
        -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0a00 -DNTDDI_VERSION=0x0a000000 -I"$work" -Iretro/native \
        -static -shared -s -Wl,--no-insert-timestamp "$@" -lbcrypt -lole32 -o "$work/$name.addon64"
}
build_surfaces() {
    printf '#include <windows.h>\n' > "$work/Windows.h"
    python3 -IB retro/native/material_programs.py "$tools/dxc/bin/dxc" "$work"
    build_addon Materials retro/native/surfaces.cpp -fno-rtti -fno-exceptions -ffunction-sections -fdata-sections \
        -Wl,--gc-sections
}
build_particles() {
    prepare_archive imgui imgui.tar.gz 055a0b9023905e7ad9c0852706a7b19ca4cc8a34e56f4b25732edb9d8efda961 \
        https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.93.1-docking
    printf '#include <windows.h>\n' > "$work/Windows.h"
    mkdir -p "$work/freestanding"
    for name in stdint stddef float; do
        printf '#include <%s.h>\n' "$name" > "$work/freestanding/c$name"
    done
    "$llvm/clang++" --target=x86_64-pc-windows-msvc "${common[@]}" -ffreestanding -nostdinc++ -fno-rtti -fno-exceptions \
        -I"$work/freestanding" -c retro/native/runtime_calls.cpp -o "$work/runtime_calls.obj"
    build_addon Particles retro/native/particles.cpp "$work/runtime_calls.obj" -isystem "$tools/imgui" -fno-rtti \
        -fno-exceptions -ffunction-sections -fdata-sections -Wl,--gc-sections
}
