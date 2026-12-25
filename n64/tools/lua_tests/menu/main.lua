-- name: Menu Test
-- description: what a mod adds to the pause menu, and its commands, which a PC's players type in the chat, on the console
-- (N64_AUTOPLAY_DO=modmenu, which presses them): each does what it should, and says so in these.

menuPresses, menuOn, menuLevel, menuNamed, menuSaid, menuLast = 0, 0, 3, 0, 0, 0
menuPicked, menuSet, menuUsages = 0, 0, 0

djui_set_popup_disabled_override(true) -- (the game's own: what's said in the chat shows all the same, as on PC)

hook_mod_menu_text("One of each")
hook_mod_menu_button("Count", function(index)
    menuPresses = menuPresses + 1
    update_mod_menu_element_name(index, "Counted " .. menuPresses)
end)
hook_mod_menu_checkbox("A box", false, function(_, value) menuOn = value and 1 or 0 end)
hook_mod_menu_slider("A slider", 3, 0, 10, function(_, value) menuLevel = value end)
hook_mod_menu_inputbox("A name", "ab", 4, function(_, value) menuNamed = value == "a2" and 1 or 2 end)

hook_chat_command("say", "- Says something, which shows as a popup", function(text)
    menuSaid = text == "" and 1 or 2
    djui_chat_message_create("Said by \\#ffff00\\a command\\#ffffff\\, in a line that's longer than a popup is wide")
    return true
end)
-- its words in its description, as coopdx's chat box completes them (but for the spaces, as Flood's)
hook_chat_command("pick", "\\#00ffff\\[ red | sky blue ]\\#dcdcdc\\ - Picks one", function(text)
    menuPicked = text == "red" and 1 or text == "sky blue" and 2 or 3
    return true
end)
-- and in its answers, with those before them
hook_chat_command("set", "- Sets one of two", function(text)
    menuUsages = menuUsages + 1
    local what, number = text:match("^(%S*) ?(.*)$")
    if what == "" then
        djui_chat_message_create("/set \\#00ffff\\[speed|depth]\\#dcdcdc\\ to set either")
    elseif tonumber(number) == nil then
        djui_chat_message_create("/set " .. what .. " \\#00ffff\\number")
    else
        menuSet = (what == "depth" and 1000 or 0) + math.floor(tonumber(number) * 10)
        menuUsages = menuUsages - 1
    end
    return true
end)
local talk = 0
hook_event(HOOK_UPDATE, function()
    if talk > 0 then
        djui_chat_message_create("Line " .. talk .. ", one every frame")
        talk = talk - 1
    end
end)
for i = 1, 5 do
    hook_chat_command("more" .. i, "[NUM] - One more, so that there's a second page of them, and says a lot", function()
        menuLast, talk = i, 90
        return true
    end)
end
