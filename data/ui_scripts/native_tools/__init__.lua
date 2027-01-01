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
  local element = newContainer()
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
  local function activate()
    return action(element) ~= false
  end
  element:registerEventHandler("leftmouseup", activate)
  element:registerEventHandler("button_action", activate)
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
  local menu = CoD.Menu.NewForUIEditor(name)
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
      local _, _, right, bottom = original:getLocalRect()
      right = right and right > 274 and right or 1280
      bottom = bottom and bottom > 46 and bottom or 620
      local left = math.max(36, right - 274)
      local function open()
        if widget == "StartMenu_Options" then
          searchRoots[controller] = { widget = original, menu = menu }
        end
        OpenPopup(menu, popup, controller)
        return true
      end
      local top = math.min(478, bottom - 43)
      local entry = button(original, menu, controller, label, left, left + 234, top, top + 34, open)
      entry:setPriority(200)
      walk(original, function(row)
        if row ~= entry and row.buttonFunctions and row.buttonFunctions[keys.LUI_KEY_XBA_PSCROSS] then
          row.navigation = row.navigation or {}
          if not row.navigation.right then
            row.navigation.right = entry
            entry.navigation.left = entry.navigation.left or row
          end
        end
      end)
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

local function sourceTitle(name)
  return name:gsub("^Options?", ""):gsub("(%l)(%u)", "%1 %2")
end

