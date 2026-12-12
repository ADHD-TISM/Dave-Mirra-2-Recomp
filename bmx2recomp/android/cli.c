/* Command-line start (adb shell): bmx2 <libgame.so> <the PC game's arguments> */
#include "game_host.h"
#include <stdio.h>
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "bmx2 <libgame.so> [arguments]\n"); return 2; }
    const char *e = bmx2_game_load(argv[1]);
    if (e) { fprintf(stderr, "cannot load %s: %s\n", argv[1], e); return 8; }
    fprintf(stderr, "game code loaded from %s\n", argv[1]);
    return bmx2_main(argc - 1, argv + 1);
}
