local root = ...
local expected = {
	{"facets", "checkbox", true},
	{"facet_scope", "dropdown", "characters", {"characters", "all"}},
	{"pixel_textures", "checkbox", false},
	{"pixel_effects", "checkbox", true},
	{"fire_cell", "numeric", 4, {2, 16}},
	{"effect_cell", "numeric", 8, {2, 16}},
	{"water_cell", "numeric", 8, {2, 16}},
	{"opacity_floor", "numeric", 25, {0, 90}},
	{"transparency_grid", "numeric", 50, {0, 100}},
	{"palette_dither", "checkbox", true},
	{"hud_mode", "dropdown", "dither", {"dither", "palette", "clean"}},
}
local mod = {
	localize = function(_, key) return key end,
}

local saves = 0
local dmf = {
	save_unsaved_settings_to_file = function() saves = saves + 1 end,
}

function get_mod(name)
	if name == "DMF" then
		return dmf
	end
	assert(name == "retro")
	return mod
end

local options_open = true
Managers = {
	ui = {
		view_active = function(_, view_name)
			return view_name == "dmf_options_view" and options_open
		end,
	},
}

local function saves_soon_after_a_change()
	mod.update(1)
	assert(saves == 0)
	mod.on_setting_changed("effect_cell")
	mod.update(0.05)
	assert(saves == 0)
	mod.update(0.05)
	assert(saves == 1)
	mod.update(1)
	assert(saves == 1)
end

local function coalesces_a_drag_but_still_saves_during_it()
	saves = 0
	for _ = 1, 20 do
		mod.on_setting_changed("transparency_grid")
		mod.update(0.0625)
	end
	assert(saves >= 1 and saves <= 2, saves)
	local during_drag = saves
	mod.update(0.2)
	assert(saves == during_drag + 1)
	mod.update(1)
	assert(saves == during_drag + 1)
end

local function saves_at_once_when_the_options_close()
	saves = 0
	mod.on_setting_changed("opacity_floor")
	mod.update(0.01)
	assert(saves == 0)
	options_open = false
	mod.update(0.01)
	assert(saves == 1)
	mod.update(1)
	assert(saves == 1)
	options_open = true
end

local function saves_without_the_ui_manager()
	saves = 0
	local ui = Managers.ui
	Managers.ui = nil
	mod.on_setting_changed("fire_cell")
	mod.update(0.2)
	assert(saves == 1)
	Managers.ui = ui
end

local function translated(localization, key)
	local entry = localization[key]
	assert(entry and type(entry.en) == "string" and type(entry.ru) == "string", key)
	assert(#entry.en > 0 and #entry.ru > 0 and entry.en ~= entry.ru, key)
end

local function formats_without_arguments(localization)
	for key, entry in pairs(localization) do
		for language, text in pairs(entry) do
			local formatted, result = pcall(string.format, text)
			assert(formatted, key .. "." .. language .. ": " .. tostring(result))
		end
	end
end

fassert = assert
local registered = false
function new_mod(name, paths)
	assert(name == "retro")
	local localization = dofile(root .. paths.mod_localization .. ".lua")
	local data = dofile(root .. paths.mod_data .. ".lua")
	assert(not data.is_togglable)
	formats_without_arguments(localization)
	translated(localization, "mod_name")
	translated(localization, "mod_description")
	translated(localization, "transparency_grid_description")
	assert(localization.transparency_grid.ru == "Сетка прозрачности")
	local widgets = data.options.widgets
	assert(#widgets == #expected)
	for index, wanted in ipairs(expected) do
		local widget = widgets[index]
		local setting_id, kind, default_value, extent = wanted[1], wanted[2], wanted[3], wanted[4]
		assert(widget.setting_id == setting_id and widget.type == kind and widget.default_value == default_value, setting_id)
		translated(localization, setting_id)
		if localization[setting_id .. "_description"] then
			translated(localization, setting_id .. "_description")
		end
		if kind == "numeric" then
			assert(widget.range[1] == extent[1] and widget.range[2] == extent[2] and widget.decimals_number == 0, setting_id)
		elseif kind == "dropdown" then
			assert(#widget.options == #extent, setting_id)
			for option_index, value in ipairs(extent) do
				assert(widget.options[option_index].value == value, setting_id)
				translated(localization, widget.options[option_index].text)
			end
		end
	end
	dofile(root .. paths.mod_script .. ".lua")
	saves_soon_after_a_change()
	coalesces_a_drag_but_still_saves_during_it()
	saves_at_once_when_the_options_close()
	saves_without_the_ui_manager()
	registered = true
end

local definition = dofile(root .. "retro/retro.mod")
definition.run()
assert(registered)
print("mod options ok")
