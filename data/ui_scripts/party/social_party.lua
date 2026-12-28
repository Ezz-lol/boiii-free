-- Without the friends list, the Social menu still opens the party, sets its size and lets players leave it or remove
-- somebody
IsGroupsEnabled = function()
  return false
end

require("ui.uieditor.datasources")
require("ui.uieditor.actions")

local function detailsButtons(controller)
  local items = {}
  local controllerModel = Engine.GetModelForController(controller)
  local xuid = Engine.GetModelValue(Engine.CreateModel(controllerModel, "Social.selectedFriendXUID"))
  if not xuid or xuid == Engine.GetXUID64(controller) then
    return items
  end

  local inParty = Engine.LobbyIsPlayerInLobby(Enum.LobbyType.LOBBY_TYPE_PRIVATE, xuid)
  local inGameLobby = Engine.LobbyIsPlayerInLobby(Enum.LobbyType.LOBBY_TYPE_GAME, xuid)
  local function add(text, action, lastInGroup)
    table.insert(items, {
      models = { displayText = Engine.Localize(text) },
      properties = {
        action = action,
        actionParam = { controller = controller, xuid = xuid },
        isLastButtonInGroup = lastInGroup,
      },
    })
  end

  if inParty and not Engine.IsInGame() and Engine.IsLeader(controller, Enum.LobbyType.LOBBY_TYPE_PRIVATE) then
    add("MENU_PROMOTE_TO_PARTY_LEADER", PromoteToLeader)
    if not Engine.IsLocalClient(xuid) then
      add("MENU_REMOVE_FROM_PARTY", DisconnectClient, true)
    end
  end

  if inParty or inGameLobby then
    local lobby = Engine.IsLobbyActive(Enum.LobbyType.LOBBY_TYPE_GAME) and Enum.LobbyType.LOBBY_TYPE_GAME
      or Enum.LobbyType.LOBBY_TYPE_PRIVATE
    if Engine.IsPlayerMuted(controller, lobby, xuid) then
      add("MENU_UNMUTE_PLAYER", UnMutePlayer, true)
    else
      add("MENU_MUTE_PLAYER", MutePlayer, true)
    end
  end
  return items
end

local nativeDetailsButtons = DataSources.SocialPlayerDetailsButtons
if nativeDetailsButtons then
  DataSources.SocialPlayerDetailsButtons = ListHelper_SetupDataSource(
    "SocialPlayerDetailsButtons",
    detailsButtons,
    nil,
    nil,
    nil,
    nativeDetailsButtons.getSpacerAfterRow
  )
end

local nativeSocialTabs = DataSources.SocialTabs
if nativeSocialTabs then
  local nativePrepare = nativeSocialTabs.prepare
  nativeSocialTabs.prepare = function(controller, list, filter)
    nativePrepare(controller, list, filter)
    for _, item in ipairs(list.SocialTabs or {}) do
      if item.properties and item.properties.tabId == "party" then
        item.properties.disabled = false
      end
    end
  end
end

if Engine.GetCurrentMap() ~= "core_frontend" then
  return
end

require("ui.uieditor.widgets.Social.Social_Party_PC")

local function partyLabel()
  return Engine.DvarBool(nil, "party_open") and "^2PARTY IS OPEN" or "^1PARTY IS CLOSED"
end

local function managePartyButton(label, action)
  return {
    models = {
      label = label,
      profileType = "user",
      widgetType = "button",
      onPressFn = function(element, controller)
        ProcessListAction(element.gridInfoTable.parentGrid.menu.TabFrame.framedWidget, element, controller)
      end,
    },
    properties = { action = action },
  }
end

local nativePartyControls = DataSources.PartyControlsPCList
if nativePartyControls then
  DataSources.PartyControlsPCList = DataSourceHelpers.ListSetup("PartyControlsPCList", function(controller)
    local items = {
      managePartyButton(partyLabel(), function(_, element, controllerIndex)
        Engine.ExecNow(controllerIndex, "party_open")
        Engine.SetModelValue(element:getModel(controllerIndex, "label"), partyLabel())
      end),
    }
    if ShouldShowPartyPrivacy(controller) then
      table.insert(items, {
        models = {
          label = "MENU_PLAYER_LIMIT_CAPS",
          profileVarName = "party_maxplayers",
          profileType = "user",
          datasource = "SocialPartyMaxSizePresets",
          widgetType = "dropdown",
        },
        properties = CoD.PCUtil.OptionsGenericDropdownProperties,
      })
    end
    if ShouldShowLeaveParty(controller) then
      table.insert(
        items,
        managePartyButton(
          Engine.ToUpper(Engine.Localize("MENU_MANAGE_PARTY_LEAVE_BUTTON")),
          function(_, _, controllerIndex, _, menu)
            CoD.OverlayUtility.CreateOverlay(
              controllerIndex,
              menu,
              "LobbyLeavePopup",
              LuaEnums.LEAVE_LOBBY_POPUP.LEAVE_PARTY
            )
          end
        )
      )
    end
    if ShouldShowBootPlayer(controller) then
      table.insert(
        items,
        managePartyButton(
          Engine.ToUpper(Engine.Localize("MENU_MANAGE_PARTY_KICK_BUTTON")),
          function(self, element, controllerIndex, _, menu)
            ShowManagePartyPopup(menu, self, element, controllerIndex, "KICK")
          end
        )
      )
    end
    return items
  end, true)
  DataSources.PartyControlsPCList.getWidgetTypeForItem = nativePartyControls.getWidgetTypeForItem
end
