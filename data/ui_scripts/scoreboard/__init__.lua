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

local newRow = CoD.ScoreboardRowWidget.new
CoD.ScoreboardRowWidget.boiiiNames = true
CoD.ScoreboardRowWidget.new = function(menu, controller)
  local row = newRow(menu, controller)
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
