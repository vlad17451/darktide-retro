# Darktide Retro

Darktide Retro adds flat facets to selected surfaces and pixel shading to
particle sprites in Darktide build **27237733**. The default **Particles**
preset leaves the scene and HUD at the game's resolution. **Foundry** and
**PaletteDither** are installed and initially off.

Use **one** installer per game copy. Close the game first. Back up any other
ReShade installation and remove it before installing this one. This mod
uses the x64 Direct3D 12 version of ReShade with add-on support. It does
not include the game, the mod loader or Darktide Mod Framework (DMF).

## Install with decktide

Use a decktide version with local ZIP support. The game needs Darktide Mod
Loader and DMF. Keep existing entries in `~/.config/decktide/mods.toml`
and add the following entry with the absolute path to the release asset.

```toml
[[mod]]
folder = "retro"
local = "/absolute/path/to/retro.zip"
```

For a GitHub release, replace the `local` field with `github = "OWNER/darktide-retro"`
and `asset = "retro.zip"`, using the repository owner. Run `decktide sync`.
Check `decktide list` for `[x] retro`. To change the state, open `decktide mods`,
select `retro`, press **Space**, then **Enter**. Restart the game after each
change. On Proton add `WINEDLLOVERRIDES="dxgi=n,b" %command%` to the game's
launch options. Preserve any other overrides you use.

The ZIP contains `mods/retro`, `binaries/dxgi.dll`, `binaries/ReShade.ini`
and `binaries/Retro`. The DMF mod registers its name and has no gameplay
hooks. Both native add-ons check `mods/mod_load_order.txt` at startup.
A line containing just `retro` enables them. With `-- retro` or no entry,
neither add-on changes graphics pipelines and ReShade effects stay off.
The proxy remains installed. decktide leaves game settings alone. Use
native resolution with temporal AA and upscaling off for crisp particle
edges. Keep world-space motion vectors enabled for the tested material
layout.

## Install with the scripts

Use the source checkout or extracted source archive. Both entry points
require Python 3.11 or newer. The scripts verify the supported game
executable and the release contents. Run the script for the chosen copy
from the root of this repository. The default is a read-only plan.

| Target | Linux / Proton | Windows / PowerShell |
| --- | --- | --- |
| PrivateTide | `./retro/retro.sh --private "ROOT" --zip "retro.zip"` | `.\retro\retro.ps1 --private "ROOT" --zip "retro.zip"` |
| Standard game | `./retro/retro.sh --steam "GAME" --zip "retro.zip"` | `.\retro\retro.ps1 --steam "GAME" --zip "retro.zip"` |

- `ROOT` contains `game`, `launcher` and `state`. `GAME` contains `binaries`.
  Use `--config PATH` for a nonstandard Steam `user_settings.config`.
- Add `--yes` to apply. Omit `--zip` to assemble the same archive locally
  from the pinned ReShade installer. Linux also retrieves the x64 shader
  compiler from the Microsoft Windows SDK NuGet package. Windows uses
  the system compiler. `--offline FOLDER` uses only local archives. The
  names and SHA-256 values are in `retro/retro_assets.py`.
- The scripts select a native 1280 × 720 window, object LOD 0.5, no
  temporal AA, jitter, frame generation or upscaling. Lighting is unchanged.
  Use `--materials off` to omit the facet effect or `--preset foundry` to
  start with the whole-frame grid.
- For a standard Proton installation use the launch option printed by
  the installer. PrivateTide sets its own environment and uses a temporary
  verified ReShade directory. Its menu edits last for the current run.
  The installer checks the launcher, mod load order and package index,
  and only upgrades recognised versions. Update very old PrivateTide
  installations first.
- Repeat the same target with `--rollback --yes` to remove the scripted
  installation. The archive is unnecessary for rollback. This restores
  the original settings, mod registration and any updated PrivateTide
  files. The installer keeps later edits to unrelated mod entries. It
  saves modified graphics files and newer game settings in a history
  directory. Remove the Proton launch option if you added it. Roll back
  before changing startup options or updating PrivateTide. Do not delete
  the active `.foundry-backup` directory.

## Switch looks

Press **Home** to open ReShade. Select **Foundry.ini** for a point-sampled
640 × 360 grid across the entire frame, including the HUD. Select
**Particles.ini** to return. Its technique list starts empty because the
particle add-on runs during the game's own draws. For a different color
grade, enable **PaletteDither** in the overlay. Disable it to restore
the preset's original colors.

The particle add-on uses variable rate shading (VRS) on matching
transparent HDR particle draws. It keeps the game's depth test, per-pixel
coverage, draw order and blending. Smoke, spray, flashes and blood use
4 × 4 shading where available. The lingering flame uses 2 × 2 to keep
small tips visible. Basic VRS supports 2 × 2 only. Without VRS, particle
shading stays at native resolution. Surface replacements match four
shader pairs and seven render targets. Particle decals can match the
sprite path. Decals drawn as geometry retain normal detail.

## Build and verify

From the repository root, `python3 -IB retro/build.py --yes` produces
`build/retro.zip` and prints its SHA-256. Add `--offline FOLDER` to use
the pinned local ReShade setup archive. The builder refuses to overwrite
a different archive. The Microsoft compiler is excluded from the ZIP.

On x86-64 Linux, `./retro/native/build_materials.sh --yes build` rebuilds
Materials. Add `--particles` before the output directory for Particles.
The build verifies each tool archive and checks each output DLL against
the installer digest. Run `python3 -B -m unittest discover -s retro/tests`
with Bash, a C++20 compiler and PowerShell 7 available. Set
`RETRO_TEST_ARCHIVES` to the directory with both verified archives for
the real installer fixtures. The tests do not need the game. The
optional shader check in `retro/tests/check_effect.sh` takes `--yes`,
the ReShade API 21 source tree pinned in `retro/native/material_tools.sh`
and the path to DXC. It checks both passes at five resolutions.

## License

Original code is available under **MIT OR Apache-2.0**. See
`LICENSE-MIT`, `LICENSE-APACHE` and `NOTICE` for the license texts and
third-party terms. ReShade is distributed under its BSD 3-Clause license.
