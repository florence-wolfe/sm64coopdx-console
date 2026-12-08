/* The console build's version of src/pc/rom_assets.h. On PC, coopdx fills these arrays from the
 * player's ROM at startup; here they're filled at build time, from baserom.us.z64, so they're ordinary
 * initialized data in their level or actor segment, as in vanilla.
 *
 * Two passes per file (n64/Makefile): with ROM_ASSETS_SCAN each asset becomes a marker that
 * n64/tools/rom_assets.py reads from the preprocessed file and turns into a header of initializers
 * (ROM_ASSET_DATA_<rom address>_<segment offset>_<size>), which the real compile includes first. */
#pragma once
#include <PR/ultratypes.h>

#ifdef ROM_ASSETS_SCAN
#define ROM_ASSET_LOAD_VTX(_name, _pa, _ps, _sa, _ss) ROM_ASSET_MARKER_(VTX, _name, _pa, _ps, _sa, _ss)
#define ROM_ASSET_LOAD_TEXTURE(_name, _file, _pa, _ps, _sa, _ss) ROM_ASSET_MARKER_(TEXTURE, _name, _pa, _ps, _sa, _ss)
#define ROM_ASSET_LOAD_COLLISION(_name, _pa, _ps, _sa, _ss) ROM_ASSET_MARKER_(COLLISION, _name, _pa, _ps, _sa, _ss)
#define ROM_ASSET_LOAD_ANIM(_name, _pa, _ps, _sa, _ss) ROM_ASSET_MARKER_(ANIM, _name, _pa, _ps, _sa, _ss)
#define ROM_ASSET_LOAD_ANIM_2D(_name, _pa, _ps, _sa, _ss, _dim) ROM_ASSET_MARKER_(ANIM, _name, _pa, _ps, _sa, _ss)
#define ROM_ASSET_LOAD_DIALOG(_name, _pa, _ps, _sa, _ss) ROM_ASSET_MARKER_(DIALOG, _name, _pa, _ps, _sa, _ss)
#else
#define ROM_ASSET_DATA(_pa, _sa, _ss) ROM_ASSET_DATA_(_pa, _sa, _ss)
#define ROM_ASSET_DATA_(_pa, _sa, _ss) ROM_ASSET_DATA_##_pa##_##_sa##_##_ss

#define ROM_ASSET_LOAD_VTX(_name, _pa, _ps, _sa, _ss) \
    Vtx _name[(_ss) / 16] = ROM_ASSET_DATA(_pa, _sa, _ss)
#define ROM_ASSET_LOAD_TEXTURE(_name, _file, _pa, _ps, _sa, _ss) \
    ALIGNED8 Texture _name[_ss] = ROM_ASSET_DATA(_pa, _sa, _ss)
#define ROM_ASSET_LOAD_COLLISION(_name, _pa, _ps, _sa, _ss) \
    Collision _name[(_ss) / 2] = ROM_ASSET_DATA(_pa, _sa, _ss)
#define ROM_ASSET_LOAD_ANIM(_name, _pa, _ps, _sa, _ss) \
    static u16 _name[(_ss) / 2] = ROM_ASSET_DATA(_pa, _sa, _ss)
#define ROM_ASSET_LOAD_ANIM_2D(_name, _pa, _ps, _sa, _ss, _dim) \
    static u16 _name[(_ss) / (2 * _dim)][_dim] = ROM_ASSET_DATA(_pa, _sa, _ss)
/* The dialog's array is declared before this, without an initializer: this defines it. */
#define ROM_ASSET_LOAD_DIALOG(_name, _pa, _ps, _sa, _ss) \
    __typeof__(_name) _name = ROM_ASSET_DATA(_pa, _sa, _ss)
#endif
