/* Memory card: the IOP side of MCSERV (sid 0x80000400), high-level, over a
 * folder of host files. The game's own EE libmc (SCE 2200, old v1 protocol)
 * runs unchanged; MCMAN/MCSERV/SIO2MAN are not run.
 *
 * Card 1 (port 0) is memcard\mc0\ in the current folder (the disc folder for
 * build\bmx2.exe, game\ for the launcher's build): every card directory and
 * file is a host directory and file of the same name. Port 1 reads as empty.
 *
 * Request layouts, from the game's libmc (0x1e5cd0..0x1e7338):
 *   path calls (1044 bytes): [0] port [4] slot [8] flags/mode [12] max entries
 *     [16] EE pointer (GetDir table, SetFileInfo info) [20..] path
 *   handle calls (48 bytes): [0] fd [12] size [16] seek offset [20] origin /
 *     write head count [24] EE buffer [28] EE result area [32..47] write head
 *   GetInfo (48): [4] port [8] slot [12] want format [16] want free [20] want
 *     type [28] EE result area: +0 type, +4 free clusters, +0x90 format
 *   Read's result area: +0 head count +4 tail count (both 0 here: the data is
 *     written straight into the EE buffer)
 * Return value: 4 bytes at the start of the reply.
 * fn: 1 GetInfo 2 Open 3 Close 4 Seek 5 Read 6 Write 10 Flush 12 ChDir
 *     13 GetDir 14 SetFileInfo 15 Delete 16 Format 17 Unformat, 254 version. */
#include "rt.h"
#include "plat.h"
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <dirent.h>
#include <sys/time.h>
#endif
#include <ctype.h>
#include <sys/stat.h>
#include <time.h>

#define MC_ROOT "memcard"
#define MC_CURDIR_BUF 0x00301d40u       /* the game's libmc copies ChDir's old directory from here */
enum { OK = 0, CHANGED = -1, NOFORMAT = -2, FULL = -3, NOENTRY = -4, DENIED = -5, NOTEMPTY = -6, UPLIMIT = -7 };

int g_log_mc;
static FILE *fds[32];
static u8 fd_is_save[32];   /* the fd is BMX2SAVE.DAT: reading it tells achievements.c */
/* An existing file opened to be rewritten (mode 0x400) is written to a staging
 * file beside the card folder (memcard\stageN.tmp, outside mc0: GetDir never
 * lists it) and replaces the old file at Close, only once every byte is on
 * disk. A full disk then fails that save and keeps the previous one. */
static char fd_path[32][2048];    /* host path of a writable fd; "" = opened to read only */
static u8 fd_staged[32];          /* fd_path is replaced by memcard\stageN.tmp at Close */
/* SetFileInfo times for a file open for writing: the last buffered write at
 * Close (or the replace of a staged file) would overwrite them, so they are
 * kept here and set on the file after Close. As mcman does: the created time
 * always; the modified time only if the fd wrote nothing, else the Close time */
static u8 fd_times[32][16], fd_tflags[32];   /* 16 date bytes; flags 1 created, 2 modified */
static u8 fd_written[32];                    /* a Write put at least 1 byte */

#ifdef _WIN32
#define SAME_PATH(x, y) (!_stricmp(x, y))   /* NTFS ignores case */
#else
#define SAME_PATH(x, y) (!strcmp(x, y))
#endif

static void stage_path(int k, char *out, size_t n) { snprintf(out, n, MC_ROOT PATH_SEP "stage%d.tmp", k); }
static void set_times(const char *hp, const u8 *dt, int create, int modify);

/* 8 date bytes (0, sec, min, hour, day, month, year16) for the local time now, as put_dt writes */
static void now_dt(u8 *d) {
    time_t t = time(NULL); struct tm *g = localtime(&t);
    u16 y = (u16)(g->tm_year + 1900);
    d[0] = 0; d[1] = (u8)g->tm_sec; d[2] = (u8)g->tm_min; d[3] = (u8)g->tm_hour; d[4] = (u8)g->tm_mday; d[5] = (u8)(g->tm_mon + 1);
    memcpy(d + 6, &y, 2);
}

