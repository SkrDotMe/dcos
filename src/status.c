#include "status.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "load.h"
#include "session.h"
#include "util.h"
#include "vt.h"

enum { MEASURED = 3000, FRAME = 100 }; /* milliseconds */

typedef struct { const char *tab, *name; } Row;

static int width(const char *s)
{
    int w = 0;
    uint32_t cp;
    for (size_t n = strlen(s); n;) {
        int k = utf8_decode(s, n, &cp);
        w += vt_width(cp);
        s += k;
        n -= (size_t)k;
    }
    return w;
}

static void print_row(const char *tab, const char *name, int w, double cpu, uint64_t bytes)
{
    char size[16];
    size_text(size, bytes);
    printf("%-4s %s%*s %6.1f%% %8s\n", tab, name, w - width(name), "", cpu, size);
}

static void print_string(const char *s)
{
    uint32_t cp;
    putchar('"');
    for (size_t n = strlen(s); n;) {
        int k = utf8_decode(s, n, &cp);
        if (cp < ' ' || cp == 0x7f)
            printf("\\u%04x", (unsigned)cp);
        else if (cp >= 0xd800 && cp < 0xe000) /* not UTF-8 */
            fputs("\\ufffd", stdout);
        else
            printf("%s%.*s", cp == '"' || cp == '\\' ? "\\" : "", k, s);
        s += k;
        n -= (size_t)k;
    }
    putchar('"');
}

