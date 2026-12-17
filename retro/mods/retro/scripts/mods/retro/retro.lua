local mod = get_mod("retro")
local dmf = get_mod("DMF")

local quiet_delay = 0.08
local longest_delay = 0.5
local seconds_until_quiet
local seconds_until_forced

local function options_are_open()
	local ui = Managers and Managers.ui
	return ui ~= nil and ui:view_active("dmf_options_view")
end

mod.on_setting_changed = function()
	seconds_until_quiet = quiet_delay
	seconds_until_forced = seconds_until_forced or longest_delay
end

mod.update = function(dt)
	if not seconds_until_quiet then
		return
	end
	seconds_until_quiet = seconds_until_quiet - dt
	seconds_until_forced = seconds_until_forced - dt
	local is_due = seconds_until_quiet <= 0 or seconds_until_forced <= 0 or not options_are_open()
	if not is_due then
		return
	end
	seconds_until_quiet = nil
	seconds_until_forced = nil
	dmf.save_unsaved_settings_to_file()
end
