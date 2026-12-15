local mod = get_mod("retro_lod")
local profile = assert(mod:io_dofile("retro_lod/scripts/mods/retro_lod/profile"))
local minimum_height = 1 / 65536

local function simplify(unit)
	for index = 1, Unit.num_lod_groups(unit) do
		LODGroup.set_static_height(Unit.lod_group(unit, index), minimum_height)
	end
	for index = 1, Unit.num_lod_objects(unit) do
		LODObject.set_static_height(Unit.lod_object(unit, index), minimum_height)
	end
end

if profile.meshes then
	mod:hook("UnitSpawnerManager", "spawn_unit", function(original, self, ...)
		local unit = original(self, ...)
		simplify(unit)
		return unit
	end)

	mod:hook_safe("UnitSpawnerManager", "_register_spawned_units", function(self, level, units)
		for _, unit in ipairs(units) do
			simplify(unit)
		end
	end)
end

if not profile.bones then
	return
end

mod:hook(BoneLod, "init", function(original, near, far, mode)
	local has_camera = mode == BoneLod.USE_ALL_BONE_LOD or mode == BoneLod.USE_ALL_EXCEPT_ROOT_BONE_LOD
	if not has_camera then
		return original(near, far, mode)
	end
	return original(0.01, 0.02, mode)
end)
