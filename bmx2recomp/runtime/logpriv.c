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

static int is_sep(char c) {
#ifdef _WIN32
    return c == '\\' || c == '/';
#else
    return c == '/';
#endif
}
static void add_pat(const char *raw) {
    char p[600]; size_t m = 0;   /* separator runs collapsed (HOME=/home//alice): same() treats a run as one */
    size_t i = 0;
    for (; raw[i] && m + 1 < sizeof p; i++) if (!(is_sep(raw[i]) && m && is_sep(p[m - 1]))) p[m++] = raw[i];
    if (raw[i]) return;   /* too long to hold whole: a cut prefix would name a parent folder, not this one */
    p[m] = 0;
    size_t n = m;
    while (n > 1 && is_sep(p[n - 1])) n--;   /* no trailing slash */
    /* a folder name after a separator is needed: "/" or "C:\" (a whole drive) would match every path,
       while a short home such as "/al" is still a folder of its own */
    size_t k = n; while (k > 0 && !is_sep(p[k - 1])) k--;
    if (k == 0 || k == n || n >= sizeof pat[0] || npat >= NPAT) return;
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

/* how many characters of s pattern i covers, or 0 if s does not start with it. Stops at the end of s
   (never reads past it). A separator in the pattern matches a run of separators in s (/home//alice);
   on Windows either slash matches either slash, and ASCII letters match in either case (a name with
   other letters must match its case as the profile path has it) */
static size_t same(const char *s, int i) {
    size_t j = 0;
    for (size_t k = 0; k < pat_len[i]; k++) {
        char a = s[j], b = pat[i][k];
        if (!a) return 0;
        if (is_sep(b)) {
            if (!is_sep(a)) return 0;
            while (is_sep(s[j])) j++;
            continue;
        }
#ifdef _WIN32
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
#endif
        if (a != b) return 0;
        j++;
    }
    return j;
}

/* in -> out (cap bytes, always 0-terminated), the profile folder replaced; returns out's length */
size_t log_redact(const char *in, char *out, size_t cap) {
    size_t o = 0, tl = strlen(tag);
    if (!cap) return 0;
    char prev = 0;   /* the character before *in */
    while (*in && o + 1 < cap) {
        size_t used = 0;
        for (int i = 0; i < npat && !used; i++) {
            if (is_sep(pat[i][0]) && is_sep(prev)) continue;   /* inside a separator run: tried at its first one (linear) */
            size_t n = same(in, i);
            /* the folder itself or a path under it: the next character ends the name. A space and a
               full stop end it too, so a sentence never leaks the name; the price is that a sibling
               folder such as "/home/alice backup" reads "$HOME backup" (privacy first) */
            if (n && (in[n] == 0 || is_sep(in[n]) || in[n] == '"' || in[n] == '\'' || in[n] == ')' || in[n] == ' ' ||
                      in[n] == '.' || in[n] == '\n' || in[n] == '\r' || in[n] == ',' || in[n] == ';'))
                used = n;
        }
        if (used) {
            if (o + tl + 1 >= cap) break;   /* no room for the tag: end the text here, never the raw folder */
            memcpy(out + o, tag, tl); o += tl; in += used; prev = 0;
        } else { prev = *in; out[o++] = *in++; }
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
