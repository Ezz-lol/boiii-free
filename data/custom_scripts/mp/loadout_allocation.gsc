#using scripts\mp\gametypes\_loadout;

#namespace loadout_allocation;

detour loadout<scripts\mp\gametypes\_loadout.gsc>::setClass(newClass)
{
	if (is_over_allocated(newClass))
	{
		newClass = level.defaultClass;
		self.pers["class"] = newClass;
	}
	self.curClass = newClass;
}

function is_over_allocated(weaponclass)
{
	if (!isdefined(weaponclass) || !IsPlayer(self) || self IsTestClient())
		return false;
	if (!isdefined(level.maxAllocation) || level.maxAllocation <= 0 || !isdefined(level.defaultClass))
		return false;
	if (!IsSubStr(weaponclass, "CLASS_CUSTOM"))
		return false;

	class_num = int(weaponclass[weaponclass.size - 1]) - 1;
	if (class_num == -1)
		class_num = 9;

	return self GetLoadoutAllocation(class_num) > level.maxAllocation;
}
