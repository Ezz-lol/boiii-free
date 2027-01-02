local keys = Enum.LUIButton
local tabs = DataSources.StartMenuTabs
if not tabs or type(tabs.getItem) ~= "function" then
  return
end

local fallbackImage = RegisterImage("uie_default_white_255")
local getTabItem = tabs.getItem
tabs.getItem = function(controller, list, index)
  local model = getTabItem(controller, list, index)
  local widget = model and Engine.GetModel(model, "tabWidget")
  if widget then
    local name = Engine.GetModelValue(widget)
    if name == "CoD.StartMenu_Options" then
      Engine.SetModelValue(widget, "CoD.BoiiiOptionsWithSearch")
    elseif name == "CoD.StartMenu_Media" and BoiiiScreenshots then
      Engine.SetModelValue(widget, "CoD.BoiiiMediaWithGallery")
    end
  end
  return model
end

local function text(owner, label, left, right, top, bottom)
  local element = LUI.UIText.new()
  element:setLeftRight(true, false, left, right)
  element:setTopBottom(true, false, top, bottom)
  element:setTTF("fonts/FoundryGridnik-Medium.ttf")
  element:setAlignment(Enum.LUIAlignment.LUI_ALIGNMENT_LEFT)
  element:setText(label)
  element:setHandleMouse(false)
  owner:addElement(element)
  return element
end

local function panel(owner, left, right, top, bottom, red, green, blue, alpha)
  local surface = LUI.UIImage.new()
  surface:setLeftRight(true, false, left, right)
  surface:setTopBottom(true, false, top, bottom)
  surface:setImage(fallbackImage)
  surface:setRGB(red, green, blue)
  surface:setAlpha(alpha)
  surface:setHandleMouse(false)
  owner:addElement(surface)
  return surface
end

local function newContainer()
  if LUI.UIElement and type(LUI.UIElement.new) == "function" then
    return LUI.UIElement.new()
  end
  local element = LUI.UIImage.new()
  element:setRGB(0, 0, 0)
  return element
end

local function button(owner, menu, controller, label, left, right, top, bottom, action)
  local element = LUI.UIButton.new()
  element:setLeftRight(true, false, left, right)
  element:setTopBottom(true, false, top, bottom)
  element:makeFocusable()
  element:setHandleMouse(true)
  if element.setHandleMouseMove then
    element:setHandleMouseMove(true)
  end
  if element.setForceMouseEventDispatch then
    element:setForceMouseEventDispatch(true)
  end
  element.navigation = {}
  local background = panel(element, 0, right - left, 0, bottom - top, 0.13, 0.16, 0.20, 0.94)
  local rail = panel(element, 0, 2, 0, bottom - top, 1, 0.44, 0.10, 0)
  local middle = (bottom - top) / 2
  local caption = text(element, label, 11, right - left - 8, middle - 9, middle + 9)
  element.setLabel = function(self, value)
    caption:setText(value)
  end
  local focused, hovered = false, false
  local function paint()
    if focused or hovered then
      background:setRGB(0.23, 0.17, 0.14)
      rail:setAlpha(1)
    else
      background:setRGB(0.13, 0.16, 0.20)
      rail:setAlpha(0)
    end
  end
  element:registerEventHandler("gain_focus", function(self, event)
    focused = true
    paint()
    if self.gainFocus then
      return self:gainFocus(event)
    end
  end)
  element:registerEventHandler("lose_focus", function(self, event)
    focused = false
    paint()
    if self.loseFocus then
      return self:loseFocus(event)
    end
  end)
  element:registerEventHandler("mouseenter", function()
    hovered = true
    paint()
  end)
  element:registerEventHandler("mouseleave", function()
    hovered = false
    paint()
  end)
  local function activate(_, activeMenu, activeController)
    return action(element, activeMenu or menu, activeController or controller) ~= false
  end
  element:registerEventHandler("leftmousedown", function(self, event)
    self:processEvent({ name = "gain_focus", controller = controller })
    return true
  end)
  element:registerEventHandler("leftmouseup", function()
    return activate(element, menu, controller)
  end)
  element:registerEventHandler("button_action", function()
    return activate(element, menu, controller)
  end)
  menu:AddButtonCallbackFunction(element, controller, keys.LUI_KEY_XBA_PSCROSS, "ENTER", activate, function(_, active)
    CoD.Menu.SetButtonLabel(active, keys.LUI_KEY_XBA_PSCROSS, "MENU_SELECT")
    return true
  end, false)
  owner:addElement(element)
  return element
end

local function walk(element, visit)
  visit(element)
  local child = element.getFirstChild and element:getFirstChild()
  while child do
    local nextChild = child.getNextSibling and child:getNextSibling()
    walk(child, visit)
    child = nextChild
  end
end

local searchRoots = {}