/* Waits, and shows it on the terminal. It goes to stderr, so it is never in a report. */
static void wait_measuring(bool ascii)
{
    static const char *const turn[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    enum { BAR = 20 };
    const char *term = getenv("TERM");
    bool seen = isatty(STDERR_FILENO) && term && strcmp(term, "dumb") != 0;
    uint64_t start = now_ms(), t;
    for (int i = 0; (t = now_ms() - start) < MEASURED; i++) {
        if (seen) {
            int full = (int)(t * BAR / MEASURED);
            fprintf(stderr, "\r%.*s Measuring ", ascii ? 1 : 4, ascii ? &"|/-\\"[i % 4] : turn[i % LEN(turn)]);
            for (int k = 0; k < BAR; k++)
                fputs(ascii ? k < full ? "#" : "." : k < full ? "━" : "─", stderr);
            fprintf(stderr, " %d s", (int)((MEASURED - t + 999) / 1000));
        }
        uint64_t left = MEASURED - t;
        nanosleep(&(struct timespec){.tv_nsec = (long)(left < FRAME ? left : FRAME) * 1000000}, NULL);
    }
    if (seen)
        fputs("\r\033[K", stderr);
}

int status_print(bool json, bool ascii)
{
    char *text = NULL, *rest, *line;
    char how = order_ask(1, (char *const[]){"pids"}, &text, NULL);
    if (how == ORDER_WRONG) /* it does not know the order */
        fputs("dcos: the session is of an older version, which cannot tell this.\n"
              "dcos --do update takes the new one into use, and the programs go on\n", stderr);
    else if (how == ORDER_FAILED)
        fprintf(stderr, "dcos: %s\n", text);
    if (how != ORDER_DONE) {
        free(text);
        return 1;
    }

    /* The first line is about dcos itself, and each of the others about a program. */
    int n = 0, room = 1, w = (int)strlen("PROGRAM");
    for (const char *s = text; *s; s++)
        room += *s == '\n';
    Row *rows = xcalloc((size_t)room, sizeof *rows);
    pid_t *of = xcalloc((size_t)room, sizeof *of);
    double *before = xcalloc((size_t)room, sizeof *before), *after = xcalloc((size_t)room, sizeof *after);
    uint64_t *memory = xcalloc((size_t)room, sizeof *memory);
    for (rest = text; n < room && (line = strsep(&rest, "\n")) && *line;) {
        const char *pid = strsep(&line, "\t"), *tab = strsep(&line, "\t");
        if (!tab || !line)
            break;
        of[n] = atoi(pid) > 0 ? atoi(pid) : -1;
        rows[n] = (Row){tab, line};
        w = n ? imax(w, width(line)) : w;
        n++;
    }

    sessions_read(of, before, NULL, n);
    uint64_t start = now_ms();
    wait_measuring(ascii);
    sessions_read(of, after, memory, n);
    double took = (double)(now_ms() - start) / 1000, cpus = 0;
    uint64_t bytes = 0;

    double *cpu = before; /* from now on, per cent of one processor */
    for (int i = 0; i < n; i++) {
        cpu[i] = after[i] > before[i] && took > 0 ? (after[i] - before[i]) * 100 / took : 0;
        cpus += cpu[i];
        bytes += memory[i];
    }

    if (n && json) {
        printf("{\n  \"version\": \"%s\",\n  \"session\": \"%s\",\n  \"detached\": %s,\n  \"seconds\": %.1f,\n  \"programs\": [", rows[0].tab, session_called(),
               strcmp(rows[0].name, "detached") ? "false" : "true", took);
        for (int i = 1; i < n; i++) {
            printf("%s\n    {\"tab\": \"%s\", \"name\": ", i > 1 ? "," : "", rows[i].tab);
            print_string(rows[i].name);
            if (of[i] < 0)
                fputs(", \"running\": false, \"pid\": null, \"cpu_percent\": null, \"memory_bytes\": null}", stdout);
            else
                printf(", \"running\": true, \"pid\": %d, \"cpu_percent\": %.1f, \"memory_bytes\": %llu}", (int)of[i], cpu[i],
                       (unsigned long long)memory[i]);
        }
        printf("%s],\n  \"dcos\": {\"pid\": %d, \"cpu_percent\": %.1f, \"memory_bytes\": %llu},\n", n > 1 ? "\n  " : "", (int)of[0],
               cpu[0], (unsigned long long)memory[0]);
        printf("  \"total\": {\"cpu_percent\": %.1f, \"memory_bytes\": %llu}\n}\n", cpus, (unsigned long long)bytes);
    } else if (n) {
        printf("dcos %s, %s%s%s%s\n\n%-4s %-*s %7s %8s\n", rows[0].tab, session_name[0] ? "session " : "", session_name,
               session_name[0] ? ", " : "", rows[0].name, "TAB", w, "PROGRAM", "CPU", "MEMORY");
        for (int i = 1; i < n; i++)
            if (of[i] < 0)
                printf("%-4s %s%*s %7s %8s\n", rows[i].tab, rows[i].name, w - width(rows[i].name), "", "ended", "-");
            else
                print_row(rows[i].tab, rows[i].name, w, cpu[i], memory[i]);
        print_row("", "dcos", w, cpu[0], memory[0]);
        print_row("", "total", w, cpus, bytes);
    }
    free(rows);
    free(of);
    free(before);
    free(after);
    free(memory);
    free(text);
    return n && fflush(stdout) == 0 ? 0 : 1;
}

int status_sessions(void)
{
    char (*names)[SESSION_NAME], *text;
    int n = session_list(&names);
    if (!n)
        fputs("dcos: no session is running\n", stderr);
    for (int i = 0; i < n; i++) {
        session_choose(names[i][0] ? names[i] : "default");
        text = NULL;
        char how = order_ask(1, (char *const[]){"pids"}, &text, NULL);
        int lines = 0;
        char state[24] = "older version", programs[12] = "-";
        for (const char *s = text; how == ORDER_DONE && *s; s++)
            lines += *s == '\n';
        if (lines && sscanf(text, "%*[^\t]\t%*[^\t]\t%23[^\n]", state) == 1)
            snprintf(programs, sizeof programs, "%d", lines - 1);
        if (!i)
            printf("%-*s %-14s %s\n", SESSION_NAME - 1, "SESSION", "STATE", "PROGRAMS");
        if (how)
            printf("%-*s %-14s %8s\n", SESSION_NAME - 1, session_called(), state, programs);
        free(text);
    }
    free(names);
    return n && fflush(stdout) == 0 ? 0 : 1;
}
