#using scripts\shared\callbacks_shared;
#using scripts\shared\clientfield_shared;
#using scripts\shared\flag_shared;
#using scripts\zm\_zm;
#using scripts\zm\_zm_utility;
#using scripts\zm\zm_zod_ee;
#using scripts\zm\zm_zod_sword_quest;
#using scripts\zm\zm_zod_util;

#insert scripts\shared\shared.gsh;

#namespace more_players_zod;

detour zm_zod_ee<scripts\zm\zm_zod_ee.gsc>::function_353871a(var_ee1ff130, owner)
{
	level endon(#"ee_keeper_resurrection_failed");
	level endon(#"hash_26f14b55");
	self.health = 1000000;
	self.team = "allies";
	self setteam(self.team);
	self.owner = owner;
	self setowner(owner);
	var_9124cf71 = 0;
	var_a62764b3 = 2400 + -1600 * ((min(level.activeplayers.size, 4) - 1) / 3);
	while (true)
	{
		self waittill(#"damage", amount, attacker, direction_vec, point, type, tagname, modelname, partname, weapon);
		self.health = 1000000;
		if (isdefined(level.var_ad555b99) && level.var_ad555b99)
			return;
		if (type === "MOD_CRUSH")
			return;
		if (!(isdefined(zm::is_idgun_damage(weapon)) && zm::is_idgun_damage(weapon)))
		{
			if (!isdefined(attacker.archetype))
				continue;
			if (attacker.archetype !== "margwa" && attacker.archetype !== "zombie" && !isvehicle(attacker))
				continue;
		}
		var_9124cf71 = var_9124cf71 + amount;
		if (var_9124cf71 >= var_a62764b3)
		{
			self playsound("zmb_zod_totem_breakapart");
			self clientfield::set("totem_state_fx", 5);
			if (isdefined(var_ee1ff130))
				level thread zm_zod_ee::function_3089f820(var_ee1ff130);
			else
				level thread zm_zod_ee::function_3089f820();
			return;
		}
	}
}

function twin_can_take(player, n_char_index)
{
	return player.characterindex === n_char_index && level clientfield::get("keeper_quest_state_" + n_char_index) === 8 && isdefined(player.sword_quest) && player.sword_quest.upgrade_stage == 1;
}

detour zm_zod_sword<scripts\zm\zm_zod_sword_quest.gsc>::function_c722bbbb(player)
{
	if (isdefined(player.beastmode) && player.beastmode || player flag::get("waiting_for_upgraded_sword"))
	{
		self.hint_string = &"";
		return false;
	}
	n_char_index = self.stub.n_char_index;
	n_quest_state = level clientfield::get("keeper_quest_state_" + n_char_index);
	if (n_quest_state === 6 && player zm_zod_sword::has_sword(1))
	{
		self.hint_string = &"ZM_ZOD_KEEPER_SWORD_PLACE";
		return true;
	}
	if (n_quest_state === 7 || twin_can_take(player, n_char_index))
	{
		self.hint_string = &"ZM_ZOD_KEEPER_SWORD_PICKUP";
		return true;
	}
	if (player.characterindex === n_char_index)
	{
		self.hint_string = &"ZM_ZOD_KEEPER_EGG_CANNOT_PICKUP";
		return false;
	}
	self.hint_string = &"";
	return false;
}

detour zm_zod_sword<scripts\zm\zm_zod_sword_quest.gsc>::function_2bca570()
{
	while (true)
	{
		self waittill("trigger", player);
		if (player zm_utility::in_revive_trigger() || player.is_drinking > 0 || !zm_utility::is_player_valid(player))
			continue;
		if (player.characterindex !== self.stub.n_char_index || player flag::get("waiting_for_upgraded_sword"))
			continue;
		if (twin_can_take(player, self.stub.n_char_index))
		{
			player thread zm_zod_util::show_infotext_for_duration("ZM_ZOD_UI_LVL2_SWORD_PICKUP", 3.5);
			player zm_zod_sword::give_sword(2, 1);
			break;
		}
		n_quest_state = level clientfield::get("keeper_quest_state_" + self.stub.n_char_index);
		if (n_quest_state !== 6 && n_quest_state !== 7)
			continue;
		level thread zm_zod_sword::function_e5a7a0eb(self.stub, player, n_quest_state);
		break;
	}
}

detour zm_zod_ee<scripts\zm\zm_zod_ee.gsc>::function_189ed812()
{
	callback::on_connect(&zm_zod_ee::function_7a1d4697);
	zm_zod_ee::function_1b6ee215();
	level flag::wait_till("ritual_pap_complete");
	zm_zod_ee::function_8a05e65();
	level flag::wait_till("ee_begin");
	zm_zod_ee::ee_begin();
	zm_zod_ee::function_2e77f7bf();
	zm_zod_ee::function_db49b939();
	if (level.players.size >= 4 || IS_TRUE(level.var_421ff75e))
	{
		level clientfield::set("ee_quest_state", 3);
		for (i = 1; i < 5; i++)
		{
			level clientfield::set("ee_keeper_" + zm_zod_ee::function_d93f551b(i) + "_state", 8);
			wait 0.1;
		}
		zm_zod_ee::function_db8d1f6e();
		zm_zod_ee::ee_ending();
	}
	else
	{
		level clientfield::set("ee_quest_state", 2);
	}
	foreach (player in level.activeplayers)
		player zm_zod_sword::give_sword(2, 1);
}
