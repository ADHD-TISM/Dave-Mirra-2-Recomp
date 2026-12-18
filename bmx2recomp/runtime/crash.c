/* Crash reports (modern-port checklist 15). When the game crashes it writes, on this PC only (nothing is
 * ever sent anywhere), into crashes\ in its working folder (the game folder under RecompLauncher):
 *   Windows: bmx2_<date>_<time>.dmp, a small minidump (thread stacks and module list, not the game's
 *            memory: MiniDumpNormal), and bmx2_<date>_<time>.txt (error, address, module, version, frame);
 *            then a dialog names both files and says they hold folder paths (which can include the
 *            user name). The newest 10 reports are kept.
 *   Linux:   bmx2_<unix time>.txt with the signal, the address and a backtrace (module file name +
 *            offset, no folder paths), written with async-signal-safe calls only; then the crash goes
 *            on as before (core file, exit status).
 * The .txt holds no folder paths, so it is the file to attach to a public bug report; the Windows .dmp
 * stays on the PC unless a developer asks for it.
 *   Android: nothing here (the app sees the crash).
 * crash_install runs once at start-up, from main. */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE   /* dl_iterate_phdr (link.h), before any system header */
#endif
#include "rt.h"
#include "plat.h"
#include <stdio.h>
#include <string.h>

extern char g_version[64];

#if defined(_WIN32)
#include <dbghelp.h>
#include <stdlib.h>

static int crash_dialog;      /* a window was shown: tell the player with a dialog */
static char crash_dir[512];   /* full path of crashes\, found at start-up */

static int put(HANDLE f, const char *s) {   /* 1 = all of s written */
    DWORD w = 0, n = (DWORD)strlen(s);
    return f != INVALID_HANDLE_VALUE && WriteFile(f, s, n, &w, NULL) && w == n;
}

/* the newest 10 reports stay: older ones go, .txt and .dmp alike (names sort by date and time) */
static int cmp_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
static void prune_reports(void) {
    static char stems[256][64]; int n = 0;
    char pat[600];
    snprintf(pat, sizeof pat, "%s\\bmx2_*.*", crash_dir);
    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const char *dot = strrchr(fd.cFileName, '.');
        if (!dot || (_stricmp(dot, ".txt") && _stricmp(dot, ".dmp")) || dot - fd.cFileName >= 60 || n >= 256) continue;
        char s[64]; snprintf(s, sizeof s, "%.*s", (int)(dot - fd.cFileName), fd.cFileName);
        int seen = 0; for (int i = 0; i < n && !seen; i++) seen = !strcmp(stems[i], s);
        if (!seen) memcpy(stems[n++], s, sizeof s);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    qsort(stems, (size_t)n, sizeof stems[0], cmp_names);   /* oldest first */
    for (int i = 0; i + 10 < n; i++) {
        char p[700];
        snprintf(p, sizeof p, "%s\\%s.txt", crash_dir, stems[i]); DeleteFileA(p);
        snprintf(p, sizeof p, "%s\\%s.dmp", crash_dir, stems[i]); DeleteFileA(p);
    }
}

/* the minidump, on a thread of its own (crash_filter waits for it, 10 s at most) */
static struct { EXCEPTION_POINTERS *ep; DWORD tid; const char *path; void *addr; char mod[MAX_PATH]; uintptr_t off;
                volatile LONG ok, mod_done; } dump_job;
static DWORD WINAPI dump_thread(void *arg) {
    (void)arg;
    /* the faulting module (the loader lock: here, inside crash_filter's time limit) */
    HMODULE hm = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)dump_job.addr, &hm) && hm) {
        char m[MAX_PATH] = "?";
        GetModuleFileNameA(hm, m, sizeof m); dump_job.off = (uintptr_t)dump_job.addr - (uintptr_t)hm;
        const char *s = strrchr(m, '\\'); snprintf(dump_job.mod, sizeof dump_job.mod, "%s", s ? s + 1 : m);   /* the file name only */
    }
    InterlockedExchange(&dump_job.mod_done, 1);
    /* thread stacks and the module list (MiniDumpNormal), not the game's memory; dbghelp from System32 only */
    if (!dump_job.path) return 0;
    HMODULE dh = LoadLibraryExA("dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    typedef BOOL (WINAPI *dump_fn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    dump_fn dump = dh ? (dump_fn)(void *)GetProcAddress(dh, "MiniDumpWriteDump") : NULL;
    HANDLE f = dump ? CreateFileA(dump_job.path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    if (f == INVALID_HANDLE_VALUE) return 0;
    MINIDUMP_EXCEPTION_INFORMATION mei = { dump_job.tid, dump_job.ep, FALSE };
    BOOL ok = dump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, dump_job.ep ? &mei : NULL, NULL, NULL);
    CloseHandle(f);
    if (!ok) DeleteFileA(dump_job.path);
    InterlockedExchange(&dump_job.ok, ok ? 1 : 0);
    return 0;
}

