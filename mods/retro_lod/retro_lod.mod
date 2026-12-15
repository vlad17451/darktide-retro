return {
	run = function()
		fassert(rawget(_G, "new_mod"), "Retro LOD requires Darktide Mod Framework.")
		new_mod("retro_lod", {
			mod_script = "retro_lod/scripts/mods/retro_lod/retro_lod",
		})
	end,
	packages = {},
}
