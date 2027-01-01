if not CoD.isPC or not CoD.PCUtil then
  return
end

local setting = "boiii_muteWhenUnfocused"

local function addMuteOption(controller, list)
  local sourceName = list.customDataSourceHelper
  local rows = sourceName and list[sourceName]
  if not rows then
    return
  end

  local ownsMasterVolume = false
  for _, row in ipairs(rows) do
    local model = row.model and Engine.GetModel(row.model, "profileVarName")
    local name = model and Engine.GetModelValue(model)
    if name == setting then
      return
    end
    ownsMasterVolume = ownsMasterVolume or name == "snd_menu_master"
  end
  if not ownsMasterVolume then
    return
  end

  local data = {
    label = "Mute When Unfocused",
    description = "Mute game audio while another application has focus.",
    profileVarName = setting,
    profileType = "function",
    getFunction = function()
      return Engine.DvarInt(nil, setting)
    end,
    setFunction = function(_, value)
      Engine.SetDvar(setting, (value == true or tonumber(value) == 1) and 1 or 0)
    end,
    widgetType = "checkbox",
  }
  local root = Engine.CreateModel(Engine.GetModelForController(controller), sourceName)
  local index = #rows + 1
  local previous = Engine.GetModel(root, index)
  if previous then
    Engine.UnsubscribeAndFreeModel(previous)
  end
  local model = Engine.CreateModel(root, index)
  for name, value in pairs(data) do
    Engine.SetModelValue(Engine.CreateModel(model, name), value)
  end
  rows[index] = { model = model, properties = CoD.PCUtil.OptionsGenericCheckboxProperties }
end

local function wrap(source)
  if type(source) ~= "table" or source.boiiiMuteWhenUnfocused then
    return
  end
  local prepare = source.prepare
  local getWidget = source.getWidgetTypeForItem
  if type(prepare) ~= "function" or type(getWidget) ~= "function" then
    return
  end
  source.boiiiMuteWhenUnfocused = true
  source.prepare = function(controller, list, ...)
    prepare(controller, list, ...)
    addMuteOption(controller, list)
  end
  source.getWidgetTypeForItem = function(list, model, ...)
    local profile = model and Engine.GetModel(model, "profileVarName")
    if profile and Engine.GetModelValue(profile) == setting then
      return CoD.StartMenu_Options_CheckBoxOption
    end
    return getWidget(list, model, ...)
  end
end

for _, source in pairs(DataSources) do
  wrap(source)
end

if not DataSourceHelpers.boiiiMuteWhenUnfocused then
  DataSourceHelpers.boiiiMuteWhenUnfocused = true
  local listSetup = DataSourceHelpers.ListSetup
  DataSourceHelpers.ListSetup = function(...)
    local source = listSetup(...)
    wrap(source)
    return source
  end
end