local function makeMenu(name, title, controller)
  if not CoD.GameSettings_Background then
    require("ui.uieditor.widgets.GameSettings.GameSettings_Background")
  end
  local menu = CoD.Menu.NewForUIEditor(name)
  menu.soundSet = "ChooseDecal"
  menu.anyChildUsesUpdateState = true
  menu:setHandleMouse(true)
  menu:setOwner(controller)
  menu:setLeftRight(true, true, 0, 0)
  menu:setTopBottom(true, true, 0, 0)
  menu.buttonModel = Engine.CreateModel(Engine.GetModelForController(controller), name .. ".buttonPrompts")
  local background = CoD.GameSettings_Background.new(menu, controller)
  background:setLeftRight(true, true, 0, 0)
  background:setTopBottom(true, true, 0, 0)
  background.MenuFrame.titleLabel:setText(title)
  background.MenuFrame.cac3dTitleIntermediary0.FE3dTitleContainer0.MenuTitle.TextBox1.Label0:setText(title)
  background.GameSettingsSelectedItemInfo.GameModeInfo:setAlpha(0)
  background.GameSettingsSelectedItemInfo.GameModeName:setAlpha(0)
  background.MenuFrame:setModel(menu.buttonModel, controller)
  menu:addElement(background)
  LUI.OverrideFunction_CallOriginalSecond(menu, "close", function()
    background:close()
    Engine.UnsubscribeAndFreeModel(menu.buttonModel)
  end)
  return menu
end

local function focus(menu, controller, target)
  menu:processEvent({ name = "lose_focus", controller = controller })
  target:processEvent({ name = "gain_focus", controller = controller })
end

local function bindBack(menu, controller, action)
  menu:AddButtonCallbackFunction(menu, controller, keys.LUI_KEY_XBB_PSCIRCLE, "ESC", function()
    action()
    return true
  end, function(_, active)
    CoD.Menu.SetButtonLabel(active, keys.LUI_KEY_XBB_PSCIRCLE, "MENU_BACK")
    return true
  end, false)
end

local function openEntry(widget, popup, label)
  return {
    new = function(menu, controller)
      local original = CoD[widget].new(menu, controller)
      if widget == "StartMenu_Options" then
        searchRoots[controller] = { widget = original, menu = menu }
      end
      local _, _, right = original:getLocalRect()
      right = right and right > 274 and right or 1280
      local left = math.max(36, right - 274)
      local function open(_, activeMenu, activeController)
        local host = activeMenu or menu
        local ownerController = activeController or controller
        if widget == "StartMenu_Options" then
          searchRoots[ownerController] = { widget = original, menu = host }
        end
        local ok, result = pcall(OpenPopup, host, popup, ownerController)
        if not ok then
          print("[BOIII Native Tools] " .. popup .. ": " .. tostring(result))
          return false
        end
        return true
      end
      local top = 510
      local entry = button(original, menu, controller, label, left, left + 234, top, top + 26, open)
      entry:setPriority(1000)
      original:makeFocusable()
      if original.setHandleMouse then
        original:setHandleMouse(true)
      end
      if original.setForceMouseEventDispatch then
        original:setForceMouseEventDispatch(true)
      end
      local anchor
      walk(original, function(row)
        if
          row ~= entry
          and row.navigation
          and row.buttonFunctions
          and row.buttonFunctions[keys.LUI_KEY_XBA_PSCROSS]
        then
          if not row.navigation.down then
            row.navigation.down = entry
            anchor = row
          end
        end
      end)
      entry.navigation.up = anchor
      if anchor then
        entry.navigation.left = anchor
      end
      original[label == "SEARCH SETTINGS" and "BoiiiSearchButton" or "BoiiiGalleryButton"] = entry
      LUI.OverrideFunction_CallOriginalSecond(original, "close", function()
        if searchRoots[controller] and searchRoots[controller].widget == original then
          searchRoots[controller] = nil
        end
        entry:close()
      end)
      menu:AddButtonCallbackFunction(original, controller, keys.LUI_KEY_XBY_PSTRIANGLE, "F", open, function(_, active)
        CoD.Menu.SetButtonLabel(active, keys.LUI_KEY_XBY_PSTRIANGLE, label)
        return true
      end, false)
      return original
    end,
  }
end

CoD.BoiiiMediaWithGallery = openEntry("StartMenu_Media", "BoiiiScreenshotGallery", "SCREENSHOT GALLERY")
CoD.BoiiiOptionsWithSearch = openEntry("StartMenu_Options", "BoiiiSettingsSearch", "SEARCH SETTINGS")

