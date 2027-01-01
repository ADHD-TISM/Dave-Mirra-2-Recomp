#pragma once
#define BMX2_GAME_ABI 3u   /* raise when a struct or function shared with libgame.so changes (ee.h, iop.h, vu.c); 3: vu0_macro inline, vu0_macro_ref in the app */
/* The sizes of the structs libgame.so shares with the app, packed into one number: an app and a game file
 * built from different headers refuse each other even when nobody raised BMX2_GAME_ABI. Needs rt.h and iop.h. */
#define BMX2_GAME_LAYOUT ((unsigned)(sizeof(ee_state) * 31u + sizeof(iop_state) * 131u + sizeof(ee_func_entry) * 1009u \
                                   + sizeof(iop_func_entry) * 4001u + sizeof(iop_module) * 16001u))
const char *bmx2_game_load(const char *path);   /* NULL = loaded, else why not */
int bmx2_main(int argc, char **argv);           /* main.c */
