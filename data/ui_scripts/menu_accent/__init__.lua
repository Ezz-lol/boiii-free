if not CoD or not LUI then
  return
end

local function accent()
  local value = Engine.DvarString(nil, "boiii_menuAccent") or ""
  local hex = value:match("^#?(%x%x%x%x%x%x)$")
  if not hex then
    return
  end
  return tonumber(hex:sub(1, 2), 16) / 255,
    tonumber(hex:sub(3, 4), 16) / 255,
    tonumber(hex:sub(5, 6), 16) / 255,
    "#" .. hex:upper()
end

local tracked = setmetatable({}, { __mode = "k" })

local function readRGB(r, g, b)
  if type(r) == "string" and g == nil and b == nil then
    local red, green, blue = r:match("^%s*(%d+)%s+(%d+)%s+(%d+)%s*$")
    if red then
      return tonumber(red) / 255, tonumber(green) / 255, tonumber(blue) / 255
    end
  elseif type(r) == "number" and type(g) == "number" and type(b) == "number" then
    return r, g, b
  end
end

local function useNativeColour(element, namedHighlight)
  if tracked[element] then
    local style = tracked[element]
    style.highlight = style.highlight or namedHighlight
    style.apply()
    return style.apply
  end
  local nativeSetRGB = element.setRGB
  if type(nativeSetRGB) ~= "function" then
    return
  end

  local style = { highlight = namedHighlight }
  tracked[element] = style
  local red, green, blue = 1, 1, 1
  local packed
  local originalKnown, tinted = false, false
  if type(element.getRGB) == "function" then
    local ok, r, g, b = pcall(element.getRGB, element)
    if ok then
      local rr, gg, bb = readRGB(r, g, b)
      if rr then
        red, green, blue = rr, gg, bb
        packed = type(r) == "string" and r or nil
        originalKnown = true
      end
    end
  end

  local function byte(value)
    return math.floor(value * 255 + 0.5)
  end

  local function apply()
    local r, g, b, hex = accent()
    local baked = style.applyImage and style.applyImage(hex)

    local originalOrange = red > 0.45 and green > 0.10 and green < red * 0.80 and blue < green * 0.85
    local level = math.max(red, green, blue)
    if r and (style.highlight or originalOrange) then
      tinted = true
      if baked then
        r, g, b = 1, 1, 1
      end
      if packed then
        return nativeSetRGB(element, string.format("%d %d %d", byte(r * level), byte(g * level), byte(b * level)))
      end
      return nativeSetRGB(element, r * level, g * level, b * level)
    end
    if originalKnown or tinted then
      tinted = false
      if packed then
        return nativeSetRGB(element, packed)
      end
      return nativeSetRGB(element, red, green, blue)
    end
  end

  element.setRGB = function(_, r, g, b)
    local rr, gg, bb = readRGB(r, g, b)
    if not rr then
      return nativeSetRGB(element, r, g, b)
    end
    red, green, blue = rr, gg, bb
    packed = type(r) == "string" and r or nil
    originalKnown = true
    return apply()
  end
  style.apply = apply
  apply()
  return apply
end

local glowAssets = {}
local function isTabHighlight(name)
  return type(name) == "string"
    and name:match("^uie_t7_menu_")
    and name:find("tab", 1, true)
    and not name:find("inactive", 1, true)
    and not name:find("unselected", 1, true)
    and (
      name:find("focus", 1, true)
      or name:find("active", 1, true)
      or name:find("selected", 1, true)
      or name:find("highlight", 1, true)
      or name:find("glow", 1, true)
      or name:find("rollover", 1, true)
    )
end

local function captureImages(callback, ...)
  local register = RegisterImage
  RegisterImage = function(name, ...)
    local image = register(name, ...)
    if image and isTabHighlight(name) then
      glowAssets[image] = name
      glowAssets[name] = name
    end
    return image
  end
  local ok, result = pcall(callback, ...)
  RegisterImage = register
  if not ok then
    error(result)
  end
  return result
end

for _, name in ipairs({
  "uie_t7_menu_frontend_buttonfocusfull",
  "uie_t7_menu_frontend_buttonfocusarrow",
  "uie_t7_cp_hud_enemytarget_glow",
}) do
  local image = RegisterImage(name)
  if image then
    glowAssets[image] = name
  end
  glowAssets[name] = name
end

local function nativeWidget(new, ...)
  local newImage = LUI.UIImage and LUI.UIImage.new
  if type(newImage) ~= "function" then
    return new(...)
  end
  LUI.UIImage.new = function(...)
    local element = newImage(...)
    local setImage = element.setImage
    if type(setImage) == "function" and not element.boiiiAccentImage then
      element.boiiiAccentImage = true
      element.setImage = function(self, image, ...)
        local result = setImage(self, image, ...)
        local name = glowAssets[image] or (isTabHighlight(image) and image)
        local style = tracked[self]
        if name then
          if not style then
            useNativeColour(self, true)
            style = tracked[self]
          end
          if style then
            local original = image
            local tintedImage, attempted, active
            style.applyImage = function(hex)
              if hex and attempted ~= hex then
                attempted = hex
                local replacement = BoiiiMenuAccent
                  and BoiiiMenuAccent.NeutralImage
                  and BoiiiMenuAccent.NeutralImage(name, hex)
                tintedImage = replacement and RegisterImage(replacement)
              end
              if hex and not tintedImage then
                setImage(self, original)
                active = nil
                return false
              end
              if active ~= hex then
                setImage(self, hex and tintedImage or original)
                active = hex
              end
              return hex ~= nil
            end
            style.apply()
          end
        elseif style and style.applyImage then
          style.applyImage = nil
          style.highlight = false
          style.apply()
        end
        return result
      end
    end
    return element
  end
  local ok, result = pcall(captureImages, new, ...)
  LUI.UIImage.new = newImage
  if not ok then
    error(result)
  end
  return result
