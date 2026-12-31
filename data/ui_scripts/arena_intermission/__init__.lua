-- Dedicated Arena does not use public matchmaking's ready-up vote.
-- Acknowledge the return only when Back can reach the lobby menu.
if Engine.GetCurrentMap() ~= "core_frontend" or type(Engine.SetReadyUp) ~= "function" then
  return
end

local function inArenaRoom()
  return Engine.GetLobbyUIScreen() == LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id
    and Engine.LobbyConnectedToDedicatedHost()
end

local function lobbyFlag(name)
  local value = Engine.GetModelValue(Engine.CreateModel(Engine.GetGlobalModel(), name))
  return value == true or value == 1
end

local function canUseLobby(menu)
  -- The selected button can hold focus while the parent still handles Back.
  return menu:getParent() ~= nil
    and not menu.occludedBy
    and not menu.m_inputDisabled
    and Engine.GetCurrentMap() == "core_frontend"
    and inArenaRoom()
    and Engine.GetLobbyPregameState() == Enum.LobbyPregameState.LOBBY_PREGAME_STATE_IDLE
    and not lobbyFlag("lobbyRoot.hideMenusForGameStart")
    and not lobbyFlag("lobbyRoot.spinnerActive")
end

local function watchReturn(menu, controller)
  local pending = Engine.CreateModel(Engine.GetGlobalModel(), "lobbyRoot.arenaReturnPending")
  local timer, sent
  local function stop()
    if timer then
      timer:close()
      timer = nil
    end
  end
  local function update()
    if Engine.GetModelValue(pending) ~= true then
      stop()
      if sent and inArenaRoom() then
        Engine.SetReadyUp(controller, false)
      end
      sent = false
    elseif not timer and not sent then
      timer = LUI.UITimer.newElementTimer(100, false, function()
        if timer and canUseLobby(menu) then
          stop()
          sent = true
          Engine.SetReadyUp(controller, true)
        end
      end)
      menu:addElement(timer)
    end
  end
  menu:subscribeToModel(pending, update, false)
  update()
end

if not LUI.createMenu.Lobby then
  pcall(require, "ui.uieditor.menus.Lobby.Lobby")
end
local createLobby = LUI.createMenu.Lobby
if createLobby then
  LUI.createMenu.Lobby = function(controller)
    local menu = createLobby(controller)
    if controller == Engine.GetPrimaryController() then
      watchReturn(menu, controller)
    end
    return menu
  end
end
