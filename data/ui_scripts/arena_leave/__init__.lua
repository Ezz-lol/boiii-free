if Engine.GetCurrentMap() ~= "core_frontend" then
  return
end

local popup = CoD.OverlayUtility.Overlays.LobbyLeavePopup
if not popup or not popup.postCreateStep or not IsGlobalModelValueTrue or popup.arenaBack then
  return
end
popup.arenaBack = true

local function beforeArenaDraft(controller)
  return controller == Engine.GetPrimaryController()
    and Engine.GetLobbyUIScreen() == LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id
    and Engine.LobbyConnectedToDedicatedHost()
    and Engine.GetLobbyPregameState() == Enum.LobbyPregameState.LOBBY_PREGAME_STATE_IDLE
end

-- The native Back action and its label receive the focused child, not
-- necessarily the menu. Leave the player list and social controls alone.
local function isLobbyNavigation(element)
  while element and element.getParent and not element.menuName do
    local parent = element:getParent()
    if parent and parent.menuName then
      return parent.menuName == "Lobby" and parent.LeftContainer == element
    end
    element = parent
  end
  return element and element.menuName == "Lobby"
end

-- The timer also uses this lock to record Arena quits. Never change its
-- value during the countdown, only the lobby menu's Back condition.
local locked = "lobbyRoot.lobbyLockedIn"
local modelTrue = IsGlobalModelValueTrue
function IsGlobalModelValueTrue(element, controller, name)
  local result = modelTrue(element, controller, name)
  if result and name == locked and beforeArenaDraft(controller) and isLobbyNavigation(element) then
    return false
  end
  return result
end

-- The stock prompt closes immediately if opened after lock-in. The lobby
-- itself closes its popups when it enters Ban/Protect or specialist draft.
local postCreate = popup.postCreateStep
popup.postCreateStep = function(menu, controller, ...)
  if
    menu.occludedMenu
    and menu.occludedMenu.menuName == "Lobby"
    and beforeArenaDraft(controller)
    and modelTrue(nil, controller, locked)
  then
    return
  end
  return postCreate(menu, controller, ...)
end
