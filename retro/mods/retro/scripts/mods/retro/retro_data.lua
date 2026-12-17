local mod = get_mod("retro")

local function cell(setting_id, default_value)
	return {
		setting_id = setting_id,
		type = "numeric",
		default_value = default_value,
		range = {2, 16},
		decimals_number = 0,
	}
end

return {
	name = mod:localize("mod_name"),
	description = mod:localize("mod_description"),
	options = {
		widgets = {
			{
				setting_id = "facets",
				type = "checkbox",
				default_value = true,
			},
			{
				setting_id = "facet_scope",
				type = "dropdown",
				default_value = "characters",
				options = {
					{text = "facet_scope_characters", value = "characters"},
					{text = "facet_scope_all", value = "all"},
				},
			},
			{
				setting_id = "pixel_textures",
				type = "checkbox",
				default_value = false,
			},
			{
				setting_id = "pixel_effects",
				type = "checkbox",
				default_value = true,
			},
			cell("fire_cell", 4),
			cell("effect_cell", 8),
			cell("water_cell", 8),
			{
				setting_id = "opacity_floor",
				type = "numeric",
				default_value = 25,
				range = {0, 90},
				decimals_number = 0,
			},
			{
				setting_id = "transparency_grid",
				type = "numeric",
				default_value = 50,
				range = {0, 100},
				decimals_number = 0,
			},
			{
				setting_id = "palette_dither",
				type = "checkbox",
				default_value = true,
			},
			{
				setting_id = "hud_mode",
				type = "dropdown",
				default_value = "dither",
				options = {
					{text = "hud_mode_dither", value = "dither"},
					{text = "hud_mode_palette", value = "palette"},
					{text = "hud_mode_clean", value = "clean"},
				},
			},
		},
	},
}
