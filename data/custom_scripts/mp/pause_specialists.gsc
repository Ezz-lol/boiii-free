#using scripts\shared\callbacks_shared;
#using scripts\shared\system_shared;
#using scripts\shared\util_shared;
#using scripts\shared\abilities\_ability_util;

#insert scripts\shared\shared.gsh;
#insert scripts\shared\statstable_shared.gsh;
#insert scripts\shared\abilities\_ability_util.gsh;

#namespace pause_specialists;

#define BLACKJACK_INDEX 9

REGISTER_SYSTEM("pause_specialists", &init, undefined)

function init()
{
	if (!IsDedicated())
		return;
	// Body indices follow the MP hero list. Resolve both choices independently of
	// the character the player brought into this map.
	level.boiii_hero_weapons = array("hero_gravityspikes", "hero_bowlauncher", "hero_lightninggun",
		"hero_pineapplegun", "hero_annihilator", "hero_chemicalgelgun", "hero_minigun", "hero_armblade", "hero_flamethrower");
	level.boiii_hero_abilities = array("gadget_speed_burst", "gadget_vision_pulse", "gadget_flashback",
		"gadget_armor", "gadget_combat_efficiency", "gadget_resurrect", "gadget_clone", "gadget_camo", "gadget_heat_wave");
	callback::on_start_gametype(&begin_match);
	callback::on_connect(&connected);
	callback::on_spawned(&spawned);
}

function allow_selection()
{
	return !IsArenaMode() && !GetGametypeSetting("pregameDraftEnabled")
		&& !GetGametypeSetting("pregameItemVoteEnabled") && !GetGametypeSetting("disableClassSelection")
		&& !GetDvarInt("tu11_enableClassicMode") && GetDvarInt("gadgetEnabled")
		&& !isDefined(level.giveCustomLoadout) && !isDefined(level.giveCustomCharacters)
		&& self GetSpecialistIndex() != BLACKJACK_INDEX;
}

function opening_countdown()
{
	return isDefined(level.inPrematchPeriod) && level.inPrematchPeriod
		&& game["state"] == "playing" && game["roundsplayed"] == 0
		&& !(isDefined(level.prematch_over) && level.prematch_over);
}

// Keep round restarts in game[]. Only a map change promotes pending selections.
function begin_match()
{
	map = GetDvarString("mapname");
	if (isDefined(game["boiii_specialists_map"]) && game["boiii_specialists_map"] == map)
		return;
	game["boiii_specialists_map"] = map;
	game["boiii_specialists"] = [];
	game["boiii_specialists_pending"] = [];
	game["boiii_specialists_rows"] = [];
	for (i = 0; i < 64; i++)
	{
		name = "boiii_nextSpecialist" + i;
		raw = GetDvarString(name);
		if (raw == "")
			continue;
		SetDvar(name, "");
		row = StrTok(raw, ":");
		if (row.size == 3)
			game["boiii_specialists"][row[0]] = array(int(row[1]), int(row[2]));
	}
}

function stash(key, pick)
{
	index = self GetEntityNumber();
	old = game["boiii_specialists_rows"][key];
	name = "boiii_nextSpecialist" + index;
	value = key + ":" + pick[0] + ":" + pick[1];
	SetDvar(name, value);
	if (GetDvarString(name) != value)
		return false;
	if (isDefined(old) && old != index)
	{
		name = "boiii_nextSpecialist" + old;
		row = StrTok(GetDvarString(name), ":");
		if (row.size && row[0] == key)
			SetDvar(name, "");
	}
	game["boiii_specialists_rows"][key] = index;
	return true;
}

