#using scripts\codescripts\struct;
#using scripts\shared\ai\zombie_utility;
#using scripts\shared\array_shared;
#using scripts\shared\exploder_shared;
#using scripts\shared\flag_shared;
#using scripts\zm\zm_island_pap_quest;

#namespace more_players_island;

detour zm_island_pap_quest<scripts\zm\zm_island_pap_quest.gsc>::defend_start()
{
	while (!level flag::exists("penstock_debris_cleared"))
		wait 1;
	spawn_points = struct::get_array("defend_valve_spawnpt");
	level.var_74049442 = 0;
	counts = array(8, 10, 14, 18);
	max_alive = counts[int(max(1, min(level.players.size, 4))) - 1];
	level flag::wait_till("penstock_debris_cleared");
	level.mdl_gate.v_org = level.mdl_gate.origin;
	level.mdl_gate.v_pos = struct::get(level.mdl_gate.target).origin;
	level.mdl_clip solid();
	level.mdl_clip disconnectpaths();
	level.mdl_gate moveto(level.mdl_gate.v_pos, 3);
	level.mdl_gate playsound("zmb_papquest_defend_gate_close");
	exploder::exploder("fxexp_202");
	level.disable_nuke_delay_spawning = 1;
	level flag::clear("spawn_zombies");
	level thread zm_island_pap_quest::function_3d4e00c();
	exploder::exploder("lgt_penstock_event");
	while (level.var_74049442 < 13)
	{
		spawn_points = array::randomize(spawn_points);
		for (i = 0; i < spawn_points.size; i++)
		{
			while (getfreeactorcount() < 1)
				wait 0.05;
			while (zm_island_pap_quest::function_a3ebebe() >= max_alive)
				wait 0.05;
			ai_zombie = zombie_utility::spawn_zombie(level.zombie_spawners[0], "defend_zombie", spawn_points[i]);
			if (isdefined(ai_zombie))
			{
				if (isdefined(spawn_points[i].script_int))
					ai_zombie.var_57b55f08 = 1;
				ai_zombie thread zm_island_pap_quest::function_2392e644();
				level.var_74049442++;
				if (level.var_74049442 >= 13)
					break;
				wait 1.5;
			}
		}
		wait 0.1;
	}
}