LUI.createMenu.BoiiiScreenshotGallery = function(controller)
  local menu = makeMenu("BoiiiScreenshotGallery", "SCREENSHOT GALLERY", controller)
  local grid = newContainer()
  grid:setLeftRight(true, true, 0, 0)
  grid:setTopBottom(true, true, 0, 0)
  menu:addElement(grid)
  panel(grid, 28, 1252, 74, 674, 0.035, 0.043, 0.054, 0.94)
  panel(grid, 28, 1252, 74, 76, 1, 0.44, 0.10, 0.94)
  panel(grid, 42, 1238, 131, 133, 0.22, 0.25, 0.30, 0.8)
  local filters = { "mode", "map", "date" }
  local selection, choices, filterButtons = {}, {}, {}
  local cards = {}
  local page, pages = 1, 1
  local preview, returnFocus
  local status = text(grid, "", 45, 1238, 142, 162)
  status:setRGB(0.68, 0.73, 0.80)
  local update

  for i, field in ipairs(filters) do
    local left = 42 + (i - 1) * 232
    filterButtons[i] = button(grid, menu, controller, "", left, left + 220, 86, 120, function()
      if preview then
        return false
      end
      local values = choices[field] or { "" }
      local position = 1
      for j, value in ipairs(values) do
        if selection[field] == value then
          position = j
          break
        end
      end
      selection[field] = values[position % #values + 1]
      page = 1
      update()
    end)
  end
  filterButtons[4] = button(grid, menu, controller, "OPEN FOLDER", 998, 1238, 86, 120, function()
    if preview then
      return false
    end
    if not BoiiiScreenshots.OpenFolder() then
      status:setText("The screenshot folder could not be opened.")
    end
  end)
  for i = 1, #filterButtons do
    filterButtons[i].navigation.left = filterButtons[i - 1]
    filterButtons[i].navigation.right = filterButtons[i + 1]
  end

  local previewImage = LUI.UIImage.new()
  previewImage:setLeftRight(true, false, 160, 1120)
  previewImage:setTopBottom(true, false, 104, 644)
  previewImage:setAlpha(0)
  menu:addElement(previewImage)
  local previewTitle = text(menu, "", 42, 1238, 83, 103)
  local closePreview
  closePreview = button(menu, menu, controller, "BACK TO GALLERY", 42, 302, 655, 687, function()
    if not preview then
      return false
    end
    preview = nil
    previewTitle:setText("")
    previewImage:setAlpha(0)
    closePreview:setAlpha(0)
    grid:setAlpha(1)
    focus(menu, controller, returnFocus or filterButtons[1])
    update()
  end)
  closePreview:setAlpha(0)

  for i = 1, 6 do
    local column = (i - 1) % 3
    local row = math.floor((i - 1) / 3)
    local left, top = 45 + column * 397, 173 + row * 225
    local cardFrame = panel(grid, left, left + 372, top, top + 216, 0.09, 0.11, 0.14, 1)
    local image = LUI.UIImage.new()
    image:setLeftRight(true, false, left + 22, left + 350)
    image:setTopBottom(true, false, top + 3, top + 188)
    image:setAlpha(0)
    grid:addElement(image)
    local card = button(grid, menu, controller, "", left + 3, left + 369, top + 187, top + 215, function(element)
      if preview or not element.capture then
        return false
      end
      preview = element.capture
      returnFocus = element
      grid:setAlpha(0)
      previewTitle:setText(preview.map .. "  /  " .. preview.date)
      closePreview:setAlpha(1)
      focus(menu, controller, closePreview)
      update()
    end)
    image:setHandleMouse(true)
    if image.setForceMouseEventDispatch then
      image:setForceMouseEventDispatch(true)
    end
    image:registerEventHandler("leftmouseup", function()
      return card:processEvent({ name = "leftmouseup", controller = controller })
    end)
    cards[i] = { button = card, image = image, frame = cardFrame }
  end

  local previous = button(grid, menu, controller, "PREVIOUS", 42, 194, 635, 669, function()
    if preview then
      return false
    end
    page = math.max(1, page - 1)
    update()
  end)
  local nextPage = button(grid, menu, controller, "NEXT", 208, 360, 635, 669, function()
    if preview then
      return false
    end
    page = math.min(pages, page + 1)
    update()
  end)
  previous.navigation.right = nextPage
  nextPage.navigation.left = previous

  local function setImage(element, capture, slot)
    local image = capture and BoiiiScreenshots.Image(capture.id, slot)
    if type(image) == "string" then
      if element.captureImage ~= image or element.captureId ~= capture.id then
        element:setImage(RegisterImage(image))
        element.captureImage, element.captureId = image, capture.id
      end
      element:setAlpha(1)
    else
      element:setImage(fallbackImage)
      element:setAlpha(capture and 0.10 or 0)
      element.captureId = nil
    end
    return image
  end

  update = function()
    if preview then
      local image = setImage(previewImage, preview, 13)
      previewTitle:setText(
        preview.map .. "  /  " .. preview.date .. (image == false and "  /  IMAGE UNAVAILABLE" or "")
      )
      return
    end
    local all = BoiiiScreenshots.List()
    local filtered = {}
    for _, field in ipairs(filters) do
      local values, seen = {}, {}
      for _, capture in ipairs(all) do
        local value = capture[field]
        if value and not seen[value] then
          values[#values + 1] = value
          seen[value] = true
        end
      end
      table.sort(values)
      table.insert(values, 1, "")
      choices[field] = values
      if not seen[selection[field]] then
        selection[field] = ""
      end
    end
    for i, field in ipairs(filters) do
      filterButtons[i]:setLabel(string.upper(field) .. ": " .. (selection[field] ~= "" and selection[field] or "ALL"))
    end
    for _, capture in ipairs(all) do
      if
        (selection.mode == "" or capture.mode == selection.mode)
        and (selection.map == "" or capture.map == selection.map)
        and (selection.date == "" or capture.date == selection.date)
      then
        filtered[#filtered + 1] = capture
      end
    end
    pages = math.max(1, math.ceil(#filtered / #cards))
    page = math.min(page, pages)
    local count = math.min(#cards, math.max(0, #filtered - (page - 1) * #cards))
    status:setText(
      #all == 0 and "No screenshots yet."
        or (
          #filtered == 0 and "No screenshots match these filters."
          or (#filtered .. " SCREENSHOTS   /   PAGE " .. page .. " OF " .. pages)
        )
    )
    for i, card in ipairs(cards) do
      local capture = filtered[(page - 1) * #cards + i]
      local image = setImage(card.image, capture, i)
      card.button.capture = capture
      card.button:setAlpha(capture and 1 or 0)
      card.frame:setAlpha(capture and 1 or 0)
      if capture then
        card.button:setLabel(capture.map .. "  /  " .. capture.date .. (image == false and "  /  UNAVAILABLE" or ""))
      end
      local navigation = card.button.navigation
      navigation.left = i % 3 ~= 1 and cards[i - 1].button or nil
      navigation.right = i % 3 ~= 0 and i < count and cards[i + 1].button or nil
      navigation.up = i > 3 and cards[i - 3].button or filterButtons[i]
      navigation.down = i + 3 <= count and cards[i + 3].button or previous
    end
    for i = 1, #filterButtons do
      local column = math.min(i, 3)
      filterButtons[i].navigation.down = column <= count and cards[column].button or previous
    end
    previous.navigation.up = count > 0 and cards[count].button or filterButtons[1]
    nextPage.navigation.up = previous.navigation.up
  end
  bindBack(menu, controller, function()
    if preview then
      closePreview:processEvent({ name = "leftmouseup", controller = controller })
    else
      GoBack(menu, controller)
    end
  end)
  menu:addElement(LUI.UITimer.newElementTimer(500, false, update, menu))
  update()
  menu:processEvent({ name = "menu_loaded", controller = controller })
  menu:processEvent({ name = "update_state", menu = menu })
  focus(menu, controller, filterButtons[1])
  return menu
end

local function modelValue(model, name)
  local child = model and Engine.GetModel(model, name)
  return child and Engine.GetModelValue(child)
end

local function normalized(value)
  return type(value) == "string" and value:lower():gsub("[^%w]", "") or ""
end

local groups = {
  { name = "Graphics", aliases = { "graphics", "video", "display" } },
  { name = "Audio", aliases = { "audio", "sound", "voice", "volume" } },
  { name = "Controls", aliases = { "controls", "control", "keyboard", "mouse", "gamepad", "keybind" } },
  { name = "Gameplay", aliases = { "gameplay", "gameoptions", "game" } },
  { name = "Network", aliases = { "network", "connection" } },
  { name = "Content Filter", aliases = { "contentfilter" } },
}

local function groupFor(name)
  local key = normalized(name)
  for _, group in ipairs(groups) do
    for _, alias in ipairs(group.aliases) do
      if key:find(alias, 1, true) then
        return group
      end
    end
  end
end

local function elementModel(element)
  if element.getModel then
    local ok, model = pcall(element.getModel, element)
    if ok then
      return model
    end
  end
end

local function labelOf(model)
  return modelValue(model, "displayText") or modelValue(model, "label") or modelValue(model, "name")
end

local function categoryFor(origin, group)
  if not origin or not group then
    return
  end
  local best, score
  walk(origin.widget, function(element)
    local handler = element.buttonFunctions and element.buttonFunctions[keys.LUI_KEY_XBA_PSCROSS]
    if type(handler) ~= "function" or element == origin.widget then
      return
    end
    local label = labelOf(elementModel(element))
    local raw = normalized(label)
    local translated = type(label) == "string" and normalized(Engine.Localize(label)) or ""
    local id = normalized(element.id)
    local childLabels = {}
    if raw == "" and translated == "" then
      walk(element, function(child)
        if child == element then
          return
        end
        local value = labelOf(elementModel(child))
        if not value and type(child.getText) == "function" then
          local ok, caption = pcall(child.getText, child)
          value = ok and caption or nil
        end
        if type(value) == "string" then
          childLabels[#childLabels + 1] = normalized(value)
        end
      end)
    end
    for _, alias in ipairs(group.aliases) do
      local rank = (raw == alias or translated == alias) and 3
        or (raw:find(alias, 1, true) or translated:find(alias, 1, true)) and 2
        or id:find(alias, 1, true) and 1
        or 0
      for _, caption in ipairs(childLabels) do
        if caption == alias then
          rank = math.max(rank, 2)
        elseif caption:find(alias, 1, true) then
          rank = math.max(rank, 1)
        end
      end
      if rank > (score or 0) then
        best, score = element, rank
      end
    end
  end)
  return best
end

local function settingKey(model)
  return modelValue(model, "profileVarName")
    or modelValue(model, "command")
    or modelValue(model, "label")
    or modelValue(model, "displayText")
    or modelValue(model, "name")
end

local function sourceTitle(name, group)
  local display = name:gsub("^Options?", ""):gsub("^PC", "")
  local lower = display:lower()
  for _, alias in ipairs(group.aliases) do
    if lower:sub(1, #alias) == alias then
      local section = display:sub(#alias + 1):gsub("(%l)(%u)", "%1 %2")
      if section == "" then
        return group.name
      end
      return group.name .. " / " .. section
    end
  end
  return display == "" and group.name or display:gsub("(%l)(%u)", "%1 %2")
end

local function getSettingsIndex(menu, controller)
  local settings, seen, sources = {}, {}, {}
  local origin = searchRoots[controller]
  local routes = {}
  for _, group in ipairs(groups) do
    routes[group] = categoryFor(origin, group)
  end
  for name, source in pairs(DataSources) do
    local group = groupFor(name)
    if
      type(name) == "string"
      and name:lower():match("^option")
      and group
      and routes[group]
      and type(source) == "table"
      and type(source.prepare) == "function"
      and type(source.getItem) == "function"
      and type(source.getWidgetTypeForItem) == "function"
    then
      sources[#sources + 1] = name
    end
  end
  table.sort(sources)
  for _, name in ipairs(sources) do
    local source, group = DataSources[name], groupFor(name)
    local probe = LUI.UIList.new(menu, controller, 0, 0, nil, false, false, 0, 0, false, false)
    local ok, failure = pcall(function()
      source.prepare(controller, probe, nil)
      local rows = probe.customDataSourceHelper and probe[probe.customDataSourceHelper]
      for index, item in ipairs(rows or {}) do
        local model = item.model
        local label = labelOf(model)
        local key = settingKey(model)
        local kind = modelValue(model, "widgetType")
        if
          type(label) == "string"
          and label ~= ""
          and type(key) == "string"
          and kind ~= "spacer"
          and source.getWidgetTypeForItem(probe, model, index)
        then
          local identity = name .. ":" .. key
          if not seen[identity] then
            seen[identity] = true
            settings[#settings + 1] = {
              label = Engine.Localize(label),
              description = Engine.Localize(modelValue(model, "description") or ""),
              key = key,
              source = name,
              category = group.name,
              section = sourceTitle(name, group),
              group = group,
            }
          end
        end
      end
    end)
    if source.cleanup then
      pcall(source.cleanup, probe)
    end
    probe:close()
    if not ok then
      print("[BOIII Settings Search] Could not index " .. name .. ": " .. tostring(failure))
    end
  end
  table.sort(settings, function(a, b)
    if a.label == b.label then
      return a.source < b.source
    end
    return a.label < b.label
  end)
  return settings
end

local function isSource(list, name)
  local wanted = normalized(name)
  for _, field in ipairs({ "dataSourceName", "dataSource", "customDataSourceHelper" }) do
    local value = normalized(list[field])
    if value == wanted or value == "pc" .. wanted then
      return true
    end
  end
  return false
end

local function matchSetting(element, setting)
  return settingKey(elementModel(element)) == setting.key
end

local function selectNativeItem(list, item, menu, controller)
  if list and type(list.setActiveItem) == "function" then
    local ok = pcall(list.setActiveItem, list, item)
    if not ok then
      print("[BOIII Settings Search] Native list could not select item directly")
    end
  end
  focus(menu, controller, item)
end

local function locateSetting(root, menu, controller, setting, observed)
  local target, owner
  walk(root, function(list)
    if target or (observed[list] ~= setting.source and not isSource(list, setting.source)) then
      return
    end
    walk(list, function(element)
      if not target and element ~= list and matchSetting(element, setting) then
        if element.navigation or element.buttonFunctions then
          target, owner = element, list
        end
      end
    end)
    if target then
      return
    end
    local rows = list.customDataSourceHelper and list[list.customDataSourceHelper]
    for index, row in ipairs(rows or {}) do
      if settingKey(row.model) == setting.key then
        if type(list.findItem) == "function" then
          local ok, item = pcall(list.findItem, list, { model = row.model }, nil, false, false)
          if
            ok
            and item
            and (type(item) == "userdata" or type(item) == "table")
            and item.processEvent
            and matchSetting(item, setting)
          then
            target, owner = item, list
          end
        end
        if not target and type(list.getItemAtPosition) == "function" then
          for _, position in ipairs({ { index, 1 }, { 1, index } }) do
            local ok, item = pcall(list.getItemAtPosition, list, position[1], position[2])
            if
            ok
            and item
            and (type(item) == "userdata" or type(item) == "table")
            and item.processEvent
            and matchSetting(item, setting)
          then
              target, owner = item, list
              break
            end
          end
        end
        if not target and type(list.setActiveIndex) == "function" then
          pcall(list.setActiveIndex, list, index)
        end
        break
      end
    end
  end)
  if target then
    selectNativeItem(owner, target, menu, controller)
    return true
  end
  return false
end

local function findNativeTab(root, setting)
  local wanted = normalized(setting.source):gsub("^options?", ""):gsub("^pc", "")
  local best, bestScore
  walk(root, function(element)
    local model = elementModel(element)
    local widget = modelValue(model, "tabWidget")
    local tabName = modelValue(model, "tabName")
    if type(widget) ~= "string" or not (element.navigation or element.buttonFunctions) then
      return
    end
    local widgetKey = normalized(widget)
    local tabKey = normalized(tabName)
    local titleKey = normalized(setting.section)
    local score = 0
    if #wanted > 0 and widgetKey:find(wanted, 1, true) then
      score = 10
    elseif #titleKey > 0 and widgetKey:find(titleKey, 1, true) then
      score = 8
    else
      for _, alias in ipairs(setting.group.aliases) do
        local suffix = wanted:match("^" .. alias .. "(.+)$")
        if suffix and (widgetKey:sub(-#suffix) == suffix or tabKey:find(suffix, 1, true)) then
          score = math.max(score, #suffix)
        end
      end
    end
    if score > (bestScore or 0) then
      best, bestScore = element, score
    end
  end)
  return best
end

local function openNativeSetting(searchMenu, controller, setting)
  local origin = searchRoots[controller]
  local category = categoryFor(origin, setting.group)
  if not origin or not category then
    return false
  end

  local opened, observed = {}, setmetatable({}, { __mode = "k" })
  local function remember(candidate)
    if (type(candidate) == "userdata" or type(candidate) == "table") and candidate.addElement then
      for _, previous in ipairs(opened) do
        if previous == candidate then
          return
        end
      end
      opened[#opened + 1] = candidate
    end
  end

  local newMenu, setDataSource = CoD.Menu.NewForUIEditor, LUI.UIList.setDataSource
  local originalPopup, originalOverlay = OpenPopup, OpenOverlay
  CoD.Menu.NewForUIEditor = function(...)
    local created = newMenu(...)
    remember(created)
    return created
  end
  if type(setDataSource) == "function" then
    LUI.UIList.setDataSource = function(list, source, ...)
      observed[list] = source
      return setDataSource(list, source, ...)
    end
  end
  if type(originalPopup) == "function" then
    OpenPopup = function(...)
      local created = originalPopup(...)
      remember(created)
      return created
    end
  end
  if type(originalOverlay) == "function" then
    OpenOverlay = function(...)
      local created = originalOverlay(...)
      remember(created)
      return created
    end
  end

  local ok, result = pcall(function()
    local returned = GoBack(searchMenu, controller)
    local current = searchRoots[controller] or origin
    local nativeCategory = categoryFor(current, setting.group)
    local nativeAction = nativeCategory and nativeCategory.buttonFunctions[keys.LUI_KEY_XBA_PSCROSS]
    if type(nativeAction) ~= "function" then
      return false
    end
    local host = current.menu or returned
    focus(host, controller, nativeCategory)
    return nativeAction(nativeCategory, host, controller, elementModel(nativeCategory))
  end)
  CoD.Menu.NewForUIEditor = newMenu
  LUI.UIList.setDataSource = setDataSource
  OpenPopup, OpenOverlay = originalPopup, originalOverlay
  if not ok or result == false then
    print("[BOIII Settings Search] Native category did not open: " .. tostring(result))
    return false
  end

  if #opened == 0 then
    remember((searchRoots[controller] or origin).menu)
  end
  local root = opened[#opened]
  if not root then
    return false
  end
  local attempts, switched = 0, {}
  local timer
  timer = LUI.UITimer.newElementTimer(75, false, function()
    attempts = attempts + 1
    local success, found = pcall(function()
      for i = #opened, 1, -1 do
        local candidate = opened[i]
        if locateSetting(candidate, candidate, controller, setting, observed) then
          return true
        end
        local tab = findNativeTab(candidate, setting)
        if tab and not switched[tab] then
          switched[tab] = true
          local parent = tab.getParent and tab:getParent()
          while parent and type(parent.setActiveItem) ~= "function" and parent.getParent do
            parent = parent:getParent()
          end
          selectNativeItem(parent, tab, candidate, controller)
        end
      end
      return false
    end)
    if (success and found) or attempts >= 30 or not success then
      if not success or not found then
        print(
          "[BOIII Settings Search] Could not locate native setting " .. setting.source .. "/" .. setting.key
        )
      end
      timer:close()
    end
  end, root)
  root:addElement(timer)
  return true
end

local function searchAccent()
  local value = Engine.DvarString(nil, "boiii_menuAccent") or ""
  local r, g, b = value:match("^#?(%x%x)(%x%x)(%x%x)$")
  if r then
    return tonumber(r, 16) / 255, tonumber(g, 16) / 255, tonumber(b, 16) / 255
  end
  return 1, 0.48, 0.14
end

local function searchRow(menu, controller, top, activate)
  local row = LUI.UIButton.new()
  row:setLeftRight(true, false, 78, 1202)
  row:setTopBottom(true, false, top, top + 47)
  row:makeFocusable()
  row:setHandleMouse(true)
  if row.setHandleMouseMove then
    row:setHandleMouseMove(true)
  end
  row.navigation = {}
  local fill = panel(row, 0, 1124, 0, 47, 0.075, 0.085, 0.10, 0.95)
  local line = panel(row, 0, 1124, 46, 47, 0.30, 0.33, 0.36, 0.35)
  local r, g, b = searchAccent()
  local accent = panel(row, 0, 3, 0, 47, r, g, b, 0)
  local name = text(row, "", 19, 720, 13, 33)
  local category = text(row, "", 750, 1062, 15, 32)
  local arrow = text(row, ">", 1080, 1110, 13, 34)
  category:setRGB(0.66, 0.70, 0.75)
  arrow:setRGB(r, g, b)
  local focused, hovered = false, false
  local function paint()
    local active = focused or hovered
    fill:setRGB(active and 0.20 or 0.075, active and 0.19 or 0.085, active and 0.18 or 0.10)
    accent:setAlpha(active and 1 or 0)
    line:setAlpha(active and 0.75 or 0.35)
    name:setRGB(active and 1 or 0.91, active and 1 or 0.93, active and 1 or 0.96)
    arrow:setAlpha(active and 1 or 0.35)
  end
  row.setResult = function(self, setting)
    self.setting = setting
    self:setAlpha(setting and 1 or 0)
    self:setHandleMouse(setting ~= nil)
    name:setText(setting and setting.label or "")
    category:setText(setting and setting.section or "")
    focused, hovered = false, false
    paint()
  end
  row:registerEventHandler("gain_focus", function(self, event)
    if not self.setting then
      return false
    end
    focused = true
    paint()
    if self.gainFocus then
      return self:gainFocus(event)
    end
    return true
  end)
  row:registerEventHandler("lose_focus", function(self, event)
    focused = false
    paint()
    if self.loseFocus then
      return self:loseFocus(event)
    end
  end)
  row:registerEventHandler("mouseenter", function()
    hovered = true
    paint()
  end)
  row:registerEventHandler("mouseleave", function()
    hovered = false
    paint()
  end)
  local function select()
    return row.setting and activate(row.setting) or false
  end
  row:registerEventHandler("leftmousedown", function(self)
    self:processEvent({ name = "gain_focus", controller = controller })
    return true
  end)
  row:registerEventHandler("leftmouseup", select)
  row:registerEventHandler("button_action", select)
  menu:AddButtonCallbackFunction(row, controller, keys.LUI_KEY_XBA_PSCROSS, "ENTER", select, function(_, active)
    CoD.Menu.SetButtonLabel(active, keys.LUI_KEY_XBA_PSCROSS, "MENU_SELECT")
    return row.setting ~= nil
  end, false)
  menu:addElement(row)
  return row
end

LUI.createMenu.BoiiiSettingsSearch = function(controller)
  local menu = makeMenu("BoiiiSettingsSearch", "SEARCH SETTINGS", controller)
  local r, g, b = searchAccent()
  panel(menu, 58, 1222, 86, 648, 0.035, 0.043, 0.053, 0.97)
  panel(menu, 58, 1222, 86, 89, r, g, b, 0.9)
  local index = getSettingsIndex(menu, controller)
  local query, pending, page, pages = "", false, 1, 1
  local rows = {}
  local update
  local function search()
    pending = true
    Engine.SetDvar("ui_keyboard_dvar_edit", query)
    ShowKeyboard(menu, menu, controller, "KEYBOARD_TYPE_SERVER_FILTER_KEYWORDS")
    return true
  end
  local searchBar = button(menu, menu, controller, "SEARCH FOR A SETTING", 78, 1060, 104, 150, search)
  local clear = button(menu, menu, controller, "CLEAR", 1072, 1202, 104, 150, function()
    query, pending, page = "", false, 1
    update()
    return true
  end)
  local status = text(menu, "", 78, 1202, 161, 180)
  status:setRGB(0.67, 0.72, 0.77)
  panel(menu, 78, 1202, 190, 191, 0.33, 0.36, 0.39, 0.6)
  local settingHeading = text(menu, "SETTING", 97, 730, 197, 213)
  local categoryHeading = text(menu, "NATIVE MENU", 828, 1182, 197, 213)
  settingHeading:setRGB(0.55, 0.61, 0.67)
  categoryHeading:setRGB(0.55, 0.61, 0.67)

  local navigating = false
  for i = 1, 7 do
    rows[i] = searchRow(menu, controller, 222 + (i - 1) * 49, function(setting)
      if navigating then
        return true
      end
      if not categoryFor(searchRoots[controller], setting.group) then
        status:setText("This setting's native menu is not available here.")
        return false
      end
      navigating = true
      local opened = openNativeSetting(menu, controller, setting)
      navigating = opened
      return opened
    end)
  end
  local previous = button(menu, menu, controller, "PREVIOUS", 78, 250, 594, 630, function()
    page = math.max(1, page - 1)
    update()
    return true
  end)
  local nextPage = button(menu, menu, controller, "NEXT", 1030, 1202, 594, 630, function()
    page = math.min(pages, page + 1)
    update()
    return true
  end)
  local pageLabel = text(menu, "", 490, 790, 602, 622)
  pageLabel:setAlignment(Enum.LUIAlignment.LUI_ALIGNMENT_CENTER)
  pageLabel:setRGB(0.68, 0.73, 0.78)
  previous.navigation.right = nextPage
  nextPage.navigation.left = previous
  searchBar.navigation.right = clear
  clear.navigation.left = searchBar

  update = function()
    local matches, terms = {}, {}
    for word in query:lower():gmatch("%S+") do
      terms[#terms + 1] = word
    end
    for _, setting in ipairs(index) do
      local haystack =
        (setting.label .. " " .. setting.section .. " " .. setting.description .. " " .. setting.key):lower()
      local match = true
      for _, term in ipairs(terms) do
        if not haystack:find(term, 1, true) then
          match = false
          break
        end
      end
      if match then
        matches[#matches + 1] = setting
      end
    end
    pages = math.max(1, math.ceil(#matches / #rows))
    page = math.min(page, pages)
    searchBar:setLabel(query == "" and "SEARCH FOR A SETTING" or query)
    status:setText(#matches == 0 and "No native settings found." or string.format("%d SETTINGS", #matches))
    pageLabel:setText(string.format("PAGE %d OF %d", page, pages))
    local count = math.min(#rows, math.max(0, #matches - (page - 1) * #rows))
    for i, row in ipairs(rows) do
      row:setResult(matches[(page - 1) * #rows + i])
      row.navigation.up = rows[i - 1] or searchBar
      row.navigation.down = i < count and rows[i + 1] or previous
    end
    searchBar.navigation.down = count > 0 and rows[1] or previous
    clear.navigation.down = searchBar.navigation.down
    previous.navigation.up = rows[count] or searchBar
    nextPage.navigation.up = previous.navigation.up
    previous:setAlpha(page > 1 and 1 or 0.45)
    nextPage:setAlpha(page < pages and 1 or 0.45)
  end

  local function updateQuery(value)
    if type(value) == "string" and value ~= query then
      query, page = value, 1
      update()
    end
  end
  local function keyboardResult(_, event)
    if not pending then
      return false
    end
    pending = false
    updateQuery(event.input or event.text or Engine.DvarString(nil, "ui_keyboard_dvar_edit"))
    focus(menu, controller, searchBar)
    return true
  end
  menu:registerEventHandler("ui_keyboard_input", keyboardResult)
  menu:registerEventHandler("ui_keyboard_complete", keyboardResult)
  menu:addElement(LUI.UITimer.newElementTimer(125, false, function()
    if pending then
      updateQuery(Engine.DvarString(nil, "ui_keyboard_dvar_edit"))
    end
  end, menu))
  bindBack(menu, controller, function()
    GoBack(menu, controller)
  end)
  update()
  menu:processEvent({ name = "menu_loaded", controller = controller })
  menu:processEvent({ name = "update_state", menu = menu })
  focus(menu, controller, searchBar)
  return menu
end

for _, name in ipairs({ "BoiiiScreenshotGallery", "BoiiiSettingsSearch" }) do
  local factory = LUI.createMenu[name]
  LUI.createMenu[name] = function(controller)
    local ok, result = pcall(factory, controller)
    if not ok then
      print("[BOIII Native Tools] Failed to create " .. name .. ": " .. tostring(result))
      error(result)
    end
    return result
  end
end
