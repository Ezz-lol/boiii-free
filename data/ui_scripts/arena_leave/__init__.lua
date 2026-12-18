-- The dedicated Arena lobby can hide Back during the launch countdown.
-- Keep Ban/Protect and draft on the original input path.
if Engine.GetCurrentMap() ~= "core_frontend" or not CoD.LobbyMenus or CoD.LobbyMenus.arenaLeaveInstalled then
  return
end

local function dedicatedArena(id)
  return id == LobbyData.UITargets.UI_MPLOBBYONLINEARENAGAME.id and Engine.LobbyConnectedToDedicatedHost()
end

local language = Engine.GetLanguage and Engine.GetLanguage()
local spanish = language == 6 or language == 15 or language == "spanish" or language == "mexicanspanish"
local label = spanish and "ABANDONAR SALA" or "LEAVE LOBBY"

local function canLeave(controller)
  return controller == Engine.GetPrimaryController()
    and Engine.GetCurrentMap() == "core_frontend"
    and dedicatedArena(Engine.GetLobbyUIScreen())
    and Engine.GetLobbyPregameState() == Enum.LobbyPregameState.LOBBY_PREGAME_STATE_IDLE
end

local backFromArena = false
local function lobbyBack(controller)
  Engine.LobbyVM_CallFunc("GoBack", { controller = controller, withParty = false })
end

local function confirm(_, _, controller, _, popup)
  GoBack(popup, controller)
  -- The draft may have started while the prompt was open.
  if canLeave(controller) then
    backFromArena = true
    lobbyBack(controller)
  end
end

CoD.OverlayUtility.AddSystemOverlay("LeaveDedicatedArena", {
  menuName = "SystemOverlay_Compact",
  title = spanish and "¿ABANDONAR SALA?" or "LEAVE LOBBY?",
  description = spanish and "Volverás al menú principal de Arena." or "You will return to the Arena menu.",
  categoryType = CoD.OverlayUtility.OverlayTypes.GenericMessage,
  [CoD.OverlayUtility.GoBackPropertyName] = CoD.OverlayUtility.DefaultGoBack,
  listDatasource = function()
    DataSources.LeaveDedicatedArenaList = DataSourceHelpers.ListSetup("LeaveDedicatedArenaList", function()
      return {
        { models = { displayText = label }, properties = { action = confirm } },
        {
          models = { displayText = "MENU_CANCEL_CAPS" },
          properties = {
            selectIndex = true,
            action = function(_, _, controller, _, popup)
              GoBack(popup, controller)
            end,
          },
        },
      }
    end, true)
    return "LeaveDedicatedArenaList"
  end,
})

local lastRequest
local function handleBack(menu, controller)
  if not menu or menu.occludedBy or menu.m_inputDisabled or controller ~= Engine.GetPrimaryController() then
    return false
  end
  -- The browser can leave the Arena menu without a working Back action.
  if backFromArena and not Engine.LobbyConnectedToDedicatedHost() then
    backFromArena = false
    if
      Engine.GetCurrentMap() == "core_frontend"
      and Engine.GetLobbyUIScreen() == LobbyData.UITargets.UI_MPLOBBYONLINEARENA.id
    then
      lobbyBack(controller)
      return true
    end
  end
  if not canLeave(controller) then
    return false
  end
  local now = Engine.milliseconds()
  if not lastRequest or now < lastRequest or now - lastRequest >= 500 then
    lastRequest = now
    CoD.OverlayUtility.CreateOverlay(controller, menu, "LeaveDedicatedArena")
  end
  return true
end

if not LUI.createMenu.Lobby then
  pcall(require, "ui.uieditor.menus.Lobby.Lobby")
end

local createLobby = LUI.createMenu.Lobby
if createLobby then
  LUI.createMenu.Lobby = function(controller)
    local menu = createLobby(controller)
    local back = Enum.LUIButton.LUI_KEY_XBB_PSCIRCLE
    local original = menu.buttonFunctions and menu.buttonFunctions[back]
    if type(original) == "function" then
      menu.buttonFunctions[back] = function(element, activeMenu, inputController, ...)
        if activeMenu == menu and handleBack(menu, inputController) then
          return true
        end
        return original(element, activeMenu, inputController, ...)
      end
    elseif controller == Engine.GetPrimaryController() then
      -- Some layouts omit the Back action. Listen only for fresh presses on this menu.
      local model = Engine.CreateModel(Engine.GetModelForController(controller), "ButtonBits." .. back)
      menu:subscribeToModel(model, function(button)
        local bits = Engine.GetModelValue(button) or 0
        local hasFlag = CoD.BitUtility.IsBitwiseAndNonZero
        if hasFlag(bits, Enum.LUIButtonFlags.FLAG_DOWN) and not hasFlag(bits, Enum.LUIButtonFlags.FLAG_ISREPEAT) then
          handleBack(menu, controller)
        end
      end, false)
    end
    return menu
  end
end
CoD.LobbyMenus.arenaLeaveInstalled = true
