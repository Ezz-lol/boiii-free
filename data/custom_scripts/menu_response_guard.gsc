#using scripts\shared\callbacks_shared;

#namespace menu_response_guard;

detour callback<scripts\shared\callbacks_shared.gsc>::CodeCallback_MenuResponse(action, arg)
{
	if (is_host_only_response(arg) && !self IsHost())
		return;

	if (!isdefined(level.MenuResponseQueue))
	{
		level.MenuResponseQueue = [];
		level thread callback::menu_response_queue_pump();
	}

	index = level.MenuResponseQueue.size;
	level.MenuResponseQueue[index] = SpawnStruct();
	level.MenuResponseQueue[index].action = action;
	level.MenuResponseQueue[index].arg = arg;
	level.MenuResponseQueue[index].ent = self;
	level notify("menuresponse_queue");
}

function is_host_only_response(response)
{
	switch (response)
	{
		case "endround":
		case "endgame":
		case "killserverpc":
		case "restart_level_zm":
			return true;
	}
	return false;
}