function valid_selection(pick)
{
	if (!isDefined(pick) || pick[0] < 0 || pick[0] >= BLACKJACK_INDEX || pick[1] <= 0 || pick[1] >= STATS_TABLE_MAX_ITEMS)
		return false;
	item = pick[1];
	ref = GetRefFromItemIndex(item);
	if (!isDefined(ref) || (ref != level.boiii_hero_weapons[pick[0]] && ref != level.boiii_hero_abilities[pick[0]]))
		return false;
	if (IsItemRestricted(ref))
		return false;
	return SessionModeIsPrivate() || (!self IsItemLocked(item) && self IsItemPurchased(item));
}

function equip(pick)
{
	previous = self GetCharacterBodyType();
	if (previous != pick[0])
		self SetCharacterBodyType(pick[0]);

	// valid_selection checked the pair before changing the body. The profile's
	// equipped specialist can still refer to the old character here.
	ref = GetRefFromItemIndex(pick[1]);
	isWeapon = ref == level.boiii_hero_weapons[pick[0]];
	if (self GetCharacterBodyType() != pick[0])
		return false;
	if (ref == "hero_minigun")
	{
		model = self GetCharacterBodyModel();
		if (isDefined(model) && IsSubStr(model, "body3"))
			ref = "hero_minigun_body3";
	}
	weapon = GetWeapon(ref);
	if (weapon == level.weaponNone || weapon == level.weaponNull)
	{
		if (previous != pick[0])
			self SetCharacterBodyType(previous);
		return false;
	}

	if (self HasWeapon(weapon, true))
		return true;
	previousWeapon = self.heroWeapon;
	previousGadget = self.grenadeTypeSpecial;
	hadWeapon = isDefined(previousWeapon) && previousWeapon != level.weaponNone && self HasWeapon(previousWeapon, true);
	hadGadget = isDefined(previousGadget) && previousGadget != level.weaponNone && self HasWeapon(previousGadget, true);
	if (hadWeapon)
		self TakeWeapon(previousWeapon);
	if (hadGadget)
		self TakeWeapon(previousGadget);
	self GiveWeapon(weapon);
	if (!self HasWeapon(weapon, true))
	{
		if (previous != pick[0])
			self SetCharacterBodyType(previous);
		if (hadWeapon)
			self GiveWeapon(previousWeapon);
		if (hadGadget)
		{
			self GiveWeapon(previousGadget);
			self SetWeaponAmmoClip(previousGadget, previousGadget.startammo);
			self SwitchToOffhand(previousGadget);
		}
		return false;
	}
	self.heroWeapon = undefined;
	self.grenadeTypeSpecial = level.weaponNone;
	self.grenadeTypeSpecialCount = 0;
	if (isWeapon)
		self.heroWeapon = weapon;
	else
	{
		self SetWeaponAmmoClip(weapon, weapon.startammo);
		self SwitchToOffhand(weapon);
		self.grenadeTypeSpecial = weapon;
		self.grenadeTypeSpecialCount = weapon.startammo;
	}
	// giveLoadout_finalize has already cleared the first-spawn flag.
	if (opening_countdown())
	{
		slot = self GadgetGetSlot(weapon);
		if (slot >= GADGET_HELD_0 && slot < GADGET_HELD_COUNT)
		{
			self GadgetPowerReset(slot);
			self GadgetCharging(slot, true);
		}
	}
	else
		self ability_util::gadget_reset(weapon, self.pers["changed_class"], !util::isOneRound(), util::isFirstRound());
	return true;
}

function connected()
{
	if (self IsTestClient())
		return;
	begin_match();
	key = "u" + self GetXuid();
	self.boiii_specialist_key = key;
	self thread listen(key);
	self thread watch_loadout(key);
	pick = game["boiii_specialists_pending"][key];
	if (!isDefined(pick))
		pick = game["boiii_specialists"][key];
	if (isDefined(pick) && self allow_selection() && self valid_selection(pick))
		self stash(key, pick);
}

// The stock loadout is complete here, before on_spawned clears the saved gadget power.
function watch_loadout(key)
{
	self endon("disconnect");
	for (;;)
	{
		self waittill("loadout_given");
		self apply_active(key);
	}
}

