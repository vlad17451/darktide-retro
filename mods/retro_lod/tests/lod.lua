local mod = {}
local manager = {}
local modes = {}

function mod:io_dofile(path)
	return dofile("mods/" .. path .. ".lua")
end

function mod:hook(target, name, callback)
	if target == "UnitSpawnerManager" then
		target = manager
	end
	local original = assert(target[name], name)
	target[name] = function(...) return callback(original, ...) end
end

function mod:hook_safe(target, name, callback)
	self:hook(target, name, function(original, ...)
		original(...)
		callback(...)
	end)
end

function fassert(value, message) assert(value, message) end
function get_mod(name)
	assert(name == "retro_lod")
	return mod
end

function new_mod(name, descriptor)
	assert(name == "retro_lod")
	dofile("mods/" .. descriptor.mod_script .. ".lua")
end

BoneLod = {
	USE_ALL_BONE_LOD = 0,
	USE_ALL_EXCEPT_ROOT_BONE_LOD = 1,
	USE_HIGHEST_NON_ROOT_BONE_LOD = 2,
	init = function(near, far, mode)
		modes[#modes + 1] = { near, far, mode }
	end,
}

local function set_height(selector, height)
	assert(not selector.applied)
	selector.applied = true
	selector.height = height
end

Unit = {
	num_lod_groups = function(unit) return #unit.groups end,
	num_lod_objects = function(unit) return #unit.objects end,
	lod_group = function(unit, index) return assert(unit.groups[index]) end,
	lod_object = function(unit, index) return assert(unit.objects[index]) end,
}
local function select_step(selector, step)
	selector.height = nil
	selector.step = step
end

LODGroup = { set_static_height = set_height, set_static_select = select_step }
LODObject = { set_static_height = set_height, set_static_select = select_step }
manager.spawn_unit = function(self, name, groups, objects)
	return { name = name, groups = groups, objects = objects }
end
manager._register_spawned_units = function(self, level, units)
	level.units = units
end

dofile("mods/retro_lod/retro_lod.mod").run()
for mode = 0, 2 do
	BoneLod.init(7, 8, mode)
	local state = modes[mode + 1]
	assert(state[3] == mode)
	if mode == BoneLod.USE_HIGHEST_NON_ROOT_BONE_LOD then
		assert(state[1] == 7 and state[2] == 8)
	else
		assert(state[1] == 0.01 and state[2] == 0.02)
	end
end
assert(#modes == 3)

local groups = { {}, {} }
local objects = { {}, {}, {} }
local unit = manager:spawn_unit("actor", groups, objects)
assert(unit.name == "actor")
for _, selector in ipairs({ groups[1], groups[2], objects[1], objects[2], objects[3] }) do
	assert(selector.height and selector.height >= 0 and selector.height < 0.001)
end
assert(manager:spawn_unit("empty", {}, {}).name == "empty")

local level = {}
local level_units = { { groups = { {} }, objects = {} }, { groups = {}, objects = { {} } } }
manager:_register_spawned_units(level, level_units)
assert(level.units == level_units)
assert(level.units[1].groups[1].height == groups[1].height)
assert(level.units[2].objects[1].height == objects[1].height)

LODGroup.set_static_select(groups[1], 0)
LODObject.set_static_select(objects[1], 0)
assert(groups[1].step == 0 and not groups[1].height)
assert(objects[1].step == 0 and not objects[1].height)
LODObject.set_static_select(objects[1], -1)
assert(objects[1].step == -1 and not objects[1].height)
