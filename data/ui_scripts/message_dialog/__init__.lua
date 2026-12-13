local MAX_FRAME_HEIGHT = 560
local SCREEN_HEIGHT = 720
local SCREEN_TOP = 30
local SCREEN_BOTTOM = 670
local EDGE_SLACK = 6

local function findChild(element, id)
  if not element then
    return nil
  end
  if element.id == id then
    return element
  end
  local child = element:getFirstChild()
  while child do
    local found = findChild(child, id)
    if found then
      return found
    end
    child = child:getNextSibling()
  end
end

local function splitLines(text)
  local lines = {}
  for line in (text .. "\n"):gmatch("(.-)\n") do
    table.insert(lines, line)
  end
  return lines
end

local function textHeight(text)
  local _, height = text:getTextWidthAndHeight()
  return height or 0
end

local function shrinkText(text, maxHeight)
  if textHeight(text) <= maxHeight then
    return
  end
  local lines = splitLines(text:getText() or "")
  for keep = #lines - 1, 1, -1 do
    text:setText(
      table.concat(lines, "\n", 1, keep)
        .. "\n^7... "
        .. (#lines - keep)
        .. " more lines, the full error is in the console"
    )
    if textHeight(text) <= maxHeight then
      return
    end
  end
end

local function moveEdge(y, bottomAnchored, frameTop, frameBottom, topShift, bottomShift)
  local absolute = bottomAnchored and SCREEN_HEIGHT + y or y
  if absolute <= frameTop + EDGE_SLACK then
    return y + topShift
  end
  if absolute >= frameBottom - EDGE_SLACK then
    return y + bottomShift
  end
  return y
end

local function fitDialog(menu)
  local frame = findChild(menu, "frameWidget")
  local layout = findChild(menu, "systemOverlayLayoutForegroundVLayout0")
  local multiline = findChild(menu, "systemOverlay_Layout_ForegroundMultilineText")
  local options = findChild(menu, "options")
  local text = multiline and multiline:getFirstChild()
  if not (frame and layout and options and text and text.getText) then
    return
  end

  local _, frameTop, _, frameBottom = frame:getLocalRect()
  local _, layoutTop, _, layoutBottom = layout:getLocalRect()
  local multilineBottom = select(4, multiline:getLocalRect())
  local optionsBottom = select(4, options:getLocalRect())
  local reserved = optionsBottom - multilineBottom
  local frameHeight = frameBottom - frameTop
  local layoutHeight = layoutBottom - layoutTop
  if (text:getText() or "") == "" or reserved <= 0 or textHeight(text) <= 0 then
    return false
  end

  shrinkText(text, layoutHeight + (MAX_FRAME_HEIGHT - frameHeight) - reserved)

  local grow = math.max(0, textHeight(text) + reserved - layoutHeight)
  if grow == 0 then
    return true
  end
  local top = frameTop - math.floor(grow / 2)
  local bottom = frameBottom + math.ceil(grow / 2)
  if top < SCREEN_TOP then
    bottom = bottom + (SCREEN_TOP - top)
    top = SCREEN_TOP
  end
  if bottom > SCREEN_BOTTOM then
    top = math.max(SCREEN_TOP, top - (bottom - SCREEN_BOTTOM))
    bottom = SCREEN_BOTTOM
  end
  local topShift = top - frameTop
  local bottomShift = bottom - frameBottom

  local container = frame:getParent()
  local child = container and container:getFirstChild()
  while child do
    if child ~= frame then
      local anchorTop, anchorBottom = child:getLocalTopBottom()
      if anchorTop == anchorBottom then
        local _, childTop, _, childBottom = child:getLocalRect()
        local bottomAnchored = anchorTop == 1
        child:setTopBottom(
          not bottomAnchored,
          bottomAnchored,
          moveEdge(childTop, bottomAnchored, frameTop, frameBottom, topShift, bottomShift),
          moveEdge(childBottom, bottomAnchored, frameTop, frameBottom, topShift, bottomShift)
        )
      end
    end
    child = child:getNextSibling()
  end
  frame:setTopBottom(true, false, top, bottom)
  layout:setTopBottom(true, false, layoutTop, layoutBottom + (bottom - top - frameHeight))
  return true
end

local function fitNewDialogs()
  local found, host = false, nil
  for _, rootName in ipairs({ "UIRootFull", "UIRoot0" }) do
    local root = LUI.roots[rootName]
    local menu = root and root:getFirstChild()
    while menu do
      if menu.menuName == "MessageDialogBox" and not menu.messageDialogFitted then
        menu.messageDialogFitted = true
        local dialog = menu
        local attempts = 0
        local timer
        timer = LUI.UITimer.newElementTimer(50, false, function()
          attempts = attempts + 1
          local ok, done = pcall(fitDialog, dialog)
          if (ok and done) or attempts >= 20 then
            timer:close()
          end
        end)
        dialog:addElement(timer)
      end
      if menu.menuName == "MessageDialogBox" then
        found = true
      elseif menu.menuName then
        host = menu
      end
      menu = menu:getNextSibling()
    end
  end
  return found, host
end

function FitMessageDialogs()
  local found, host = fitNewDialogs()
  if found or not host then
    return
  end
  local tries = 0
  local timer
  timer = LUI.UITimer.newElementTimer(50, false, function()
    tries = tries + 1
    if fitNewDialogs() or tries >= 20 then
      timer:close()
    end
  end)
  host:addElement(timer)
end
