-- When the Arena calendar is unavailable, the engine returns -1 but the
-- profile stores 65535. Use the same fallback as the dedicated Arena profile
-- before the lobby compares seasons. Leave explicit overrides alone.
if Engine.GetCurrentMap() ~= "core_frontend" or not Engine.GetCurrentArenaSeason then
  return
end

local key = "arena_seasonOverride"
if Engine.DvarInt(nil, key) == -1 and Engine.GetCurrentArenaSeason() == -1 then
  Engine.SetDvar(key, 1)
  if Engine.GetCurrentArenaSeason() ~= 1 then
    print("[Arena] Could not activate fallback season 1")
  end
end
