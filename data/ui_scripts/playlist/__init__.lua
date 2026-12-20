if Engine.GetCurrentMap() ~= "core_frontend" then
  return
end

if CoD.LobbyMember then
  local oldLobbyMember = CoD.LobbyMember.new
  function CoD.LobbyMember.new(menu, controller)
    local self = oldLobbyMember(menu, controller)

    if Engine.GetLobbyUIScreen() == LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id then
      return self
    end

    -- Hide the playlist count text
    if self.SearchingForPlayer then
      self.SearchingForPlayer:setAlpha(0)
    end
    if self.FEMemberBlurPanelContainer0 then
      self.FEMemberBlurPanelContainer0:setAlpha(0)
    end

    return self
  end
end

-- The frontend can reuse lobby members created before entering Arena.
-- Restore only native empty slots once the list has applied its row states.
local function showArenaSlot(row)
  row.SearchingForPlayer:setAlpha(1)
  if row.FEMemberBlurPanelContainer0 then
    row.FEMemberBlurPanelContainer0:setAlpha(1)
  end

  if not row.arenaSlotWatching then
    row.arenaSlotWatching = true
    row:subscribeToModel(Engine.CreateModel(Engine.GetGlobalModel(), "lobbyRoot.lobbyNav"), function(model)
      if Engine.GetModelValue(model) ~= LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id then
        row.SearchingForPlayer:setAlpha(0)
        if row.FEMemberBlurPanelContainer0 then
          row.FEMemberBlurPanelContainer0:setAlpha(0)
        end
      end
    end)
  end
end

local function inDedicatedArena()
  return Engine.GetLobbyUIScreen() == LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id
    and Engine.LobbyConnectedToDedicatedHost()
end

local function refreshArenaSlots(root)
  local visited, found = 0, false
  local function visit(parent, depth)
    if depth > 28 or not parent.getFirstChild then
      return
    end
    local child = parent:getFirstChild()
    while child and visited < 6000 do
      visited = visited + 1
      if child.SearchingForPlayer then
        if child.currentState == "SearchingForPlayer" then
          showArenaSlot(child)
          found = true
        end
      else
        visit(child, depth + 1)
      end
      child = child:getNextSibling()
    end
  end
  visit(root, 0)
  return found
end

local getLobbyCount = DataSources.LobbyList and DataSources.LobbyList.getCount
if getLobbyCount then
  local timer
  DataSources.LobbyList.getCount = function(...)
    local count = getLobbyCount(...)
    if not timer and count > 0 and inDedicatedArena() and LUI.roots.UIRootFull then
      -- A lobby change can replace the rows during the first refresh.
      local ticks = 0
      timer = LUI.UITimer.newElementTimer(200, false, function()
        ticks = ticks + 1
        local root = LUI.roots.UIRootFull
        local done = not root or not inDedicatedArena()
        if not done and (ticks == 1 or ticks == 3 or ticks == 7 or ticks == 15 or ticks == 25) then
          done = refreshArenaSlots(root) and ticks >= 3
        end
        if done or ticks >= 25 then
          timer:close()
          timer = nil
        end
      end)
      LUI.roots.UIRootFull:addElement(timer)
    end
    return count
  end
end

function IsLobbyStatusVisible()
  return false
end

Engine.SetDvar("lobbyMigrate_Enabled", 0)
Engine.SetDvar("lobbyTimerStatusVotingInterval", 11000)
Engine.SetDvar("lobbyTimerStatusBeginInterval", 10)
Engine.SetDvar("lobbyTimerStatusStartInterval", 10)
Engine.SetDvar("lobbyTimerStatusPostGameInterval", 10)
Engine.SetDvar("lobbyTimerStatusVotingInterval_Arena", 11000)

require("widget_playlist_match_settings_info")
require("widget_playlist_category_match_settings_info")
