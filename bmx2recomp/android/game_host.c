/* Android: the game's translated code is not in the app. It is libgame.so, made on
 * the player's PC (android/build_game.sh), loaded here at run time. */
#include "rt.h"
#include "iop.h"
#include "game_host.h"
#include <dlfcn.h>
#include <string.h>

const ee_func_entry *ee_table; unsigned ee_table_count; u32 ee_entry;
const iop_module *modules[2];                 /* iop.c: ZCDDVD, ZAUDIO */
static void (*p_vu1_start)(u32), (*p_vu_init)(void), (*p_vu_micro_run)(int, u32), (*p_vu_stats)(void);
void vu1_start(u32 pc) { p_vu1_start(pc); }
void vu_init(void) { p_vu_init(); }
void vu_micro_run(int vu, u32 pc) { p_vu_micro_run(vu, pc); }
void vu_stats(void) { p_vu_stats(); }
u32 vu1_code_gen = 1;                         /* vif.c counts VU1 code changes; vu.c (in libgame.so) reads it */

const char *bmx2_game_load(const char *path) {
    static char err[512];
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { const char *e = dlerror(); snprintf(err, sizeof err, "%s", e ? e : "dlopen failed"); return err; }
#define SYM(var, name) do { *(void **)&(var) = dlsym(h, name); if (!(var)) { snprintf(err, sizeof err, "no %s in %s", name, path); return err; } } while (0)
    const unsigned *abi, *count; const u32 *entry;
    SYM(abi, "bmx2_game_abi");
    if (*abi != BMX2_GAME_ABI) { snprintf(err, sizeof err, "this game file is version %u, the app needs %u", *abi, BMX2_GAME_ABI); return err; }
    const unsigned *layout;
    SYM(layout, "bmx2_game_layout");
    if (*layout != BMX2_GAME_LAYOUT) { snprintf(err, sizeof err, "this game file was made from other source code than the app (layout %u, the app has %u): make it again with the matching PC setup", *layout, BMX2_GAME_LAYOUT); return err; }
    SYM(ee_table, "ee_table"); SYM(count, "ee_table_count"); SYM(entry, "ee_entry");
    SYM(modules[0], "iop_mod_zcddvd"); SYM(modules[1], "iop_mod_zaudio");
    SYM(p_vu1_start, "vu1_start"); SYM(p_vu_init, "vu_init"); SYM(p_vu_micro_run, "vu_micro_run"); SYM(p_vu_stats, "vu_stats");
#undef SYM
    /* dlsym also looks in the app's own library, which has wrappers of these names */
    if (p_vu1_start == vu1_start || p_vu_init == vu_init || p_vu_micro_run == vu_micro_run || p_vu_stats == vu_stats) {
        snprintf(err, sizeof err, "the game file %s has no VU code", path); return err;
    }
    ee_table_count = *count; ee_entry = *entry;
    return NULL;
}
