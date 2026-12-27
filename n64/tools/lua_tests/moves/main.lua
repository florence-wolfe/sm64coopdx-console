-- name: [CS] Moves Test
-- description: characters' own moves on the console (N64_AUTOPLAY_DO=movestest, and moveslink, consoles linked, with moves2's), as
-- Character Select's mods give them: a hopper with
-- a move, animations, eyes, hands and a health meter of its own, whose model's Lua picks what it's drawn as; one with none; and
-- Luigi, given some too. What's counted here n64/src/autoplay.c's movestest_steps looks at.
if not _G.charSelectExists then return end

local cs = _G.charSelect
local E_MODEL_HOPPER, E_MODEL_PLAIN = smlua_model_util_get_id("test_hopper_geo"), smlua_model_util_get_id("test_plain_geo")
local CT_HOPPER = cs.character_add("Test Hopper", { "It hops." }, "the console", { r = 0, g = 120, b = 255 }, E_MODEL_HOPPER, CT_TOAD, "H")
local CT_PLAIN = cs.character_add("Test Plain", { "It doesn't." }, "the console", { r = 160, g = 160, b = 160 }, E_MODEL_PLAIN, CT_MARIO, "P")

hopperUpdates, hopperOthers, hopperHops, hopperHopping, hopperMeter, hopperChanges = 0, 0, 0, 0, 0, 0
hopperShapes, hopperFaces, hopperTurns, hopperShape, luigiUpdates, luigiMeter = 0, 0, 0, 0, 0, 0
hopperRemote, hopperRings = 0, 0

-- its move, in the jump's place
local ACT_TEST_HOP = allocate_mario_action(ACT_GROUP_AIRBORNE | ACT_FLAG_AIR | ACT_FLAG_ALLOW_VERTICAL_WIND_ACTION)
local E_MODEL_RING = smlua_model_util_get_id("test_ring_geo")
local function ring_init(o)
    o.oFlags = OBJ_FLAG_UPDATE_GFX_POS_AND_ANGLE
    network_init_object(o, true, nil)
end
local function ring_loop(o)
    if o.oTimer == 1 then hopperRings = hopperRings + 1 end
    o.oPosY = o.oPosY + 2
    if o.oTimer > 90 then obj_mark_for_deletion(o) end
end
local id_bhvTestRing = hook_behavior(nil, OBJ_LIST_DEFAULT, true, ring_init, ring_loop, "bhvTestRing")
hopperAction, hopperBehavior, hopperModel = ACT_TEST_HOP, id_bhvTestRing, E_MODEL_RING -- (the same on every console)
local function act_test_hop(m)
    hopperHopping = hopperHopping + 1
    if m.actionTimer == 0 then
        m.vel.y = 60
        if m.playerIndex == 0 then spawn_sync_object(id_bhvTestRing, E_MODEL_RING, m.pos.x, m.pos.y, m.pos.z, nil) end
    end
    m.actionTimer = m.actionTimer + 1
    common_air_action_step(m, ACT_JUMP_LAND, CHAR_ANIM_SINGLE_JUMP, 0)
end
hook_mario_action(ACT_TEST_HOP, act_test_hop)

-- what it sets as it's loaded for what it draws is as it set it, though the game may draw its frames meanwhile (movesapart)
hopperDraws = 0
djui_hud_set_font(FONT_TINY)
local wide = djui_hud_measure_text("AB")
for _ = 1, 6 do
    if djui_hud_get_font() == FONT_TINY and djui_hud_measure_text("AB") == wide then hopperDraws = hopperDraws + 1 end
end