volatile LONG g_crashing;   /* gs_gl.c ignores closing the game window while set */

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    if (InterlockedExchange(&g_crashing, 1)) { Sleep(INFINITE); }   /* a second thread crashing meanwhile waits for the first report */
    SYSTEMTIME st; GetLocalTime(&st);
    char base[700], txt[720], dmp[720], line[1024];
    CreateDirectoryA(crash_dir, NULL);
    /* the text first (the essentials, even if the dump step later hangs); a name taken in the same
       second gets _2 .. _9 */
    HANDLE t = INVALID_HANDLE_VALUE;
    for (int k = 1; k < 10 && t == INVALID_HANDLE_VALUE; k++) {
        int bl = snprintf(base, sizeof base, "%s\\bmx2_%04u%02u%02u_%02u%02u%02u", crash_dir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        if (k > 1 && bl > 0 && (size_t)bl < sizeof base - 3) snprintf(base + bl, sizeof base - (size_t)bl, "_%d", k);
        snprintf(txt, sizeof txt, "%s.txt", base); snprintf(dmp, sizeof dmp, "%s.dmp", base);
        t = CreateFileA(txt, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);   /* readable meanwhile */
        if (t == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
    }
    DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    void *addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : NULL;
    /* what needs no loader: written before the module lookup, which takes the loader lock */
    snprintf(line, sizeof line, "Dave Mirra Freestyle BMX 2 crash report (made on this PC; nothing was sent)\r\n"
             "version: %s\r\nerror: 0x%08lx at address %p\r\nframe: %llu\r\n",
             g_version, (unsigned long)code, addr, (unsigned long long)g_frame);
    int texted = put(t, line);   /* the essentials decide whether the report is kept */
    HANDLE se = GetStdHandle(STD_ERROR_HANDLE);   /* bmx2.log under RecompLauncher */
    put(se, "crash: "); put(se, line);
    if (!texted && t != INVALID_HANDLE_VALUE) { CloseHandle(t); DeleteFileA(txt); t = INVALID_HANDLE_VALUE; }   /* disk full: no empty report */
    /* the module lookup and the small dump, on a helper thread (as Microsoft advises: not from the
       crashed thread), at most 10 s: a loader or heap lock the crash left held cannot keep the game
       open for good. The dump: thread stacks and the module list (MiniDumpNormal), not the game's
       memory; dbghelp from System32 only (never a dbghelp.dll from the game folder). */
    int dumped = 0;
    dump_job.ep = ep; dump_job.tid = GetCurrentThreadId(); dump_job.addr = addr; dump_job.ok = 0; dump_job.mod_done = 0;
    snprintf(dump_job.mod, sizeof dump_job.mod, "?"); dump_job.off = 0;
    dump_job.path = texted ? dmp : NULL;   /* no text report: no dump either (its name pairs with the text's) */
    HANDLE th = CreateThread(NULL, 0, dump_thread, NULL, 0, NULL);
    DWORD w = th ? WaitForSingleObject(th, 10000) : WAIT_FAILED;
    if (th) CloseHandle(th);
    if (dump_job.mod_done) {
        snprintf(line, sizeof line, "module: %s+0x%llx\r\n", dump_job.mod, (unsigned long long)dump_job.off);
        put(t, line); put(se, line);
    }
    if (texted) {
        dumped = w == WAIT_OBJECT_0 && dump_job.ok;
        put(t, dumped ? "minidump: written (.dmp beside this file)\r\n"
               : w == WAIT_TIMEOUT ? "minidump: not finished within 10 s (the .dmp, if any, is incomplete)\r\n"
               : "minidump: could not be written\r\n");
        CloseHandle(t);
    }
    if (crash_dialog) {
        char msg[2400];
        if (texted)
            snprintf(msg, sizeof msg, "Dave Mirra Freestyle BMX 2 stopped because of an error.\n\n"
                     "A crash report was saved on this PC (nothing is sent anywhere):\n%s\n%s\n\n"
                     "To report the problem, open an issue on the project's GitHub page and attach the .txt file "
                     "(it has no folder paths) and the game's log (bmx2.log in the game folder). Anyone can read "
                     "what you attach there: read the log first and remove anything private.\n\n"
                     "Keep the .dmp file on this PC: it holds folder paths, which can include your user name, and "
                     "pieces of the game's memory. Send it only if a developer asks for it.",
                     txt, dumped ? dmp : "(no minidump: it could not be written)");
        else
            snprintf(msg, sizeof msg, "Dave Mirra Freestyle BMX 2 stopped because of an error.\n\n"
                     "No crash report could be saved (%s could not be written). The error is in the game's "
                     "log (bmx2.log in the game folder).", crash_dir);
        /* MB_TASKMODAL with no owner: this thread's windows (the game window, if it crashed there) are
           disabled, so closing the game window cannot run exit(0) underneath the dialog */
        MessageBoxA(NULL, msg, "Dave Mirra Freestyle BMX 2: crash", MB_OK | MB_ICONERROR | MB_TASKMODAL | MB_TOPMOST | MB_SETFOREGROUND);
    }
    /* end now, with the error code as the exit status: a normal exit after a crash runs exit handlers
       and DLL shutdown while other threads (graphics driver, sound) may hold locks, and can hang */
    TerminateProcess(GetCurrentProcess(), code ? code : 1);
    return EXCEPTION_EXECUTE_HANDLER;
}

void crash_install(int show_window) {
    crash_dialog = show_window;
    DWORD n = GetFullPathNameA("crashes", sizeof crash_dir, crash_dir, NULL);
    if (!n || n >= sizeof crash_dir) snprintf(crash_dir, sizeof crash_dir, "crashes");
    prune_reports();
    ULONG guarantee = 64 * 1024; SetThreadStackGuarantee(&guarantee);   /* a stack overflow on this (the game) thread can still report */
    SetUnhandledExceptionFilter(crash_filter);
}

#elif !defined(__ANDROID__)
#include <dirent.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <stdlib.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static char crash_dir[512];   /* full path of crashes/, found at start-up */
static char alt_stack[64 * 1024];

/* the loaded modules (file name only, load address, range), listed at start-up: the backtrace is written as
   name+offset, with no folder paths (backtrace_symbols_fd writes each module's full path).
   shortcut: a library loaded after crash_install (the OpenGL driver) is written as a bare address; list the
   modules again after the window opens if those frames are needed. */
#include <link.h>
static struct { uintptr_t base, lo, hi; char name[48]; } mods[64]; static int n_mods;
static int mod_add(struct dl_phdr_info *info, size_t size, void *d) {
    (void)size; (void)d;
    if (n_mods >= 64) return 1;
    uintptr_t lo = UINTPTR_MAX, hi = 0;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_LOAD) {
            uintptr_t a = info->dlpi_addr + info->dlpi_phdr[i].p_vaddr, e = a + info->dlpi_phdr[i].p_memsz;
            if (a < lo) lo = a;
            if (e > hi) hi = e;
        }
    if (hi <= lo) return 0;
    const char *n = info->dlpi_name && *info->dlpi_name ? info->dlpi_name : "bmx2";   /* "": the program itself */
    const char *sl = strrchr(n, '/');
    mods[n_mods].base = info->dlpi_addr; mods[n_mods].lo = lo; mods[n_mods].hi = hi;
    snprintf(mods[n_mods].name, sizeof mods[0].name, "%s", sl ? sl + 1 : n);
    n_mods++;
    return 0;
}

