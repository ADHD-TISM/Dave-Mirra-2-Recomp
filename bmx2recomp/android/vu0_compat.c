/* Game files of ABI 2 import vu0_macro, which ABI 3 inlines (runtime/vu0_macro.h). Android binds every
 * import at dlopen, so without this an old libgame.so failed to load with "cannot locate symbol" before
 * game_host.c could say "this game file is version 2, the app needs 3". Not including ee.h on purpose:
 * there vu0_macro is a static inline of the same name. */
void vu0_macro_ref(unsigned w);
void vu0_macro(unsigned w) { vu0_macro_ref(w); }