local function getSettingsIndex(menu, controller)
  local settings = {}
  local probe = LUI.UIList.new(menu, controller, 0, 0, nil, false, false, 0, 0, false, false)
  local sources = {}
  for name, source in pairs(DataSources) do
    local lower = type(name) == "string" and name:lower() or ""
    if
      (lower:match("^option") or lower:match("settings") or lower:match("keybind"))
      and type(source) == "table"
      and type(source.prepare) == "function"
      and type(source.getItem) == "function"
      and type(source.getWidgetTypeForItem) == "function"
    then
      sources[#sources + 1] = name
    end
  end
  for _, name in ipairs(sources) do
    local source = DataSources[name]
    pcall(function()
      probe.customDataSourceHelper = nil
      source.prepare(controller, probe, nil)
      local rows = probe.customDataSourceHelper and probe[probe.customDataSourceHelper]
      for index, item in ipairs(rows or {}) do
        local label = modelValue(item.model, "label")
          or modelValue(item.model, "displayText")
          or modelValue(item.model, "name")
        local kind = modelValue(item.model, "widgetType")
        if
          type(label) == "string"
          and label ~= ""
          and kind ~= "spacer"
          and source.getWidgetTypeForItem(probe, item.model, index)
        then
          settings[#settings + 1] = {
            label = Engine.Localize(label),
            description = Engine.Localize(modelValue(item.model, "description") or ""),
            key = modelValue(item.model, "profileVarName") or label,
            source = name,
            category = sourceTitle(name),
          }
        end
      end
      if source.cleanup then
        source.cleanup(probe)
      end
    end)
  end
  probe:close()
  table.sort(settings, function(a, b)
    if a.label == b.label then
      return a.source < b.source
    end
    return a.label < b.label
  end)
  return settings
end

local selectedSettings = {}

local function settingKey(model)
  return modelValue(model, "profileVarName")
    or modelValue(model, "label")
    or modelValue(model, "displayText")
    or modelValue(model, "name")
end

local function focusSetting(list, menu, controller, setting)
  local target
  walk(list, function(element)
    local model = element.getModel and element:getModel()
    if model and settingKey(model) == setting.key then
      target = target or element
    end
  end)
  if target then
    focus(menu, controller, target)
  end
end

local function openNativeCategory(controller, setting)
  local origin = searchRoots[controller]
  if not origin then
    return false
  end
  local name = setting.source:lower()
  local group
  for _, candidate in ipairs({ "graphics", "audio", "controls", "contentfilter", "gameplay", "network" }) do
    if name:find(candidate, 1, true) then
      group = candidate
      break
    end
  end
  group = group or (name:find("sound", 1, true) and "audio") or (name:find("keybind", 1, true) and "controls")
  if not group then
    return false
  end
  local category, action
  walk(origin.widget, function(element)
    local handler = element.buttonFunctions and element.buttonFunctions[keys.LUI_KEY_XBA_PSCROSS]
    if category or type(handler) ~= "function" or not element.getModel then
      return
    end
    local model = element:getModel()
    local label = modelValue(model, "displayText") or modelValue(model, "label") or modelValue(model, "name")
    if type(label) ~= "string" then
      return
    end
    local key = label:lower():gsub("[^%w]", "")
    local translated = Engine.Localize(label):lower():gsub("[^%w]", "")
    if
      key:find(group, 1, true)
      or translated:find(group, 1, true)
      or (group == "audio" and key:find("sound", 1, true))
    then
      category, action = element, handler
    end
  end)
  return category, action, origin.menu
end

LUI.createMenu.BoiiiSettingsSearchResult = function(controller)
  local setting = selectedSettings[controller]
  local menu = makeMenu("BoiiiSettingsSearchResult", setting and setting.category or "SETTINGS", controller)
  local source = setting and DataSources[setting.source]
  panel(menu, 28, 1252, 81, 656, 0.035, 0.043, 0.054, 0.94)
  panel(menu, 28, 1252, 81, 83, 1, 0.44, 0.10, 0.94)
  text(menu, setting and setting.label or "", 42, 1150, 94, 118)
  if source then
    local list = LUI.UIList.new(menu, controller, 0, 0, nil, false, false, 0, 0, false, false)
    list:makeFocusable()
    list:setLeftRight(true, false, 42, 1170)
    list:setTopBottom(true, false, 126, 620)
    list:setVerticalCount(11)
    list:setDataSource(setting.source)
    menu:addElement(list)
    focus(menu, controller, list)
    list:addElement(LUI.UITimer.newElementTimer(1, true, function()
      focusSetting(list, menu, controller, setting)
    end, list))
  end
  bindBack(menu, controller, function()
    GoBack(menu, controller)
  end)
  menu:processEvent({ name = "menu_loaded", controller = controller })
  menu:processEvent({ name = "update_state", menu = menu })
  return menu
end

LUI.createMenu.BoiiiSettingsSearch = function(controller)
  local menu = makeMenu("BoiiiSettingsSearch", "SEARCH SETTINGS", controller)
  panel(menu, 28, 1252, 73, 675, 0.035, 0.043, 0.054, 0.94)
  panel(menu, 28, 1252, 73, 75, 1, 0.44, 0.10, 0.94)
  panel(menu, 816, 1238, 150, 607, 0.074, 0.089, 0.109, 1)
  panel(menu, 816, 819, 150, 607, 1, 0.44, 0.10, 0.80)
  local heading = text(menu, "SETTING DETAILS", 838, 1215, 176, 198)
  heading:setRGB(1, 0.51, 0.22)
  local detailName = text(menu, "", 838, 1215, 218, 243)
  local detailCategory = text(menu, "", 838, 1215, 255, 277)
  detailCategory:setRGB(0.68, 0.73, 0.80)
  local detailDescription = text(menu, "", 838, 1215, 303, 325)
  if detailDescription.setAlignment then
    detailDescription:setAlignment(Enum.LUIAlignment.LUI_ALIGNMENT_TOP)
  end
  local index = getSettingsIndex(menu, controller)
  local query, pending, page, pages = "", false, 1, 1
  local rows = {}
  local status = text(menu, "", 42, 1238, 125, 149)
  local update
  local function search()
    pending = true
    Engine.SetDvar("ui_keyboard_dvar_edit", query)
    ShowKeyboard(menu, menu, controller, "KEYBOARD_TYPE_SERVER_FILTER_KEYWORDS")
  end
  local searchBar = button(menu, menu, controller, "SEARCH FOR A SETTING", 42, 1238, 85, 119, search)
  local function showDetail(setting)
    detailName:setText(setting and setting.label or "")
    detailCategory:setText(setting and setting.category or "")
    detailDescription:setText(setting and setting.description or "")
  end
  for i = 1, 12 do
    local top = 153 + (i - 1) * 38
    rows[i] = button(menu, menu, controller, "", 42, 798, top, top + 34, function(element)
      if not element.setting then
        return false
      end
      local setting = element.setting
      local category, action, host = openNativeCategory(controller, setting)
      if category then
        GoBack(menu, controller)
        local setDataSource = LUI.UIList.setDataSource
        if type(setDataSource) == "function" then
          LUI.UIList.setDataSource = function(list, name, ...)
            local result = setDataSource(list, name, ...)
            if name == setting.source then
              list:addElement(LUI.UITimer.newElementTimer(1, true, function()
                focusSetting(list, list.menu or host, controller, setting)
              end, list))
            end
            return result
          end
        end
        local ok, result = pcall(action, category, host, controller, category:getModel())
        LUI.UIList.setDataSource = setDataSource
        if ok and result ~= false then
          return true
        end
        selectedSettings[controller] = setting
        OpenPopup(host, "BoiiiSettingsSearchResult", controller)
        return true
      end
      selectedSettings[controller] = setting
      OpenPopup(menu, "BoiiiSettingsSearchResult", controller)
    end)
    local row = rows[i]
    local gain = type(row.m_eventHandlers) == "table" and row.m_eventHandlers.gain_focus
    row:registerEventHandler("gain_focus", function(element, event)
      showDetail(element.setting)
      if gain then
        return gain(element, event)
      end
      if element.gainFocus then
        return element:gainFocus(event)
      end
    end)
    row:registerEventHandler("mouseenter", function(element)
      showDetail(element.setting)
    end)
  end
  local previous = button(menu, menu, controller, "PREVIOUS", 42, 198, 622, 658, function()
    page = math.max(1, page - 1)
    update()
  end)
  local nextPage = button(menu, menu, controller, "NEXT", 210, 366, 622, 658, function()
    page = math.min(pages, page + 1)
    update()
  end)
  previous.navigation.right = nextPage
  nextPage.navigation.left = previous
  update = function()
    local matches = {}
    local terms = {}
    for word in query:lower():gmatch("%S+") do
      terms[#terms + 1] = word
    end
    for _, setting in ipairs(index) do
      local haystack = (setting.label .. " " .. setting.category .. " " .. setting.description):lower()
      local match = true
      for _, word in ipairs(terms) do
        if not haystack:find(word, 1, true) then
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
    status:setText(
      #matches > 0 and (#matches .. " SETTINGS   /   PAGE " .. page .. " OF " .. pages) or "No matching settings."
    )
    local count = math.min(#rows, math.max(0, #matches - (page - 1) * #rows))
    for i, row in ipairs(rows) do
      local item = matches[(page - 1) * #rows + i]
      row.setting = item
      row:setAlpha(item and 1 or 0)
      if item then
        row:setLabel(item.label)
      end
      row.navigation.up = rows[i - 1] or searchBar
      row.navigation.down = i < count and rows[i + 1] or previous
    end
    searchBar.navigation.down = count > 0 and rows[1] or previous
    previous.navigation.up = rows[count] or searchBar
    nextPage.navigation.up = previous.navigation.up
    showDetail(matches[(page - 1) * #rows + 1])
  end
  local function updateQuery(value)
    if type(value) == "string" and value ~= query then
      query = value
      page = 1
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
