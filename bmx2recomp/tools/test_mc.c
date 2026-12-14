/* Tests runtime/mc.c: rewrites (mode 0x400), file times as mcman sets them, Flush/Close errors and the
 * second-writer refusal. Exit 0 = all passed. Run it from an EMPTY folder, never the game folder: it makes
 * its own memcard folder there, and refuses to start if one exists.
 *   clang -Iruntime tools/test_mc.c runtime/mc.c runtime/logpriv.c -o test_mc.exe
 * The game never calls SetFileInfo or Flush and never opens with 0x400 (NOTES.md), so only this test runs them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#define SEP "\\"
#else
#define make_dir(p) mkdir(p, 0777)
#define SEP "/"
#endif

typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
void mc_rpc(u32 fn, u8 *b);

/* what mc.c needs from the rest of the runtime: EE memory (one page, for SetFileInfo's date table) */
u8 *ee_page[1 << 20];
void ach_save_read(void) {}
void io_write32(u32 a, u32 v) { (void)a; (void)v; }
void io_write16(u32 a, u16 v) { (void)a; (void)v; }
void io_write8(u32 a, u8 v) { (void)a; (void)v; }
u8 io_read8(u32 a) { (void)a; return 0; }

static u8 page[4096];   /* EE 0x1000: created date at +0, modified date at +8 */
static int failed;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) failed++; }

static int ret(const u8 *b) { int r; memcpy(&r, b, 4); return r; }
static int mc_open(const char *path, u32 mode) {
    u8 b[1044] = { 0 }; memcpy(b + 8, &mode, 4); snprintf((char *)b + 20, 1000, "%s", path);
    mc_rpc(2, b); return ret(b);
}
static int mc_fd(u32 fn, int fd) { u8 b[48] = { 0 }; memcpy(b, &fd, 4); mc_rpc(fn, b); return ret(b); }
static int mc_close(int fd) { return mc_fd(3, fd); }
static int mc_flush(int fd) { return mc_fd(10, fd); }
static int mc_write(int fd, const char *s) {   /* head bytes only (<= 16): no EE memory needed */
    u8 b[48] = { 0 }; u32 n = (u32)strlen(s); memcpy(b, &fd, 4); memcpy(b + 20, &n, 4); memcpy(b + 32, s, n);
    mc_rpc(6, b); return ret(b);
}
static int mc_setinfo(const char *path, u32 flags) {
    u8 b[1044] = { 0 }; u32 info = 0x1000; memcpy(b + 8, &flags, 4); memcpy(b + 16, &info, 4);
    snprintf((char *)b + 20, 1000, "%s", path);
    mc_rpc(14, b); return ret(b);
}

static void host(const char *name, char *out) { snprintf(out, 256, "memcard" SEP "mc0" SEP "%s", name); }
static void put(const char *name, const char *text) {
    char p[256]; host(name, p); FILE *f = fopen(p, "wb"); if (f) { fputs(text, f); fclose(f); }
}
static int holds(const char *name, const char *text) {
    char p[256], t[64] = { 0 }; host(name, p); FILE *f = fopen(p, "rb");
    if (!f) return 0;
    size_t n = fread(t, 1, sizeof t - 1, f); fclose(f); t[n] = 0;
    return !strcmp(t, text);
}
static int stat_of(const char *name, struct stat *st) { char p[256]; host(name, p); return !stat(p, st); }
static int modified_2020(const char *name) {
    struct stat st; if (!stat_of(name, &st)) return 0;
    struct tm *g = localtime(&st.st_mtime); return g->tm_year + 1900 == 2020 && g->tm_mon == 0 && g->tm_mday == 2;
}
static int modified_now(const char *name) {
    struct stat st; if (!stat_of(name, &st)) return 0;
    double d = difftime(time(NULL), st.st_mtime); return d > -120 && d < 120;
}
#ifdef _WIN32
static int created_2019(const char *name) {   /* Windows only: Linux keeps no creation time to set */
    struct stat st; if (!stat_of(name, &st)) return 0;
    struct tm *g = localtime(&st.st_ctime); return g->tm_year + 1900 == 2019;
}
#endif