/* async-signal-safe writers (no printf); *bad is set when a write comes up short (a full disk) */
static void wr(int fd, const char *s, int *bad) {
    if (fd < 0) return;
    size_t n = strlen(s); ssize_t r = write(fd, s, n);
    if (r != (ssize_t)n) *bad = 1;
}
static void wr_hex(int fd, unsigned long long v, int *bad) {
    char b[19]; int i = 18; b[i] = 0;
    do { b[--i] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && i > 2);
    b[--i] = 'x'; b[--i] = '0'; wr(fd, b + i, bad);
}
static void wr_dec(int fd, unsigned long long v, int *bad) {
    char b[24]; int i = 23; b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v && i > 0);
    wr(fd, b + i, bad);
}
static void crash_signal(int sig, siginfo_t *si, void *uc) {
    (void)uc;
    char path[600]; size_t l = strlen(crash_dir);
    memcpy(path, crash_dir, l); memcpy(path + l, "/bmx2_", 6); l += 6;
    unsigned long long t = (unsigned long long)time(NULL); char num[24]; int i = 23; num[i] = 0;
    do { num[--i] = (char)('0' + t % 10); t /= 10; } while (t && i > 0);
    size_t nl = strlen(num + i); memcpy(path + l, num + i, nl); l += nl;
    mkdir(crash_dir, 0777);
    int fd = -1;
    for (int k = 1; k < 10 && fd < 0; k++) {   /* a name taken in the same second: _2 .. _9 */
        size_t e = l;
        if (k > 1) { path[e++] = '_'; path[e++] = (char)('0' + k); }
        memcpy(path + e, ".txt", 5);
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0 && errno != EEXIST) break;
    }
    /* the report file, then stderr (bmx2.log); the backtrace last: glibc's unwinder is not formally
       async-signal-safe (warmed at start-up), so everything else is written before it. A report whose
       essentials did not fit (a full disk) is removed, so it never counts as one of the 10 kept. */
    for (int pass = 0; pass < 2; pass++) {
        int o = pass ? 2 : fd;
        if (o < 0) continue;
        int bad = 0;
        wr(o, pass ? "crash: " : "Dave Mirra Freestyle BMX 2 crash report (made on this PC; nothing was sent)\n", &bad);
        wr(o, "version: ", &bad); wr(o, g_version, &bad); wr(o, "\nsignal: ", &bad); wr_dec(o, (unsigned)sig, &bad);
        if (sig != SIGABRT) { wr(o, " at address ", &bad); wr_hex(o, (unsigned long long)(uintptr_t)(si ? si->si_addr : 0), &bad); }   /* abort: no fault address */
        wr(o, "\nframe: ", &bad); wr_dec(o, g_frame, &bad); wr(o, "\nreport: ", &bad);
        if (fd < 0) wr(o, "(could not be written)", &bad);
        else { wr(o, "crashes", &bad); wr(o, path + strlen(crash_dir), &bad); }   /* log and report: relative, no folder path */
        wr(o, "\n", &bad);
        if (!pass && bad) { close(fd); unlink(path); fd = -1; }
    }
    if (fd >= 0) {
        alarm(10);   /* an unwinder that hangs: SIGALRM's default action ends the game (async-signal-safe) */
        void *bt[48]; int n = backtrace(bt, 48), bad = 0;
        wr(fd, "backtrace:\n", &bad);
        for (int k = 0; k < n; k++) {   /* name+offset (addr2line -e <name> <offset>), or the bare address */
            uintptr_t a = (uintptr_t)bt[k]; int m = 0;
            while (m < n_mods && !(a >= mods[m].lo && a < mods[m].hi)) m++;
            wr(fd, "  ", &bad);
            if (m < n_mods) { wr(fd, mods[m].name, &bad); wr(fd, "+", &bad); wr_hex(fd, a - mods[m].base, &bad); }
            else wr_hex(fd, a, &bad);
            wr(fd, "\n", &bad);
        }
        close(fd);
    }
    /* SA_RESETHAND: returning runs the faulting instruction again with the default action (core, status) */
}

