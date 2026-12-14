/* The log without the player's user name. Every LOG line goes through rt_log: formatted, then the
 * user's profile folder (Windows: %USERPROFILE%, e.g. C:\Users\<name>, with either slash and in its
 * short 8.3 form; Linux: $HOME and the folder it links to) is written as "%USERPROFILE%" or "$HOME".
 * The menu's
 * Copy log runs the same replacement over the text it copies (log_redact). The folder is read once
 * at start-up (log_private_init, before the first line); until then lines are written as they are.
 * Android: no replacement (the app's own folder holds no user name). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define NPAT 4
static char pat[NPAT][600]; static size_t pat_len[NPAT]; static int npat;
static const char *tag = "";

static void add_pat(const char *p) {
    size_t n = strlen(p);
    while (n > 1 && (p[n - 1] == '\\' || p[n - 1] == '/')) n--;   /* no trailing slash */
    if (n < 4 || n >= sizeof pat[0] || npat >= NPAT) return;       /* "/" or "C:\" would match every path */
    for (int i = 0; i < npat; i++) if (pat_len[i] == n && !memcmp(pat[i], p, n)) return;
    memcpy(pat[npat], p, n); pat[npat][n] = 0; pat_len[npat] = n; npat++;
}

void log_private_init(void) {
#if defined(_WIN32)
    char p[600];
    DWORD n = GetEnvironmentVariableA("USERPROFILE", p, sizeof p);
    if (!n || n >= sizeof p) return;
    tag = "%USERPROFILE%";
    add_pat(p);
    char s[600]; DWORD m = GetShortPathNameA(p, s, sizeof s);   /* C:\Users\LONGNA~1 in some paths */
    if (m && m < sizeof s) add_pat(s);
#elif !defined(__ANDROID__)
    const char *h = getenv("HOME");
    if (!h) return;
    tag = "$HOME";
    add_pat(h);
    char r[4096];   /* a home reached through a link: paths resolved with realpath show the real folder */
    if (realpath(h, r)) add_pat(r);
#endif
}

/* does s start with pattern i? Stops at the end of s (never reads past it). Windows: either slash
   matches either slash, and ASCII letters match in either case (a name with other letters must
   match its case as the profile path has it) */
static int same(const char *s, int i) {
    for (size_t k = 0; k < pat_len[i]; k++) {
        char a = s[k], b = pat[i][k];
        if (!a) return 0;
#ifdef _WIN32
        if ((a == '\\' || a == '/') && (b == '\\' || b == '/')) continue;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
#endif
        if (a != b) return 0;
    }
    return 1;
}

/* in -> out (cap bytes, always 0-terminated), the profile folder replaced; returns out's length */
size_t log_redact(const char *in, char *out, size_t cap) {
    size_t o = 0, tl = strlen(tag);
    if (!cap) return 0;
    while (*in && o + 1 < cap) {
        int hit = -1;
        for (int i = 0; i < npat && hit < 0; i++) {
            size_t n = pat_len[i];
            /* the folder itself or a path under it: the next character ends the name */
            if (same(in, i) && (in[n] == 0 || in[n] == '\\' || in[n] == '/' || in[n] == '"' || in[n] == '\'' ||
                                        in[n] == ' ' || in[n] == ')' || in[n] == '\n' || in[n] == '\r' || in[n] == ',' || in[n] == ';'))
                hit = i;
        }
        if (hit >= 0) {
            if (o + tl + 1 >= cap) break;   /* no room for the tag: end the text here, never the raw folder */
            memcpy(out + o, tag, tl); o += tl; in += pat_len[hit];
        } else out[o++] = *in++;
    }
    out[o] = 0;
    return o;
}

void rt_log(const char *fmt, ...) {
    char buf[1024]; va_list ap;
    va_start(ap, fmt); int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (n < 0) return;
    char *line = buf;
    if ((size_t)n >= sizeof buf) {   /* a long line: format it again into a big enough buffer */
        line = malloc((size_t)n + 1);
        if (!line) line = buf;   /* no memory: the first 1 KB of the line, still with the folder replaced below */
        else { va_start(ap, fmt); vsnprintf(line, (size_t)n + 1, fmt, ap); va_end(ap); }
        n = (int)strlen(line);
    }
    if (!npat) fputs(line, stderr);
    else {
        size_t cap = (size_t)n * 4 + 64;   /* the tag (13 bytes) may be longer than a short folder (4 at least) */
        char small[2112], *out = cap <= sizeof small ? small : malloc(cap);
        if (!out) { out = small; cap = sizeof small; }   /* no memory: the start of the line, still without the name */
        log_redact(line, out, cap); fputs(out, stderr);
        if (out != small) free(out);
    }
    if (line != buf) free(line);
}
