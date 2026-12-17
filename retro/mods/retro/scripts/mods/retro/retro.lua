local mod = get_mod("retro")
local dmf = get_mod("DMF")

local save_delay = 0.5
local seconds_until_save

mod.on_setting_changed = function()
	seconds_until_save = save_delay
end

mod.update = function(dt)
	if not seconds_until_save then
		return
	end
	seconds_until_save = seconds_until_save - dt
	if seconds_until_save > 0 then
		return
	end
	seconds_until_save = nil
	dmf.save_unsaved_settings_to_file()
end
