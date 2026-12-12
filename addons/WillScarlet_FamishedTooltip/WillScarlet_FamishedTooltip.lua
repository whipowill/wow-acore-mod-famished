-- Adds "Keeps you fed for about N minutes" to the tooltip of every food item, right under the green "Use:" text.
-- The minutes come from Data.lua (generated from the server's data).

local function AddLine(tooltip)
    if not tooltip or not tooltip.GetItem then return end
    local _, link = tooltip:GetItem()
    if not link then return end
    local id = tonumber(link:match("item:(%d+)"))
    local minutes = id and WSFT_MINUTES and WSFT_MINUTES[id]
    if not minutes then return end

    local text = "|cffffd100Keeps you fed for about " .. minutes .. (minutes == 1 and " minute" or " minutes") .. "|r"
    local name = tooltip:GetName()
    -- the green "Use:" line is a left-hand line of the tooltip. A line cannot be inserted in the middle, so the new text goes into the SAME
    -- line, under the original, in its own colour. Lines other addons add after it are not moved.
    for i = 2, tooltip:NumLines() do
        local left = _G[name .. "TextLeft" .. i]
        local old = left and left:GetText()
        if old and old:find(ITEM_SPELL_TRIGGER_ONUSE or "Use:", 1, true) and not old:find("Keeps you fed", 1, true) then
            left:SetText(old .. "\n" .. text)
            tooltip:Show()   -- grow the frame to fit
            return
        end
    end
    -- no "Use:" line found: add at the bottom
    tooltip:AddLine(text)
    tooltip:Show()
end

for _, name in ipairs({ "GameTooltip", "ItemRefTooltip", "ShoppingTooltip1", "ShoppingTooltip2" }) do
    local tooltip = _G[name]
    if tooltip and tooltip.HookScript then
        tooltip:HookScript("OnTooltipSetItem", AddLine)
    end
end