local function hopper_update(m)
    hopperUpdates = hopperUpdates + 1
    hopperOptions = hopper_options()
    if cs.character_get_current_number(m.playerIndex) ~= CT_HOPPER then hopperOthers = hopperOthers + 1 end
    if m.playerIndex ~= 0 then hopperRemote = hopperRemote + 1 end
    hopperShape = ({ 0, 1, 2, 5 })[hopperUpdates // 20 % 4 + 1] -- (past the last: the third again)
    -- another model for a while, as a character that changes its armor has
    if hopperUpdates == 300 then cs.character_edit(CT_HOPPER, nil, nil, nil, nil, E_MODEL_PLAIN) end
    if hopperUpdates == 340 then cs.character_edit(CT_HOPPER, nil, nil, nil, nil, E_MODEL_HOPPER) end
end
local function hopper_before_set_action(m, action)
    if action == ACT_JUMP then
        hopperHops = hopperHops + 1
        return ACT_TEST_HOP
    end
end
cs.character_hook_moveset(CT_HOPPER, HOOK_MARIO_UPDATE, hopper_update)
cs.character_hook_moveset(CT_HOPPER, HOOK_BEFORE_SET_MARIO_ACTION, hopper_before_set_action)
cs.character_hook_moveset(CT_LUIGI, HOOK_MARIO_UPDATE, function()
    luigiUpdates = luigiUpdates + 1
    local meter = cs.character_get_health_meter()
    luigiMeter = meter.label.left.height + meter.pie[8].width + get_texture_info("char_select_custom_meter_pie1").width
end)
cs.character_add_health_meter(CT_LUIGI, { label = {}, pie = {} }) -- (what one leaves out is Character Select's own: most leave out the pie)

-- its animations: Mario's 20 parts as he was modeled, 189 up, each number's index its frames and its place in the values
local values, index = { 0, 189 }, {}
for i = 1, 126 do index[i] = i % 2 end
index[4] = 1
smlua_anim_util_register_animation("test_hopper_still", 0, 189, 0, 0, 2, values, index)
smlua_anim_util_register_animation("test_hopper_runs", 0, 189, 0, 0, 2, values, index)
local still = {}
for _, id in ipairs({ CHAR_ANIM_IDLE_HEAD_LEFT, CHAR_ANIM_IDLE_HEAD_RIGHT, CHAR_ANIM_IDLE_HEAD_CENTER, CHAR_ANIM_FIRST_PERSON }) do still[id] = "test_hopper_still" end
still[CHAR_ANIM_RUNNING] = function(m, frame) return frame >= 0 and m.playerIndex >= 0 and "test_hopper_runs" end
cs.character_add_animations(E_MODEL_HOPPER, still, { [CHAR_ANIM_FIRST_PERSON] = MARIO_EYES_DEAD, [CHAR_ANIM_IDLE_HEAD_LEFT] = MARIO_EYES_DEAD,
    [CHAR_ANIM_IDLE_HEAD_CENTER] = MARIO_EYES_DEAD, [CHAR_ANIM_IDLE_HEAD_RIGHT] = MARIO_EYES_DEAD }, { [CHAR_ANIM_RUNNING] = MARIO_HAND_PEACE_SIGN })

cs.character_add_health_meter(CT_HOPPER, function(localIndex, health, _, _, _, _, x, y, width, height)
    hopperMeter = hopperMeter + 1
    djui_hud_set_font(FONT_HUD)
    djui_hud_print_text(tostring(health >> 8), x + width / 4, y + height / 4, 1)
end)
cs.hook_on_character_change(function() hopperChanges = hopperChanges + 1 end)

-- its settings, in its mod's menu: one of three, kept; and one that can't be changed
local OPTION_HOPS = cs.add_option("Hops", 0, 2, { "Low", "High", "Highest" }, { "How high", "it hops." })
local OPTION_LOCKED = cs.add_option("Hosts", 1, nil, nil, { "Only a host's." }, false)
cs.get_option(OPTION_LOCKED).lock = function() return "Host Only" end
function hopper_options() return cs.get_options_status(OPTION_HOPS) * 10 + cs.get_options_status(OPTION_LOCKED) end
hopperOptions = hopper_options()

function test_hopper_shape(node)
    hopperShapes = hopperShapes + 1
    cast_graph_node(node).selectedCase = hopperShape
end
function test_hopper_face(node)
    hopperFaces = hopperFaces + 1
    cast_graph_node(node).selectedCase = geo_get_mario_state().health < 0x700 and 1 or 0
end
function test_hopper_turn(node)
    hopperTurns = hopperTurns + 1
    local turned = cast_graph_node(node.next)
    vec3s_set(turned.rotation, 0, get_global_timer() * 0x400 % 0x10000 - 0x8000, 0)
end