void crash_install(int show_window) {
    (void)show_window;
    {   /* the full path of crashes/ (realpath needs PATH_MAX bytes); a path too long for crash_dir stays relative */
        char full[4096];
        if (realpath("crashes", full) && strlen(full) < sizeof crash_dir) memcpy(crash_dir, full, strlen(full) + 1);
        else if (getcwd(full, sizeof full) && strlen(full) + 9 < sizeof crash_dir) { size_t fl = strlen(full); memcpy(crash_dir, full, fl); memcpy(crash_dir + fl, "/crashes", 9); }
        else snprintf(crash_dir, sizeof crash_dir, "crashes");
    }
    dl_iterate_phdr(mod_add, NULL);   /* the modules for the backtrace (not async-signal-safe: here, not in the handler) */
    {   /* the newest 10 reports stay (bmx2_<unix time>[_k].txt sorts by time) */
        static char names[256][64]; int n = 0;
        DIR *d = opendir(crash_dir);
        if (d) {
            for (struct dirent *e; (e = readdir(d)) && n < 256; ) {
                size_t el = strlen(e->d_name);
                if (el < 64 && el > 9 && !strncmp(e->d_name, "bmx2_", 5) && !strcmp(e->d_name + el - 4, ".txt")) memcpy(names[n++], e->d_name, el + 1);
            }
            closedir(d);
            qsort(names, (size_t)n, sizeof names[0], (int (*)(const void *, const void *))strcmp);
            for (int k = 0; k + 10 < n; k++) { char p[600]; snprintf(p, sizeof p, "%s/%s", crash_dir, names[k]); unlink(p); }
        }
    }
    void *bt[2]; backtrace(bt, 2);   /* loads libgcc's unwinder now, not inside the handler */
    stack_t ss = { 0 }; ss.ss_sp = alt_stack; ss.ss_size = sizeof alt_stack; sigaltstack(&ss, NULL);   /* stack overflow too */
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash_signal; sa.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_ONSTACK; sigemptyset(&sa.sa_mask);
    int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };   /* SIGABRT: glibc's heap-corruption abort too */
    for (unsigned k = 0; k < sizeof sigs / sizeof sigs[0]; k++) sigaction(sigs[k], &sa, NULL);
}

#else
void crash_install(int show_window) { (void)show_window; }   /* Android: the app sees the crash */
#endif
