-- name: Menu Test
-- description: what a mod adds to the pause menu, and its commands, which a PC's players type in the chat, on the console
-- (N64_AUTOPLAY_DO=modmenu, which presses them): each does what it should, and says so in these.

menuPresses, menuOn, menuLevel, menuSaid, menuLast = 0, 0, 3, 0, 0

djui_set_popup_disabled_override(true) -- (the game's own: what's said in the chat shows all the same, as on PC)

hook_mod_menu_text("One of each")
hook_mod_menu_button("Count", function(index)
    menuPresses = menuPresses + 1
    update_mod_menu_element_name(index, "Counted " .. menuPresses)
end)
hook_mod_menu_checkbox("A box", false, function(_, value) menuOn = value and 1 or 0 end)
hook_mod_menu_slider("A slider", 3, 0, 10, function(_, value) menuLevel = value end)

hook_chat_command("say", "- Says something, which shows as a popup", function(text)
    menuSaid = text == "" and 1 or 2
    djui_chat_message_create("Said by \\#ffff00\\a command\\#ffffff\\, in a line that's longer than a popup is wide")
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
