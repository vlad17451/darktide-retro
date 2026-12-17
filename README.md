# Darktide Retro

This checkout builds **1.1.0-rc12**. It adds a transparency slider and
updates visible effects while Mod Options is open. In-game testing on
build 27321032 and online play are still pending.

Darktide Retro adds flat facets, optional nearest-neighbor color textures
and pixel shading with screen-door transparency for visual effects.
The standard installer recognizes Steam builds **27321032** and
**27237733**. The separate PrivateTide installer still targets **27237733**.
The default **Particles**
preset keeps the scene and HUD at the game's resolution and maps every
screen pixel to the bundled palette with **PaletteDither**. **Foundry** is
installed and initially off.

Use **one** installer per game copy. Close the game first. Back up any other
ReShade installation and remove it before installing this one. This mod
uses the x64 Direct3D 12 version of ReShade with add-on support. It does
not include the game, the mod loader or Darktide Mod Framework (DMF).

## Install with decktide

The game needs Darktide Mod Loader and DMF. In
`~/.config/decktide/mods.toml`, replace any existing Retro entry with the
one below or add it once. Leave other mods intact. The example selects
the [rc12 preview](https://github.com/vlad17451/darktide-retro/releases/tag/v1.1.0-rc12).
Omitting the tag selects the latest stable release.

```toml
[[mod]]
folder = "retro"
github = "vlad17451/darktide-retro"
asset = "retro.zip"
tag = "v1.1.0-rc12"
```

Close Darktide and run `decktide sync`.
Check `decktide list` for `[x] retro`. To change the state, open `decktide mods`,
select `retro`, press **Space**, then **Enter**. Restart the game after each
change. On Proton add `WINEDLLOVERRIDES="dxgi=n,b" %command%` to the game's
launch options. Preserve any other overrides you use.

The ZIP contains `mods/retro`, `binaries/dxgi.dll`, `binaries/ReShade.ini`
and `binaries/Retro`. The DMF mod has no gameplay hooks; it only adds the
**Retro** page to Mod Options (see Settings below). Both native add-ons check `mods/mod_load_order.txt` at startup.
A line containing just `retro` enables them. With `-- retro` or no entry,
neither add-on changes graphics pipelines and ReShade effects stay off.
The proxy remains installed. decktide leaves game settings alone. Use
native resolution with temporal AA and upscaling off for crisp textures
and particle edges. Keep world-space motion vectors enabled for the tested material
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
  from the pinned ReShade installer and DirectX Shader Compiler release.
  Linux also retrieves the x64 shader
  compiler from the Microsoft Windows SDK NuGet package. Windows uses
  the system compiler. `--offline FOLDER` uses only local archives. The
  names and SHA-256 values are in `retro/retro_assets.py`.
- The scripts select a native 1280 × 720 window, object LOD 0.5, no
  temporal AA, jitter, frame generation or upscaling. Lighting is unchanged.
  Use `--materials off` to disable both facets and pixel textures or `--preset foundry` to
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

For the pixel texture look in the standard Steam game, keep the
**Particles.ini** preset and turn on **Options → Mod Options → Retro →
Pixel textures**. The switch starts off, including for existing profiles.
Leave **Facets** on for the flat look or turn it off to keep the original
material shading. Neither switch changes the resolution or the HUD.

The material add-on matches both shaders of each supported pair and
requires seven render targets. On the matching skin, walker, fabric and
terrain materials, it reads one texel from one mip level per base color
layer. It keeps the game's fabric cutouts and respects the finest mip
available while textures stream in. Other materials retain their usual
filtering. Coverage can vary between game updates and scenes.

In `binaries/ReShade.log`, look for `retro_order materials=1`, then
`pixel_textures=1` after the setting is saved. The periodic and exit
`retro_texture_stats` lines count pipeline creations and uses for each
material. An increasing `binds` count shows the effect is in use.

Press **Home** to open ReShade. Select **Foundry.ini** for a point-sampled
640 × 360 grid across the entire frame, including the HUD. Select
**Particles.ini** to return. Its only technique is **PaletteDither**,
because the particle add-on runs during the game's own draws. Turn off
**Palette dither** in Mod Options to restore the game's original colors.

The particle add-on uses variable rate shading (VRS) on matching
transparent HDR particle draws. It keeps the game's depth test, per-pixel
coverage, draw order and blending. Sizes divisible by 4 shade with 4 × 4
VRS, other even sizes with 2 × 2 and odd sizes at full rate. Basic VRS
supports 2 × 2 only. Without VRS, particle shading stays at native
resolution. Particle decals can match the sprite path. Decals drawn as
geometry retain normal detail.

## Settings

Open **Options**, then **Mod Options**, and select **Retro**. The page is
in English or Russian, following the game language.

- **Facets** (on): flat faceted shading from the material add-on.
- **Facet scope** (`characters`): `characters` covers enemies, heroes and
  weapons, `all` also static scenery.
- **Pixel textures** (off) selects nearest-neighbor filtering on supported
  base colors independently of **Facets** and **Pixel effects**.
- **Pixel effects** (on): coarse cells and screen-door dither for fire,
  smoke, blood, water and glass. Off leaves effects as the game draws them.
- **Fire cell**, **Effect cell**, **Water cell** (4, 8 and 8): the effect
  pixel size, 2 to 16 screen pixels, for the lingering flame, for smoke,
  spray, flashes and blood, and for water, puddles, glass and other lit
  transparent surfaces.
- **Opacity floor** (25 %, 0 to 90): leaves out effect cells whose
  coverage, or brightness for glowing effects, is below it, so thin haze
  does not cover the screen with a sparse grid while dense smoke and fire
  stay. Water and other lit transparent surfaces ignore this threshold.
- **Transparency grid** (50 %) sets the strength of the screen-door
  pattern on supported effects. At 0 % the blocks keep their native
  blending. At 100 % they use the rc11 grid. Values in between mix
  the two. Cell size and the opacity floor work across the whole range.
  Surfaces that use straight alpha retain their native blend and VRS.
- **Palette dither** (on): the full-screen palette pass.
- **HUD** (`dither`): `dither` dithers the HUD with the scene, `palette`
  snaps UI pixels to the palette without the dither pattern, `clean`
  leaves the HUD as the game draws it, except while a level loads, when it
  is dithered. `palette` needs ReShade's performance mode off.

Retro saves edits after 80 ms without a change, every half second during
a continuous drag, or on the next update after closing the page. The
particle add-on checks for saved settings every 100 ms while frames are
flowing. Recently drawn effects get priority. Other effects request the
latest settings when they next appear. Until a new shader is ready, the
previous shader and shading rate stay together. If the shader cannot be
patched, the game uses its original shader with the new hardware shading
rate. Leave **Palette dither** in either state. Facet scope and HUD mode
apply after a restart.

In `ReShade.log`, `retro_dither cells` records receipt of a change.
`retro_dither applied` records the first use of the requested settings
for each changed effect type. `first_bind_ms` measures the time between
those events, including any time the effect was absent or disabled.
It excludes menu input, file polling and display latency.

DMF saves the defaults on the first start with the mod. Until then, and
without DMF, the add-ons use `FireCell`, `EffectCell`, `WaterCell`,
`OpacityFloor`, `TransparencyGrid`, `FacetScope` and `HudMode` from the
`[RetroEffects]` section of `ReShade.ini`. Setting `HudMode=clean` there
processes the scene before the game draws its UI. A value saved in Mod
Options overrides the same key there. Disabling the mod in the load order
still turns everything off.

## Build and verify

From the repository root, `python3 -IB retro/build.py --yes` produces
`build/retro.zip` and prints its SHA-256. Add `--offline FOLDER` to use
the pinned local ReShade setup and DirectX Shader Compiler archives. The
builder refuses to overwrite a different archive. The ZIP places the x64
`dxcompiler.dll` and `dxil.dll` of DXC 1.10.2611 next to the add-ons in
`Retro/Addons`. The Microsoft D3DCompiler is excluded from the ZIP.

On x86-64 Linux, `./retro/native/build_materials.sh --yes build` rebuilds
Materials. Add `--particles` before the output directory for Particles.
The build verifies each tool archive and checks each output DLL against
the installer digest. Run `python3 -B -m unittest discover -s retro/tests`
with Bash, a C++20 compiler and PowerShell 7 available. Set
`RETRO_TEST_ARCHIVES` to the directory with the verified archives for
the real installer fixtures. Put `dxc` on `PATH` for the shader tests.
The tests do not need the game. The
optional shader check in `retro/tests/check_effect.sh` takes `--yes`,
the ReShade API 21 source tree pinned in `retro/native/material_tools.sh`
and the path to DXC. It checks both passes at five resolutions.

## License

Original code is available under **MIT OR Apache-2.0**. See
`LICENSE-MIT`, `LICENSE-APACHE` and `NOTICE` for the license texts and
third-party terms. ReShade is distributed under its BSD 3-Clause license.
The DirectX Shader Compiler libraries are distributed under the Microsoft
Software License Terms for the DirectX Shader Compiler.
