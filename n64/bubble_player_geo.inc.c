/* coopdx's player bubble's layout: the water bomb's (actors/water_bubble/geo.inc.c), with the copy of its
 * model in Mario's group, which every level loads (n64/bubble_player_model.inc.c). */
const GeoLayout bubble_player_geo[] = {
   GEO_CULLING_RADIUS(150),
   GEO_OPEN_NODE(),
      GEO_OPEN_NODE(),
         GEO_DISPLAY_LIST(LAYER_TRANSPARENT, bubble_player_dl),
      GEO_CLOSE_NODE(),
   GEO_CLOSE_NODE(),
   GEO_END(),
};