end

local function tintWidget(widget)
  if not widget or widget.boiiiMenuAccent then
    return widget
  end
  widget.boiiiMenuAccent = true

  local refreshers = {}
  local seen = {}
  local function inspect(element, inheritedHighlight)
    if seen[element] then
      return
    end
    seen[element] = true
    local tag = type(element.id) == "string" and element.id:lower() or ""
    local excluded = tag:find("text", 1, true)
      or tag:find("label", 1, true)
      or tag:find("title", 1, true)
      or tag:find("icon", 1, true)
      or tag:find("warning", 1, true)
      or tag:find("stroke", 1, true)
    local highlight = inheritedHighlight
      or tag:find("focus", 1, true)
      or tag:find("glow", 1, true)
      or tag:find("highlight", 1, true)
      or tag:find("rollover", 1, true)
      or (tag:find("selected", 1, true) and not tag:find("unselected", 1, true))
    local background = tag:find("back", 1, true) or tag:find("frame", 1, true) or tag:find("gradient", 1, true)
    if not excluded and (highlight or background or tracked[element]) then
      local refresh = useNativeColour(element, highlight)
      if refresh then
        refreshers[#refreshers + 1] = refresh
      end
    end

    local child = element.getFirstChild and element:getFirstChild()
    while child do
      inspect(child, highlight and not excluded)
      child = child.getNextSibling and child:getNextSibling()
    end
  end

  local child = widget.getFirstChild and widget:getFirstChild()
  while child do
    inspect(child)
    child = child.getNextSibling and child:getNextSibling()
  end

  local function refresh()
    for _, apply in ipairs(refreshers) do
      apply()
    end
  end

  for _, event in ipairs({ "gain_focus", "lose_focus", "mouseenter", "mouseleave" }) do
    local handlers = widget.m_eventHandlers
    local previous = type(handlers) == "table" and handlers[event]
    if type(previous) == "function" then
      widget:registerEventHandler(event, function(element, args)
        local result = captureImages(previous, element, args)
        refresh()
        return result
      end)
    end
  end
  if type(widget.setState) == "function" then
    local setState = widget.setState
    widget.setState = function(element, ...)
      local result = captureImages(setState, element, ...)
      refresh()
      return result
    end
  end
  return widget
end
local function withStyledLists(new, ...)
  local function wrapSetter(class)
    local setWidgetType = class and class.setWidgetType
    if type(setWidgetType) ~= "function" then
      return function() end
    end
    local explicit = rawget(class, "setWidgetType")
    class.setWidgetType = function(list, original)
      if type(original) ~= "table" or type(original.new) ~= "function" or original.boiiiAccentRow then
        return setWidgetType(list, original)
      end
      local styled = InheritFrom(original)
      styled.boiiiAccentRow = true
      styled.new = function(...)
        return tintWidget(nativeWidget(original.new, ...))
      end
      return setWidgetType(list, styled)
    end
    return function()
      class.setWidgetType = explicit
    end
  end
  local restoreGrid = wrapSetter(LUI.GridLayout)
  local restoreList = wrapSetter(LUI.UIList)
  local ok, result = pcall(nativeWidget, new, ...)
  restoreList()
  restoreGrid()
  if not ok then
    error(result)
  end
  return result
end

local function wrapListConstructor(name)
  local class = CoD[name]
  if not class or type(class.new) ~= "function" or class.boiiiMenuAccentConstructor then
    return
  end
  class.boiiiMenuAccentConstructor = true
  local new = class.new
  class.new = function(...)
    return tintWidget(withStyledLists(new, ...))
  end
end

local function wrapButton(name)
  local class = CoD[name]
  if not class or type(class.new) ~= "function" or class.boiiiMenuAccentConstructor then
    return
  end
  class.boiiiMenuAccentConstructor = true
  local new = class.new
  class.new = function(...)
    return tintWidget(nativeWidget(new, ...))
  end
end

for _, path in ipairs({
  "ui.uieditor.menus.StartMenu.StartMenu_Main",
  "ui.uieditor.widgets.StartMenu.StartMenu_GameOptions",
  "ui.uieditor.widgets.StartMenu.StartMenu_GameOptions_ZM",
  "ui.uieditor.widgets.StartMenu.StartMenu_Options",
  "ui.uieditor.widgets.Lobby.Common.FE_TabBar",
  "ui.uieditor.widgets.Lobby.Common.FE_TabBarTab",
}) do
  pcall(require, path)
end

wrapListConstructor("StartMenu_GameOptions")
wrapListConstructor("StartMenu_GameOptions_ZM")
wrapListConstructor("StartMenu_Options")
wrapListConstructor("FE_TabBar")
wrapButton("FE_TabBarTab")
wrapButton("FE_TabBarTabInternal")
wrapButton("List1ButtonLarge_PH")
wrapButton("FE_List1ButtonLarge_PH")

if LUI.createMenu and not LUI.createMenu.StartMenu_Main then
  pcall(require, "ui.uieditor.menus.StartMenu.StartMenu_Main")
end
local startMenu = LUI.createMenu and LUI.createMenu.StartMenu_Main
if type(startMenu) == "function" and startMenu ~= BoiiiAccentStartMenu then
  BoiiiAccentStartMenu = function(...)
    return tintWidget(withStyledLists(startMenu, ...))
  end
  LUI.createMenu.StartMenu_Main = BoiiiAccentStartMenu
end
