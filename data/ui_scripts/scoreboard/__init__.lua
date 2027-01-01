local getClientName = GetClientName
local getClientClantag = GetClientClantag

local function decodeColors(text)
  return (text:gsub("`(%d)", "^%1"))
end

local function stripBrackets(text)
  return (text:gsub("^%[", ""):gsub("%]$", ""))
end

GetClientNameAndClanTag = function(controller, clientNum)
  local name = getClientName(controller, clientNum) or ""
  local tag
  local pipe = name:find("|", 1, true)
  if pipe then
    name, tag = name:sub(1, pipe - 1), name:sub(pipe + 1)
  end

  local overrideName = game.getclientoverridename(clientNum)
  local overrideTag = game.getclientoverridetag(clientNum)
  if overrideName ~= "" then
    name = overrideName
  end
  if overrideTag ~= "" then
    tag = overrideTag
  end

  if tag and tag ~= "" then
    return "^7[" .. decodeColors(stripBrackets(tag)) .. "^7]" .. decodeColors(name)
  end

  local clantag = stripBrackets(getClientClantag(controller, clientNum) or "")
  return (clantag ~= "" and "[" .. clantag .. "]" or "") .. decodeColors(name)
end

-- bots.txt display strings are exclusive to the scoreboard row. Keep the
-- global GetClientNameAndClanTag and the existing GSC overrides unchanged.
local function matchesName(value, name)
  if type(value) ~= "string" then
    return false
  end
  local plain = value:gsub("[%^`]%d", "")
  local expected = name:gsub("[%^`]%d", "")
  if expected == "" then
    return false
  end
  if plain == expected then
    return true
  end
  local pipe = plain:find("|", 1, true)
  if pipe then
    plain = plain:sub(1, pipe - 1)
  end
  if plain == expected then
    return true
  end
  if plain:sub(1, 1) == "[" then
    local close = plain:find("]", 2, true)
    return close ~= nil and plain:sub(close + 1) == expected
  end
  return false
end

local function getCustomBotText(controller, clientNum, value)
  -- The local player's row must never inherit a bot's identity, even while
  -- the scoreboard is rebuilding after a map restart.
  local localClientNum = Engine.GetClientNum(controller)
  if localClientNum == nil or localClientNum < 0 or clientNum == localClientNum then
    return nil
  end
  if not game.getscoreboardbotname or not game.getscoreboardbottag then
    return nil
  end
  local name = game.getscoreboardbotname(clientNum)
  if name == "" then
    return nil
  end
  local tag = game.getscoreboardbottag(clientNum)
  local overrideName = game.getclientoverridename(clientNum)
  local overrideTag = game.getclientoverridetag(clientNum)
  if overrideName ~= "" then
    name = overrideName
  end
  if overrideTag ~= "" then
    tag = overrideTag
  end
  -- A slot or widget can still contain the previous occupant's data. Only
  -- customize when both the current native name and incoming row text agree.
  -- On a mismatch, prefer the stock text (including during loading).
  if not matchesName(getClientName(controller, clientNum), name) or not matchesName(value, name) then
    return nil
  end
  return (tag ~= "" and "^7[" .. decodeColors(stripBrackets(tag)) .. "^7]" or "") .. decodeColors(name)
end

pcall(require, "ui.uieditor.widgets.Scoreboard.ScoreboardRowWidget")
if not CoD.ScoreboardRowWidget or CoD.ScoreboardRowWidget.boiiiNames then
  return
end

local palette = {}
local function refreshPalette()
  local changed = false
  if game.getscoreboardcolor then
    for _, key in ipairs({ "Accent", "Background", "Row", "Text", "Stats" }) do
      local value = game.getscoreboardcolor(key)
      local previous = palette[key] and palette[key].hex or ""
      if previous ~= value then
        changed = true
      end
      if type(value) == "string" and value:match("^#%x%x%x%x%x%x$") then
        palette[key] = {
          tonumber(value:sub(2, 3), 16) / 255,
          tonumber(value:sub(4, 5), 16) / 255,
          tonumber(value:sub(6, 7), 16) / 255,
          hex = value,
        }
      else
        palette[key] = nil
      end
    end
  end
  return changed
end
refreshPalette()

