/* coopdx's player bubble (MODEL_BUBBLE_PLAYER: a player who dies while others play on, src/game/mario.c) is
 * vanilla's water bomb, whose model is in actor group 3 (segment 5), which few levels load: in the others its
 * display lists were another group's data, which the RSP passed to the RDP as its commands, and the RDP hung
 * (Rainbow Ride, three players, one fallen). The console's is this copy, in Mario's group (actors/group0.c),
 * which every level loads, drawn with n64/bubble_player_geo.inc.c's layout. */
#define water_bubble_seg5_lights_0500FE68 bubble_player_lights
#define water_bubble_seg5_texture_0500FE80 bubble_player_texture
#define water_bubble_seg5_vertex_05010680 bubble_player_vertex_0
#define water_bubble_seg5_vertex_05010780 bubble_player_vertex_1
#define water_bubble_seg5_vertex_05010870 bubble_player_vertex_2
#define water_bubble_seg5_vertex_05010950 bubble_player_vertex_3
#define water_bubble_seg5_vertex_05010A50 bubble_player_vertex_4
#define water_bubble_seg5_vertex_05010B50 bubble_player_vertex_5
#define water_bubble_seg5_vertex_05010C50 bubble_player_vertex_6
#define water_bubble_seg5_dl_05010D30 bubble_player_sphere_dl
#define water_bubble_seg5_dl_05011000 bubble_player_dl
#include "actors/water_bubble/model.inc.c"
#undef water_bubble_seg5_lights_0500FE68
#undef water_bubble_seg5_texture_0500FE80
#undef water_bubble_seg5_vertex_05010680
#undef water_bubble_seg5_vertex_05010780
#undef water_bubble_seg5_vertex_05010870
#undef water_bubble_seg5_vertex_05010950
#undef water_bubble_seg5_vertex_05010A50
#undef water_bubble_seg5_vertex_05010B50
#undef water_bubble_seg5_vertex_05010C50
#undef water_bubble_seg5_dl_05010D30
#undef water_bubble_seg5_dl_05011000
