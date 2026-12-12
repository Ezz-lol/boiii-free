local MP = Enum.eModes.MODE_MULTIPLAYER
local BLACKJACK = 9
local sessions = {}
local serial = 0

local getStrings = require("specialists_strings")
local hints = getStrings(Engine.GetLanguage and Engine.GetLanguage())
local title = Engine.Localize("MENU_SPECIALISTS_CAPS")
if not title or title == "" or title:find("MENU_SPECIALISTS_CAPS") then
  title = hints.title
end
CoD.BoiiiSpecialistsTitle = title

local function send(controller, hero, item)
  local session = sessions[controller]
  serial = serial % 999999 + 1
  session.serial = serial
  session.ticks = 0
  session.request = "sp1:" .. controller .. ":" .. serial
  if item then
    session.request = session.request .. ":" .. hero .. ":" .. item
  end
  session.status:setText(hints.waiting)
  Engine.SetDvar("boiii_specialistReply" .. controller, "waiting")
  Engine.SendMenuResponse(controller, "ingame_options", session.request)
end

local function poll(menu, controller)
  local session = sessions[controller]
  if not session or not session.request then
    return
  end
  local value = Engine.DvarString(nil, "boiii_specialistReply" .. controller) or ""
  local id, state, item = value:match("^(%d+):(%a+):(%d+)$")
  if
    tonumber(id) == session.serial
    and tonumber(item) < 256
    and (state == "active" or state == "queued" or state == "rejected" or state == "disabled" or state == "failed")
  then
    session.item = state ~= "failed" and tonumber(item) or nil
    session.state = state
    session.request = nil
    session.status:setText(hints[state])
    menu.Options:updateDataSource()
    return
  end
  session.ticks = session.ticks + 1
  if session.ticks == 10 then
    Engine.SendMenuResponse(controller, "ingame_options", session.request)
  elseif session.ticks >= 25 then
    session.request = nil
    session.state = "offline"
    session.status:setText(hints.offline)
  end
end

-- The personalize_ variants only exist in core_frontend. Matches load the HUD icons from core_common.
local function specialistIcon(item)
  local base = Engine.GetItemImage(item, MP) or ""
  local hud = base:match("^personalize_(t7_hud_mp_%w+_hero_[%w_]+)$")
  return hud and (hud .. "_available") or ""
end

local function bindIcon(image, element)
  image:linkToElementModel(element, "image", true, function(model)
    local name = Engine.GetModelValue(model)
    if name and name ~= "" then
      image:setImage(RegisterImage(name))
      image:setAlpha(1)
    else
      image:setAlpha(0)
    end
  end)
end

local Tile = InheritFrom(LUI.UIElement)
Tile.new = function()
  local self = LUI.UIElement.new()
  self:setClass(Tile)
  self.id = "BoiiiSpecialistTile"
  self:makeFocusable()
  self:setHandleMouse(true)
  self:setLeftRight(true, false, 0, 318)
  self:setTopBottom(true, false, 0, 50)
  local background = LUI.UIImage.new()
  background:setLeftRight(true, true, 0, 0)
  background:setTopBottom(true, true, 0, 0)
  background:setRGB(0.12, 0.12, 0.12)
  self:addElement(background)
  local icon = LUI.UIImage.new()
  icon:setLeftRight(true, false, 5, 49)
  icon:setTopBottom(true, false, 3, 47)
  icon:setAlpha(0)
  self:addElement(icon)
  bindIcon(icon, self)
  local label = LUI.UIText.new()
  label:setLeftRight(true, true, 54, -4)
  label:setTopBottom(false, false, -10, 10)
  label:setTTF("fonts/RefrigeratorDeluxe-Regular.ttf")
  label:setAlignment(Enum.LUIAlignment.LUI_ALIGNMENT_LEFT)
  label:linkToElementModel(self, "label", true, function(model)
    label:setText(Engine.GetModelValue(model) or "")
  end)
  self:addElement(label)
  self.clipsPerState = {
    DefaultState = {
      DefaultClip = function()
        background:setRGB(0.12, 0.12, 0.12)
      end,
      Focus = function()
        background:setRGB(0.62, 0.28, 0.04)
      end,
    },
  }
  return self
end

return function(createListMenu, option)
  local function entry(controller, hero, name, kind)
    local session = sessions[controller]
    local item = Engine.GetLoadoutItemIndexForHero(MP, hero, kind)
    local available = item and item > 0 and item < 256
    local locked = not available
      or Engine.GetItemRestrictionState(item) == Enum.ItemRestrictionState.ITEM_RESTRICTION_STATE_RESTRICTED
      or (
        IsProgressionEnabled(controller)
        and (Engine.IsItemLocked(controller, item, MP) or not Engine.IsItemPurchased(controller, item, MP))
      )
    local itemName = available and Engine.Localize(Engine.GetItemName(item, MP)) or hints.locked
    local row = option(itemName, locked and hints.locked or name, function()
      if session.request or session.state == "disabled" then
        return
      end
      if session.state == "offline" then
        send(controller)
      elseif not locked then
        send(controller, hero, item)
      end
    end)
    local prefix = locked and "^8" or (item == session.item and "^9" or "")
    row.models.label = prefix .. name .. "  /  " .. itemName
    row.models.image = available and specialistIcon(item) or ""
    return row
  end

  DataSources.BoiiiSpecialists = ListHelper_SetupDataSource("BoiiiSpecialists", function(controller)
    local rows = {}
    local types = Enum.heroLoadoutTypes_e
    for index, info in ipairs(Engine.GetHeroList(MP)) do
      -- Blackjack's contracts and stolen gadgets are managed outside the normal loadout.
      local hero = index - 1
      if hero >= BLACKJACK then
        break
      end
      local name = Engine.Localize(info.displayName)
      table.insert(rows, entry(controller, hero, name, types.HERO_LOADOUT_TYPE_WEAPON))
      table.insert(rows, entry(controller, hero, name, types.HERO_LOADOUT_TYPE_GADGET or 1))
    end
    return rows
  end, true)

  createListMenu("BoiiiSpecialists", title, "BoiiiSpecialists", function(menu, list, controller)
    list:setLeftRight(true, false, 64, 704)
    list:setTopBottom(true, false, 136, 618)
    list:setWidgetType(Tile)
    list:setSpacing(4)
    list:setHorizontalCount(2)
    list:setVerticalCount(9)
    local preview = LUI.UIImage.new()
    preview:setLeftRight(true, false, 840, 1096)
    preview:setTopBottom(true, false, 254, 510)
    preview:setAlpha(0)
    menu:addElement(preview)
    bindIcon(preview, list)
    local status = LUI.UIText.new()
    status:setLeftRight(true, false, 740, 1220)
    status:setTopBottom(true, false, 551, 572)
    status:setTTF("fonts/default.ttf")
    menu:addElement(status)
    sessions[controller] = { status = status }
    send(controller)
    menu:addElement(LUI.UITimer.newElementTimer(100, false, function()
      poll(menu, controller)
    end))
    LUI.OverrideFunction_CallOriginalFirst(menu, "close", function()
      sessions[controller] = nil
    end)
  end)
end
