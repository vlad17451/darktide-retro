return {
	run = function()
		fassert(rawget(_G, "new_mod"), "Retro requires Darktide Mod Framework.")
		new_mod("retro", {
			mod_script = "retro/scripts/mods/retro/retro",
			mod_data = "retro/scripts/mods/retro/retro_data",
			mod_localization = "retro/scripts/mods/retro/retro_localization",
		})
	end,
	packages = {},
}