// Verify the final spawn even if the notification was missed or a later
// loadout change replaced our selection. equip leaves an equipped item alone.
function spawned()
{
	if (!isDefined(self.boiii_specialist_key))
		return;
	self endon("disconnect");
	self endon("death");
	waittillframeend;
	if (isAlive(self) && self.sessionstate == "playing")
		self apply_active(self.boiii_specialist_key);
}

function apply_active(key)
{
	pick = game["boiii_specialists"][key];
	if (!isDefined(pick))
		return;
	self.boiii_specialist_failed = !self allow_selection() || !self valid_selection(pick) || !self equip(pick);
	if (self.boiii_specialist_failed || isDefined(game["boiii_specialists_pending"][key]))
		return;

	// Unlock data can arrive after on_connect. Carry the validated pick forward once it is equipped.
	row = game["boiii_specialists_rows"][key];
	if (!isDefined(row) || row != self GetEntityNumber())
		self stash(key, pick);
}

function selected_item(key)
{
	pick = game["boiii_specialists_pending"][key];
	if (!isDefined(pick))
		pick = game["boiii_specialists"][key];
	if (isDefined(pick))
		return pick[1];
	item = self GetLoadoutItem(0, "heroWeapon");
	if (!isDefined(item) || item <= 0)
		item = self GetLoadoutItem(0, "heroGadget");
	if (!isDefined(item) || item <= 0 || item >= STATS_TABLE_MAX_ITEMS)
		return 0;
	return item;
}

function submit(key, pick)
{
	if (!self valid_selection(pick))
		return "rejected";
	if (!opening_countdown())
	{
		if (!self stash(key, pick))
			return "rejected";
		game["boiii_specialists_pending"][key] = pick;
		return "queued";
	}

	if (isAlive(self) && self.sessionstate == "playing" && isDefined(self.class_num_for_global_weapons)
		&& !self equip(pick))
		return "rejected";
	game["boiii_specialists"][key] = pick;
	self.boiii_specialist_failed = false;
	game["boiii_specialists_pending"][key] = undefined;
	self stash(key, pick);
	return "active";
}

function listen(key)
{
	self endon("disconnect");
	for (;;)
	{
		self waittill("menuresponse", menu, response);
		if (menu != "ingame_options" || !isString(response) || response.size > 24 || getSubStr(response, 0, 4) != "sp1:")
			continue;
		req = StrTok(response, ":");
		if (req.size != 3 && req.size != 5)
			continue;
		controller = int(req[1]);
		serial = int(req[2]);
		if (controller < 0 || controller > 7 || serial < 1 || serial > 999999)
			continue;
		canonical = "sp1:" + controller + ":" + serial;
		if (req.size == 5)
		{
			pick = array(int(req[3]), int(req[4]));
			canonical += ":" + pick[0] + ":" + pick[1];
		}
		if (response != canonical)
			continue;

		now = GetTime();
		if (isDefined(self.boiii_specialist_time) && now - self.boiii_specialist_time < 100)
			continue;
		self.boiii_specialist_time = now;
		if (isDefined(self.boiii_specialist_request) && self.boiii_specialist_request == response)
		{
			self setclientdvar(self.boiii_specialist_reply);
			continue;
		}

		state = "disabled";
		item = 0;
		if (self allow_selection())
		{
			state = "active";
			if (req.size == 5)
				state = self submit(key, pick);
			else if (isDefined(game["boiii_specialists_pending"][key]))
				state = "queued";
			else if (isDefined(self.boiii_specialist_failed) && self.boiii_specialist_failed)
				state = "failed";
			item = self selected_item(key);
		}
		reply = "boiii_specialistReply" + controller + " " + serial + ":" + state + ":" + item;
		self.boiii_specialist_request = undefined;
		if (req.size == 5)
		{
			self.boiii_specialist_request = response;
			self.boiii_specialist_reply = reply;
		}
		self setclientdvar(reply);
	}
}