int main(void) {
    struct stat st;
    if (!stat("memcard", &st)) { printf("a memcard folder is here: run this test from an empty folder\n"); return 2; }
    make_dir("memcard"); make_dir("memcard" SEP "mc0");
    ee_page[1] = page;
    u16 y = 2019; page[4] = 1; page[5] = 1; memcpy(page + 6, &y, 2);                                     /* created 2019-01-01 */
    y = 2020; page[9] = 5; page[10] = 4; page[11] = 3; page[12] = 2; page[13] = 1; memcpy(page + 14, &y, 2);   /* modified 2020-01-02 03:04:05 */

    /* a rewrite keeps the old file until Close */
    put("SAVE.DAT", "OLD SAVE");
    int fd = mc_open("/SAVE.DAT", 0x402);
    check(fd >= 0 && mc_write(fd, "NEW") == 3, "0x402 open of an existing file, Write");
    check(holds("SAVE.DAT", "OLD SAVE"), "the old file is kept until Close");
    check(mc_close(fd) == 0 && holds("SAVE.DAT", "NEW") && stat("memcard" SEP "stage0.tmp", &st) != 0,
          "Close replaces it, and the stage file is gone");

    /* times with no fd open: set at once */
    put("B.DAT", "B");
    check(mc_setinfo("/B.DAT", 2) == 0 && modified_2020("B.DAT"), "SetFileInfo with no fd open sets the time");

    /* a second writer is refused; a reader beside it is not */
    put("D.DAT", "D");
    fd = mc_open("/D.DAT", 0x402);
    check(fd >= 0 && mc_open("/D.DAT", 2) == -5, "a second open for writing returns -5");
    int rd = mc_open("/D.DAT", 1);
    check(rd >= 0 && mc_close(rd) == 0, "a read-only open beside a writer is allowed");
    mc_close(fd);

    /* errors */
    fd = mc_open("/B.DAT", 1);
    mc_write(fd, "Z");   /* a Write on a read-only file fails and sets the stream error */
    check(mc_flush(fd) == -5, "Flush after a stream error returns -5");
    check(mc_close(fd) == -5, "Close after a stream error returns -5");
    fd = mc_open("/B.DAT", 2); mc_write(fd, "X");
    { int f = mc_flush(fd), c = mc_close(fd); check(f == 0 && c == 0, "mode 2 Write, Flush, Close return 0"); }

    /* mcman's time rule: created always kept; modified kept only if nothing was written since the last Flush */
    put("U.DAT", "U");
    fd = mc_open("/U.DAT", 2); mc_setinfo("/U.DAT", 3); mc_close(fd);
    check(modified_2020("U.DAT"), "no Write: Close keeps the set modified time");
#ifdef _WIN32
    check(created_2019("U.DAT"), "no Write: Close keeps the set created time");
#endif
    put("W.DAT", "W");
    fd = mc_open("/W.DAT", 2); mc_write(fd, "Q"); mc_setinfo("/W.DAT", 3); mc_close(fd);
    check(modified_now("W.DAT"), "Write, SetFileInfo, Close: modified is the Close time");
#ifdef _WIN32
    check(created_2019("W.DAT"), "Write, SetFileInfo, Close: created is kept");
#endif
    put("F.DAT", "F");
    fd = mc_open("/F.DAT", 2); mc_write(fd, "G"); mc_flush(fd); mc_setinfo("/F.DAT", 2); mc_close(fd);
    check(modified_2020("F.DAT"), "Write, Flush, SetFileInfo, Close: the set time is kept");
    put("H.DAT", "H");
    fd = mc_open("/H.DAT", 2); mc_write(fd, "I"); mc_setinfo("/H.DAT", 2); mc_flush(fd); mc_close(fd);
    check(modified_now("H.DAT"), "Write, SetFileInfo, Flush, Close: modified is the Flush time");
    put("S.DAT", "OLD");
    fd = mc_open("/S.DAT", 0x402); mc_write(fd, "NEW"); mc_setinfo("/S.DAT", 2); mc_close(fd);
    check(modified_now("S.DAT"), "rewrite: Write, SetFileInfo, Close: modified is the Close time");
    put("T.DAT", "OLD");
    fd = mc_open("/T.DAT", 0x402); mc_write(fd, "NEW"); mc_setinfo("/T.DAT", 2);   /* the old file now shows 2020 */
    mc_flush(fd);
    check(modified_now("T.DAT"), "rewrite: Flush after a Write stamps the old file before Close");
    mc_close(fd);

    printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