/* close fd k; a staged file replaces its target. 0, or DENIED when the data did not reach the disk */
static int mc_close(int k) {
    FILE *f = fds[k]; fds[k] = 0;
    char final[2048]; memcpy(final, fd_path[k], sizeof final); fd_path[k][0] = 0;
    int staged = fd_staged[k]; fd_staged[k] = 0;
    int tf = fd_tflags[k]; fd_tflags[k] = 0;
    if ((tf & 2) && fd_written[k]) now_dt(fd_times[k] + 8);   /* written: mcman stamps the Close time */
    fd_written[k] = 0;
    int ok = fflush(f) == 0 && !ferror(f);   /* ferror: an earlier stream error (Write, Read or Flush) */
    if (!staged) {
        ok = fclose(f) == 0 && ok;
        if (ok && tf && final[0]) set_times(final, fd_times[k], tf & 1, tf & 2);
        return ok ? OK : DENIED;
    }
    char tmp[64]; stage_path(k, tmp, sizeof tmp);
#ifdef _WIN32
    if (ok) ok = FlushFileBuffers((HANDLE)_get_osfhandle(_fileno(f))) != 0;
    ok = fclose(f) == 0 && ok;
    if (ok) ok = MoveFileExA(tmp, final, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (ok) ok = fsync(fileno(f)) == 0;
    ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(tmp, final) == 0;
#endif
    if (!ok) { remove(tmp); LOG("mc: could not write %s (disk full?): the old file is kept\n", log_name(final)); }
    else if (tf) set_times(final, fd_times[k], tf & 1, tf & 2);
    return ok ? OK : DENIED;
}
static char cwd[2][1024] = { "/", "/" };
static int seen[2];

static inline u32 rd(const u8 *b, u32 o) { u32 v; memcpy(&v, b + o, 4); return v; }
static inline void wr(u8 *b, u32 o, u32 v) { memcpy(b + o, &v, 4); }

/* card path (absolute or relative to the card's current directory) -> host path */
static void host_path(int port, const char *p, char *out, size_t n) {
    char full[2048];
    if (p[0] == '/' || p[0] == '\\') snprintf(full, sizeof full, "%s", p);
    else snprintf(full, sizeof full, "%s/%s", cwd[port & 1], p);
    /* resolve . and .. */
    char parts[64][64]; int np = 0;
    for (char *s = full; *s; ) {
        while (*s == '/' || *s == '\\') s++;
        if (!*s) break;
        char *e = s; while (*e && *e != '/' && *e != '\\') e++;
        size_t l = (size_t)(e - s);
        if (l == 1 && s[0] == '.') {}
        else if (l == 2 && s[0] == '.' && s[1] == '.') { if (np) np--; }
        else if (np < 64) { if (l > 63) l = 63; memcpy(parts[np], s, l); parts[np][l] = 0; np++; }
        s = e;
    }
    int k = snprintf(out, n, MC_ROOT PATH_SEP "mc%d", port & 1);
    for (int i = 0; i < np && k >= 0 && (size_t)k < n; i++) k += snprintf(out + k, n - k, PATH_SEP "%s", parts[i]);   /* stop once truncated */
}

static void ensure_root(int port) {
    char p[64]; _mkdir(MC_ROOT); snprintf(p, sizeof p, MC_ROOT PATH_SEP "mc%d", port & 1); _mkdir(p);
}

/* a host folder's entries (names; "." and ".." included as the system gives them) */
#ifdef _WIN32
typedef struct { intptr_t h; struct _finddata64i32_t f; int first; } dir_it;
static int dir_open(dir_it *d, const char *hd) {
    char q[2100]; snprintf(q, sizeof q, "%s\\*", hd);
    d->h = _findfirst64i32(q, &d->f); d->first = 1;
    return d->h != -1;
}
static const char *dir_next(dir_it *d) {
    if (d->first) { d->first = 0; return d->f.name; }
    return _findnext64i32(d->h, &d->f) == 0 ? d->f.name : NULL;
}
static void dir_close(dir_it *d) { _findclose(d->h); }
#else
typedef struct { DIR *d; } dir_it;
static int dir_open(dir_it *d, const char *hd) { d->d = opendir(hd); return d->d != NULL; }
static const char *dir_next(dir_it *d) { struct dirent *e = readdir(d->d); return e ? e->d_name : NULL; }
static void dir_close(dir_it *d) { closedir(d->d); }
#endif

static int wild(const char *pat, const char *s) {
    if (!*pat) return !*s;
    if (*pat == '*') return wild(pat + 1, s) || (*s && wild(pat, s + 1));
    if (*s && (*pat == '?' || toupper((u8)*pat) == toupper((u8)*s))) return wild(pat + 1, s + 1);
    return 0;
}

/* one 64-byte sceMcTblGetDir entry into EE memory */
static void put_dt(u32 a, time_t t) {
    struct tm *g = localtime(&t);
    u8 d[8] = { 0, (u8)g->tm_sec, (u8)g->tm_min, (u8)g->tm_hour, (u8)g->tm_mday, (u8)(g->tm_mon + 1), 0, 0 };
    u16 y = (u16)(g->tm_year + 1900); memcpy(d + 6, &y, 2);
    for (int i = 0; i < 8; i++) mw8(a + i, d[i]);
}
static void put_entry(u32 a, const char *name, const struct _stat64 *st, int dir) {
    for (int i = 0; i < 64; i++) mw8(a + i, 0);
    put_dt(a, st ? st->st_ctime : time(NULL));
    put_dt(a + 8, st ? st->st_mtime : time(NULL));
    mw32(a + 16, dir ? 0 : (u32)(st ? st->st_size : 0));
    mw16(a + 20, dir ? 0x8427 : 0x8497);          /* exists | readable/writable/executable | dir or file */
    for (int i = 0; i < 31 && name[i]; i++) mw8(a + 32 + i, (u8)name[i]);
}

static int get_dir(int port, const char *path, int maxent, u32 table) {
    char dirpart[1024], pat[256];
    const char *sl = strrchr(path, '/');
    if (sl) { size_t l = (size_t)(sl - path); memcpy(dirpart, path, l); dirpart[l] = 0; if (!l) strcpy(dirpart, "/"); snprintf(pat, sizeof pat, "%s", sl + 1); }
    else { strcpy(dirpart, cwd[port & 1]); snprintf(pat, sizeof pat, "%s", path); }
    char hd[2048]; host_path(port, dirpart, hd, sizeof hd);
    int n = 0, root = !strcmp(dirpart, "/") || !dirpart[0];
    if (!strpbrk(pat, "*?")) {                    /* a name: the entry itself */
        char hp[2048]; struct _stat64 st;
        snprintf(hp, sizeof hp, "%s" PATH_SEP "%s", hd, pat);
        if (_stat64(hp, &st)) return 0;
        if (maxent > 0) put_entry(table, pat, &st, (st.st_mode & _S_IFDIR) != 0);
        return 1;
    }
    if (!root && maxent > n && wild(pat, ".")) put_entry(table + 64 * n++, ".", NULL, 1);
    if (!root && maxent > n && wild(pat, "..")) put_entry(table + 64 * n++, "..", NULL, 1);
    dir_it d; const char *name;
    if (!dir_open(&d, hd)) return n;
    while ((name = dir_next(&d))) {
        if (!strcmp(name, ".") || !strcmp(name, "..") || !wild(pat, name)) continue;
        if (n >= maxent) break;
        char hp[2048]; struct _stat64 st; snprintf(hp, sizeof hp, "%s" PATH_SEP "%s", hd, name);
        if (_stat64(hp, &st)) continue;
        put_entry(table + 64 * n++, name, &st, (st.st_mode & _S_IFDIR) != 0);
    }
    dir_close(&d);
    return n;
}

/* free 1 KB clusters as on a formatted 8 MB card: 8000 when empty, less each
 * file's clusters and each directory's entry clusters (512-byte entries) */
#define MC_CLUSTERS 8000
static int used_clusters(const char *hd, int root) {
    dir_it d; const char *name;
    int n = 0, used = 0;
    if (dir_open(&d, hd)) {
        while ((name = dir_next(&d))) {
            if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
            n++;
            char sub[2100]; struct _stat64 st; snprintf(sub, sizeof sub, "%s" PATH_SEP "%s", hd, name);
            if (_stat64(sub, &st)) continue;
            if (st.st_mode & _S_IFDIR) used += used_clusters(sub, 0);
            else used += (int)((st.st_size + 1023) / 1024);
        }
        dir_close(&d);
    }
    used += (n + 2 + 1) / 2;                      /* this directory's entries, with . and .. */
    if (root) used -= 1;                          /* the empty root's cluster is part of the 8000 */
    return used;
}
static int free_clusters(int port) {
    char hd[64]; snprintf(hd, sizeof hd, MC_ROOT PATH_SEP "mc%d", port & 1);
    int f = MC_CLUSTERS - used_clusters(hd, 1);
    return f < 0 ? 0 : f;
}

/* a 64-byte table entry's date (8 bytes: 0, sec, min, hour, day, month, year16) -> FILETIME */
/* dt: the entry's 16 date bytes (created, then modified), copied out of EE memory */
#ifndef _WIN32
/* Linux: no creation time to set; the modified time from the local date (as put_dt writes) */
static int get_dt(const u8 *d, time_t *t) {
    u16 y; memcpy(&y, d + 6, 2);
    if (!y || !d[5] || !d[4]) return 0;
    struct tm tm = { 0 };
    tm.tm_year = y - 1900; tm.tm_mon = d[5] - 1; tm.tm_mday = d[4]; tm.tm_hour = d[3]; tm.tm_min = d[2]; tm.tm_sec = d[1];
    tm.tm_isdst = -1;
    *t = mktime(&tm);
    return *t != (time_t)-1;
}
static void set_times(const char *hp, const u8 *dt, int create, int modify) {
    (void)create; time_t m;
    if (!modify || !get_dt(dt + 8, &m)) return;
    struct timeval tv[2] = { { m, 0 }, { m, 0 } };
    utimes(hp, tv);
}
#else
static int get_dt(const u8 *d, FILETIME *ft) {
    SYSTEMTIME t = { 0 }; u16 y; memcpy(&y, d + 6, 2);
    t.wYear = y; t.wMonth = d[5]; t.wDay = d[4]; t.wHour = d[3]; t.wMinute = d[2]; t.wSecond = d[1];
    if (!t.wYear || !t.wMonth || !t.wDay) return 0;
    FILETIME local; if (!SystemTimeToFileTime(&t, &local)) return 0;
    return LocalFileTimeToFileTime(&local, ft);   /* put_dt writes local time */
}
static void set_times(const char *hp, const u8 *dt, int create, int modify) {
    FILETIME c, m; int hc = create && get_dt(dt, &c), hm = modify && get_dt(dt + 8, &m);
    if (!hc && !hm) return;
    HANDLE h = CreateFileA(hp, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFileTime(h, hc ? &c : NULL, NULL, hm ? &m : NULL);
    CloseHandle(h);
}
#endif

static int mc_open(int port, const char *path, u32 mode) {
    if (port & 1) return NOENTRY;
    char hp[2048]; host_path(port, path, hp, sizeof hp);
    if (mode & 0x40) {                            /* sceMcFileCreateDir */
        struct _stat64 st;
        if (!_stat64(hp, &st)) return NOENTRY;    /* already there: -4, as mcman answers */
        return _mkdir(hp) ? DENIED : OK;
    }
    int k; for (k = 0; k < 32 && fds[k]; k++) {}
    if (k == 32) return UPLIMIT;
    struct _stat64 st; int exists = !_stat64(hp, &st);
    if (exists && (st.st_mode & _S_IFDIR)) return DENIED;
    const char *m;
    if (!exists && !(mode & 0x200)) return NOENTRY;
    if ((mode & 3) != 1)                          /* mcman refuses a second writable open of a file */
        for (int j = 0; j < 32; j++) if (fds[j] && fd_path[j][0] && SAME_PATH(fd_path[j], hp)) return DENIED;
    if ((mode & 3) == 1) m = "rb";
    else if (mode & 0x400 || !exists) m = (mode & 3) == 3 ? "w+b" : "wb";
    else m = "r+b";
    int stage = exists && (mode & 3) != 1 && (mode & 0x400);   /* rewrite: keep the old file until Close */
    char tmp[64]; if (stage) stage_path(k, tmp, sizeof tmp);
    FILE *f = fopen(stage ? tmp : hp, m);
    if (!f) return exists ? DENIED : NOENTRY;
    fds[k] = f;
    snprintf(fd_path[k], sizeof fd_path[k], "%s", (mode & 3) != 1 ? hp : "");
    fd_staged[k] = (u8)stage; fd_tflags[k] = 0; fd_written[k] = 0;
    fd_is_save[k] = (mode & 3) == 1 && strstr(path, "BMX2SAVE.DAT") != NULL;   /* opened to read only */
    return k;
}

static void log_call(u32 fn, const u8 *b, int r) {
    if (!g_log_mc) return;
    if (fn == 2 || (fn >= 12 && fn <= 15)) LOG("mc: fn %u port %u mode %x '%s' -> %d\n", fn, rd(b, 0), rd(b, 8), (const char *)b + 20, r);
    else LOG("mc: fn %u %08x %08x %08x %08x -> %d\n", fn, rd(b, 0), rd(b, 12), rd(b, 16), rd(b, 20), r);
}

void mc_rpc(u32 fn, u8 *b) {
    int r = 0;
    switch (fn) {
    case 254: wr(b, 0, 0); wr(b, 4, 0x20a); wr(b, 8, 0x20e); return;           /* versions: mcserv 2.10, mcman 2.14 */
    case 1: {                                                                  /* GetInfo */
        int port = (int)rd(b, 4) & 1; u32 res = rd(b, 28);
        if (port == 0) {
            ensure_root(0);
            if (rd(b, 20)) mw32(res, 2);                                       /* PS2 card */
            if (rd(b, 16)) { int fc = free_clusters(0); mw32(res + 4, (u32)fc); if (g_log_mc) LOG("mc: card 1 has %d free clusters\n", fc); }   /* free 1 KB clusters */
            if (rd(b, 12)) mw32(res + 0x90, 1);                                /* formatted */
            r = seen[0] ? OK : CHANGED; seen[0] = 1;
        } else {
            if (rd(b, 20)) mw32(res, 0);
            if (rd(b, 16)) mw32(res + 4, 0);
            if (rd(b, 12)) mw32(res + 0x90, 0);
            r = -10;                                                           /* no card */
        }
        break; }
    case 2: r = mc_open((int)rd(b, 0), (const char *)b + 20, rd(b, 8)); break;
    case 3: { u32 k = rd(b, 0); r = k < 32 && fds[k] ? mc_close((int)k) : 0; break; }
    case 4: { u32 k = rd(b, 0); if (k >= 32 || !fds[k]) { r = -4; break; }     /* Seek */
        int org = (int)rd(b, 20);
        _fseeki64(fds[k], (s32)rd(b, 16), org == 1 ? SEEK_CUR : org == 2 ? SEEK_END : SEEK_SET);
        r = (int)_ftelli64(fds[k]); break; }
    case 5: { u32 k = rd(b, 0), n = rd(b, 12), dst = rd(b, 24), res = rd(b, 28);   /* Read */
        if (res) { mw32(res, 0); mw32(res + 4, 0); }
        if (k >= 32 || !fds[k]) { r = -4; break; }
        u8 *tmp = malloc(n ? n : 1); size_t got = fread(tmp, 1, n, fds[k]);
        for (size_t i = 0; i < got; i++) mw8(dst + (u32)i, tmp[i]);
        free(tmp); r = (int)got;
        if (got && fd_is_save[k]) { void ach_save_read(void); ach_save_read(); }
        break; }
    case 6: { u32 k = rd(b, 0), head = rd(b, 20), body = rd(b, 12), src = rd(b, 24);   /* Write */
        if (k >= 32 || !fds[k]) { r = -4; break; }
        if (head > 16) head = 16;
        if (head || (body && src)) fd_written[k] = 1;                         /* Close stamps the modified time */
        size_t put = fwrite(b + 32, 1, head, fds[k]);
        if (body && src) {
            u8 *tmp = malloc(body); for (u32 i = 0; i < body; i++) tmp[i] = mr8(src + i);
            put += fwrite(tmp, 1, body, fds[k]); free(tmp);
        }
        r = (int)put; break; }
    case 10: { u32 k = rd(b, 0); r = k < 32 && fds[k] && (fflush(fds[k]) || ferror(fds[k])) ? DENIED : 0;   /* Flush; ferror: an earlier stream error, as Close reports */
        if (r == 0 && k < 32 && fds[k] && fd_written[k] && fd_path[k][0]) {   /* mcman stamps a written file at a Flush that worked */
            u8 now[16]; now_dt(now + 8);
            if (fd_tflags[k] & 2) memcpy(fd_times[k] + 8, now + 8, 8);
            set_times(fd_path[k], now, 0, 1);                                  /* staged: the old file stands for it until Close */
            fd_written[k] = 0;
        }
        break; }
    case 12: {                                                                 /* ChDir(port, slot, new, old*) */
        int port = (int)rd(b, 0) & 1; const char *p = (const char *)b + 20;
        if (rd(b, 16)) { const char *c = cwd[port]; u32 i = 0; for (; c[i] && i < 1023; i++) mw8(MC_CURDIR_BUF + i, (u8)c[i]); mw8(MC_CURDIR_BUF + i, 0); }
        if (!p[0]) { r = 0; break; }
        char hp[2048]; struct _stat64 st; host_path(port, p, hp, sizeof hp);
        if (_stat64(hp, &st) || !(st.st_mode & _S_IFDIR)) { r = NOENTRY; break; }
        if (p[0] == '/') snprintf(cwd[port], sizeof cwd[port], "%s", p);
        else { char t[1024]; snprintf(t, sizeof t, "%s/%s", strcmp(cwd[port], "/") ? cwd[port] : "", p); snprintf(cwd[port], sizeof cwd[port], "%s", t); }
        r = 0; break; }
    case 13: r = (rd(b, 0) & 1) ? NOENTRY : get_dir(0, (const char *)b + 20, (int)rd(b, 12), rd(b, 16)); break;   /* GetDir */
    case 14: {   /* SetFileInfo: flags 1 created, 2 modified (host file times), 4 attributes (not kept), 0x10 name */
        int port = (int)rd(b, 0) & 1; u32 flags = rd(b, 8), info = rd(b, 16);
        if ((flags & 3) && info) {
            char hp[2048]; host_path(port, (const char *)b + 20, hp, sizeof hp);
            u8 dt[16]; for (int i = 0; i < 16; i++) dt[i] = mr8(info + (u32)i);
            set_times(hp, dt, flags & 1, flags & 2);
            for (int k = 0; k < 32; k++) {                                     /* the fd open for writing on it (at most 1): set again after its Close */
                if (!fds[k] || !fd_path[k][0] || !SAME_PATH(fd_path[k], hp)) continue;
                if (flags & 1) memcpy(fd_times[k], dt, 8);
                if (flags & 2) memcpy(fd_times[k] + 8, dt + 8, 8);
                fd_tflags[k] |= (u8)(flags & 3);
            }
        }
        if (flags & 0x10 && info) {
            char nn[33]; for (int i = 0; i < 32; i++) nn[i] = (char)mr8(info + 32 + i); nn[32] = 0;
            if (!nn[0] || strpbrk(nn, "/\\:") || !strcmp(nn, ".") || !strcmp(nn, "..")) { r = NOENTRY; break; }   /* the new name must stay a plain file name */
            char from[2048], to[2048]; host_path(port, (const char *)b + 20, from, sizeof from);
            snprintf(to, sizeof to, "%s", from); char *s = strrchr(to, PATH_SEP[0]); if (s) snprintf(s + 1, sizeof to - (size_t)(s + 1 - to), "%s", nn);
            r = rename(from, to) ? NOENTRY : 0;
        } else r = 0;
        break; }
    case 15: {                                                                 /* Delete */
        char hp[2048]; struct _stat64 st; host_path((int)rd(b, 0), (const char *)b + 20, hp, sizeof hp);
        if (_stat64(hp, &st)) r = NOENTRY;
        else if (st.st_mode & _S_IFDIR) r = _rmdir(hp) ? NOTEMPTY : 0;
        else r = remove(hp) ? DENIED : 0;
        break; }
    case 16: case 17: r = 0; break;                                            /* Format / Unformat: nothing to do */
    default: LOG("mc: unknown fn %u\n", fn); r = -1; break;
    }
    log_call(fn, b, r);
    wr(b, 0, (u32)r);
}