local function themeElement(element, role)
  if not element or not element.setRGB or element.boiiiScoreboardColor then
    return
  end
  element.boiiiScoreboardColor = true
  local original = element.setRGB
  local function choose(r, g, b)
    if type(r) == "string" and g == nil and b == nil then
      local sr, sg, sb = r:match("^%s*(%d+)%s+(%d+)%s+(%d+)%s*$")
      if not sr then
        return nil
      end
      r, g, b = tonumber(sr) / 255, tonumber(sg) / 255, tonumber(sb) / 255
    end
    if type(r) ~= "number" or type(g) ~= "number" or type(b) ~= "number" then
      return nil
    end
    if r > 0.65 and g > 0.12 and g < 0.72 and b < 0.28 and r > g * 1.35 then
      return palette.Accent
    end
    if role and palette[role] then
      return palette[role]
    end
    if r < 0.22 and g < 0.22 and b < 0.22 then
      return palette.Background
    end
    if g > r * 1.25 and b > r * 1.25 then
      return palette.Row
    end
  end
  element.setRGB = function(self, ...)
    local r, g, b = ...
    self.boiiiStockRGB = { n = select("#", ...), ... }
    local color = choose(r, g, b)
    if color then
      if type(r) == "string" then
        return original(
          self,
          string.format(
            "%d %d %d",
            math.floor(color[1] * 255 + 0.5),
            math.floor(color[2] * 255 + 0.5),
            math.floor(color[3] * 255 + 0.5)
          )
        )
      end
      return original(self, color[1], color[2], color[3], select(4, ...))
    end
    return original(self, ...)
  end
  if element.getRGB then
    local ok, r, g, b = pcall(element.getRGB, element)
    if ok and type(r) == "number" and type(g) == "number" and type(b) == "number" then
      element:setRGB(r, g, b)
    end
  elseif role and palette[role] then
    local c = palette[role]
    original(element, c[1], c[2], c[3])
  end
end

local function themeTree(root)
  if not root then
    return
  end
  themeElement(root)
  if root.getFirstChild then
    local child = root:getFirstChild()
    while child do
      themeTree(child)
      child = child:getNextSibling()
    end
  end
end

local function themeRow(row)
  for _, name in ipairs({ "Gamertag", "Rank", "RankText" }) do
    themeElement(row[name], "Text")
  end
  for _, name in ipairs({
    "Score",
    "Kills",
    "Deaths",
    "Downs",
    "Revives",
    "Headshots",
    "Ping",
    "ScoreColumn1",
    "ScoreColumn2",
    "ScoreColumn3",
    "ScoreColumn4",
    "ScoreColumn5",
  }) do
    themeElement(row[name], "Stats")
  end
  themeTree(row)
end

local newRow = CoD.ScoreboardRowWidget.new
CoD.ScoreboardRowWidget.boiiiNames = true
CoD.ScoreboardRowWidget.new = function(menu, controller)
  local row = newRow(menu, controller)
  themeRow(row)
  if not row.Gamertag then
    return row
  end

  local function getClientNum()
    local model = row:getModel(controller, "clientNum")
    local clientNum = model and Engine.GetModelValue(model)
    if clientNum and clientNum >= 0 then
      return clientNum
    end
  end

  -- Only intercept the scoreboard's Gamertag element. Stock row updates may
  -- run again after a model notification; never hook the global text setter.
  local setText = row.Gamertag.setText
  row.Gamertag.setText = function(element, value, ...)
    local clientNum = getClientNum()
    local custom = clientNum and getCustomBotText(controller, clientNum, value)
    return setText(element, custom or value, ...)
  end

  local function refresh()
    local clientNum = getClientNum()
    if clientNum then
      row.Gamertag:setText(GetClientNameAndClanTag(controller, clientNum))
    end
  end

  row:linkToElementModel(row, "clientNum", true, refresh)
  row:subscribeToModel(Engine.CreateModel(Engine.GetGlobalModel(), "boiiiNames.update"), refresh, false)
  return row
end

do
  pcall(require, "ui.uieditor.widgets.Scoreboard.CP.ScoreboardWidgetCP")
  if CoD.ScoreboardWidgetCP then
    local create = CoD.ScoreboardWidgetCP.new
    CoD.ScoreboardWidgetCP.new = function(menu, controller)
      local widget = create(menu, controller)
      themeTree(widget)
      local function repaint(element)
        local rgb = element.boiiiStockRGB
        if rgb then
          element:setRGB(unpack(rgb, 1, rgb.n))
        end
        if element.getFirstChild then
          local child = element:getFirstChild()
          while child do
            repaint(child)
            child = child:getNextSibling()
          end
        end
      end
      widget:addElement(LUI.UITimer.newElementTimer(100, false, function()
        if refreshPalette() then
          repaint(widget)
        end
      end))
      return widget
    end
  end
end
