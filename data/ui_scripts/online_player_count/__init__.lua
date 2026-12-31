if Engine.GetCurrentMap() ~= "core_frontend" then
  return
end

if not __online_count_originals then
  __online_count_originals = {
    GetPlayerGroupCount = Engine.GetPlayerGroupCount,
    FE3dTitleNumberNew = CoD.FE_3dTitleNumber and CoD.FE_3dTitleNumber.new,
  }
end
local original = __online_count_originals

local function classifyServer(info)
  if info.zombies then
    return "zm"
  end
  if info.campaign and info.campaign == 1 then
    return "cp"
  end
  return "mp"
end

local function computeOnlinePlayerCount(groupKey)
  local wantCategory = nil
  if groupKey == "online/cp" then
    wantCategory = "cp"
  elseif groupKey == "online/mp" then
    wantCategory = "mp"
  elseif groupKey == "online/zm" then
    wantCategory = "zm"
  end

  local total = 0
  local rawCount = game.getrawservercount()
  for i = 0, rawCount - 1 do
    local info = game.getrawserverinfo(i)
    if info and info.name and info.name ~= "" then
      if not wantCategory or classifyServer(info) == wantCategory then
        local humanCount = (info.playerCount or 0) - (info.botCount or 0)
        if humanCount > 0 then
          total = total + humanCount
        end
      end
    end
  end

  return tostring(total)
end

-- boiii has no Demonware-backed global stats service, so the stock
-- GetPlayerGroupCount call has nothing to return. Use the real player counts
-- from our own internet server list instead.
Engine.GetPlayerGroupCount = function(groupKey, ...)
  local ok, result = pcall(computeOnlinePlayerCount, groupKey)
  if ok then
    return result
  end
  if original.GetPlayerGroupCount then
    return original.GetPlayerGroupCount(groupKey, ...)
  end
  return ""
end

-- Keep the server list warm so the number is meaningful without the player
-- having to open the server browser first.
pcall(function()
  Engine.SteamServerBrowser_RequestServers(Enum.SteamServerRequestType.STEAM_SERVER_REQUEST_TYPE_INTERNET)
end)

if not CoD.horizontalScrollingTextBox_18pt then
  pcall(require, "ui.uieditor.widgets.horizontalScrollingTextBox_18pt")
end

local function addArenaServerName(title, menu, controller)
  local online = title.FE3dTitleNumberGames0
  if not online or not CoD.horizontalScrollingTextBox_18pt then
    return
  end

  local label = CoD.horizontalScrollingTextBox_18pt.new(menu, controller)
  label.textBox:setTTF("fonts/RefrigeratorDeluxe-Regular.ttf")
  label.textBox:setAlignment(Enum.LUIAlignment.LUI_ALIGNMENT_LEFT)
  label:setAlpha(0)
  title:addElement(label)

  -- The counter and ONLINE clip their children. Keep the name beside them
  -- and follow the badge when the count or localized text changes width.
  local function position()
    local _, top, right, bottom = online:getLocalRect()
    local center = (top + bottom) / 2
    label:setLeftRight(true, false, right + 8, right + 388)
    label:setTopBottom(true, false, center - 9, center + 9)
  end
  position()
  LUI.OverrideFunction_CallOriginalFirst(online, "setLeftRight", position)

  local root = Engine.GetGlobalModel()
  local nav = Engine.CreateModel(root, "lobbyRoot.lobbyNav")
  local server = Engine.CreateModel(root, "lobbyRoot.dedicatedServerName")
  local function refresh()
    local inArena = not IsLAN() and Engine.GetModelValue(nav) == LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id
    local name = inArena and Engine.GetModelValue(server) or ""
    -- Keep UTF-8 bytes intact even on Windows locales that classify them as controls.
    name = name:gsub("[\1-\31\127]", " "):match("^ *(.-) *$")
    label.textBox:setText(name)
    label:setAlpha(name ~= "" and 1 or 0)
  end

  -- Returning from a match can rebuild the title after both values are set.
  label:subscribeToModel(nav, refresh, false)
  label:subscribeToModel(server, refresh, false)
  refresh()
  LUI.OverrideFunction_CallOriginalSecond(title, "close", function()
    label:close()
  end)
end

-- Stock FE_3dTitleNumber hides itself (alpha 0) whenever IsLAN(), IsGameLobby(),
-- or the groupCountsVisible dvar isn't set. Keep it visible online now that
-- the number behind it is real, but stay hidden in LAN/offline mode.
if original.FE3dTitleNumberNew then
  CoD.FE_3dTitleNumber.new = function(menu, controller)
    local self = original.FE3dTitleNumberNew(menu, controller)
    if not self or not self.clipsPerState then
      return self
    end

    addArenaServerName(self, menu, controller)

    local function forceVisibleClip(hiddenClip)
      return function(...)
        if IsLAN() then
          return hiddenClip(...)
        end
        self:setupElementClipCounter(2)
        self.FELabelSubHeadingA0:completeAnimation()
        self.FELabelSubHeadingA0:setAlpha(1)
        self.clipFinished(self.FELabelSubHeadingA0, {})
        self.FE3dTitleNumberGames0:completeAnimation()
        self.FE3dTitleNumberGames0:setAlpha(1)
        self.clipFinished(self.FE3dTitleNumberGames0, {})
      end
    end

    for _, stateName in ipairs({ "Hidden", "Hidden2", "Hidden3" }) do
      local state = self.clipsPerState[stateName]
      if state and state.DefaultClip then
        state.DefaultClip = forceVisibleClip(state.DefaultClip)
      end
    end

    return self
  end
end
