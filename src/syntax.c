/* From dcedit, with the colors as roles of dckit. */
#include "syntax.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "dckit.h"

/* As in the themes of dcedit. */
enum {
    A_TEXT = DK_TEXT, A_CTRL = DK_BAD, H_COMMENT = DK_DIM, H_STRING = DK_S2, H_NUMBER = DK_S5, H_KEYWORD = DK_S3,
    H_KEY = DK_S4, H_PRE = DK_S6
};

static bool is_word(char c) { return isalnum((unsigned char)c) || c == '_' || (c & 0x80); }

enum {
    F_HASH = 1,   /* # starts a comment only at the start of a word */
    F_PRE = 2,    /* # starts a preprocessor line */
    F_KEYS = 4,   /* key: value or key = value */
    F_JSON = 8,   /* "key": value */
    F_TRIPLE = 16, /* """ strings over many lines */
    F_TICK = 32,  /* ` strings over many lines */
    F_DOLLAR = 64, /* $variables */
    F_XML = 128, F_MD = 256, F_DIFF = 512, F_ICASE = 1024, F_NOESC = 2048
};

struct Lang {
    const char *name, *files; /* ".ext" or a whole file name, or "!" and an interpreter */
    const char *lc, *lc2, *bo, *bc, *quotes;
    unsigned    flags;
    const char *words;
};

#define C_WORDS " if else for while do switch case default break continue return goto sizeof struct union enum " \
    "typedef static const extern inline void int char short long float double signed unsigned bool true false " \
    "class public private protected virtual new delete this template typename namespace using try catch throw " \
    "auto nullptr NULL override final import package interface extends implements null instanceof abstract " \
    "volatile register restrict operator friend constexpr string var foreach in is as async await get set "

static const Lang LANGS[] = {
    {"C", ".c .h .cc .cpp .cxx .hpp .hh .ino .java .cs .kt .swift .scala .glsl", "//", NULL, "/*", "*/", "\"'",
     F_PRE, C_WORDS},
    {"JavaScript", ".js .mjs .cjs .ts .jsx .tsx !node", "//", NULL, "/*", "*/", "\"'`", F_TICK,
     " if else for while do switch case default break continue return function var let const new delete this "
     "class extends super import export from as async await yield try catch finally throw typeof instanceof in "
     "of void null undefined true false static get set interface type enum implements readonly private public "},
    {"Go", ".go", "//", NULL, "/*", "*/", "\"'`", F_TICK,
     " break case chan const continue default defer else fallthrough for func go goto if import interface map "
     "package range return select struct switch type var nil true false iota string int int64 int32 uint byte "
     "rune bool error float64 any make len cap append "},
    {"Rust", ".rs", "//", NULL, "/*", "*/", "\"'", 0,
     " as async await break const continue crate dyn else enum extern false fn for if impl in let loop match "
     "mod move mut pub ref return self Self static struct super trait true type unsafe use where while i32 "
     "i64 u8 u32 u64 usize bool str String Option Result Some None Ok Err Vec Box "},
    {"PHP", ".php !php", "//", "#", "/*", "*/", "\"'", F_DOLLAR | F_HASH,
     " if else elseif for foreach while do switch case default break continue return function class new echo "
     "public private protected static const extends implements interface namespace use try catch throw null "
     "true false array isset empty require include require_once include_once as fn match "},
    {"Python", ".py .pyw !python", "#", NULL, NULL, NULL, "\"'", F_TRIPLE,
     " and as assert async await break class continue def del elif else except False finally for from global if "
     "import in is lambda None nonlocal not or pass raise return True try while with yield match case self "},
    {"Shell", ".sh .bash .zsh .ksh .bashrc .profile .bash_profile .bash_aliases .zshrc PKGBUILD !sh !bash !zsh "
              "!dash !ksh", "#", NULL, NULL, NULL, "\"'`", F_HASH | F_DOLLAR,
     " if then else elif fi for while until do done case esac in function return exit break continue local "
     "export readonly declare unset shift set source eval exec trap alias echo printf read test cd "},
    {"Perl", ".pl .pm !perl", "#", NULL, NULL, NULL, "\"'", F_HASH | F_DOLLAR,
     " if elsif else unless for foreach while until do sub my our local return use package require last next "
     "print die warn eval and or not eq ne lt gt "},
    {"Ruby", ".rb Gemfile Rakefile Vagrantfile !ruby", "#", NULL, NULL, NULL, "\"'", F_HASH,
     " if elsif else unless for while until do end def class module return yield begin rescue ensure raise nil "
     "true false self and or not in then case when require require_relative puts attr_accessor "},
    {"Lua", ".lua !lua", "--", NULL, "--[[", "]]", "\"'", 0,
     " and break do else elseif end false for function goto if in local nil not or repeat return then true "
     "until while "},
    {"SQL", ".sql", "--", NULL, "/*", "*/", "'\"", F_ICASE | F_NOESC,
     " select from where and or not null insert into values update set delete create table index view drop "
     "alter add column primary key foreign references join left right inner outer on group by order having "
     "limit offset union all distinct as in is like between exists case when then else end begin commit "
     "rollback transaction default unique int integer text varchar char boolean date timestamp numeric if "
     "grant revoke to function returns trigger asc desc count sum min max avg "},
    {"JSON", ".json .jsonc .webmanifest", "//", NULL, "/*", "*/", "\"", F_JSON, " true false null "},
    {"YAML", ".yml .yaml", "#", NULL, NULL, NULL, "\"'", F_HASH | F_KEYS, " true false null yes no on off "},
    {"Makefile", ".mk Makefile makefile GNUmakefile", "#", NULL, NULL, NULL, "\"'", F_HASH | F_DOLLAR | F_KEYS,
     " ifeq ifneq ifdef ifndef else endif include define endef export "},
    {"Dockerfile", ".dockerfile Dockerfile Containerfile", "#", NULL, NULL, NULL, "\"'", F_HASH | F_DOLLAR,
     " FROM AS RUN CMD LABEL EXPOSE ENV ADD COPY ENTRYPOINT VOLUME USER WORKDIR ARG ONBUILD STOPSIGNAL "
     "HEALTHCHECK SHELL "},
    {"CSS", ".css .scss .less", NULL, NULL, "/*", "*/", "\"'", F_KEYS, " important media import "},
    {"XML", ".html .htm .xml .svg .xhtml .vue .plist .xsl .csproj", NULL, NULL, "<!--", "-->", "\"'", F_XML, ""},
    {"Markdown", ".md .markdown", NULL, NULL, "<!--", "-->", "`", F_MD, ""},
    {"Diff", ".diff .patch", NULL, NULL, NULL, NULL, "", F_DIFF, ""},
    {"Config", ".conf .cfg .ini .toml .env .properties .service .socket .timer .mount .target .desktop .cnf .rules "
               ".repo .list .network .netdev .gitconfig .gitignore .dockerignore .editorconfig .inputrc .vimrc "
               "fstab hosts passwd group crontab sshd_config ssh_config sudoers exports resolv.conf .env.example "
               "config environment nginx.conf", "#", ";", NULL, NULL, "\"'", F_HASH | F_KEYS,
     " true false yes no on off "},
};

#define HL_MAX 20000 /* longer lines stay plain */
enum { ST_NONE, ST_COMMENT, ST_DQ3, ST_SQ3, ST_TICK };

static bool name_listed(const char *list, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = list; n && (p = strstr(p, name)); p++)
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n]))
            return true;
    return false;
}

const Lang *syntax_of(const char *path, const char *text, size_t len)
{
    const char *name = path_base(path), *ext = strrchr(name, '.');
    for (int i = 0; i < LEN(LANGS); i++)
        if (name_listed(LANGS[i].files, name) || (ext && name_listed(LANGS[i].files, ext)))
            return &LANGS[i];
    const char *end = memchr(text, '\n', len);
    if (end)
        len = (size_t)(end - text);
    if (len > 2 && text[0] == '#' && text[1] == '!') { /* #!/usr/bin/env python3 */
        char t[128], *word = NULL, *save = NULL;
        snprintf(t, sizeof t, "%.*s", imin((int)len - 2, (int)sizeof t - 1), text + 2);
        for (char *w = strtok_r(t, " \t\r", &save); w; w = strtok_r(NULL, " \t\r", &save)) {
            word = w;
            if (strcmp(path_base(w), "env") && w[0] != '-')
                break;
        }
        if (word) {
            char k[64];
            snprintf(k, sizeof k, "!%.60s", path_base(word));
            k[strcspn(k, "0123456789.")] = 0;
            for (int i = 0; i < LEN(LANGS); i++)
                if (name_listed(LANGS[i].files, k))
                    return &LANGS[i];
        }
    }
    if (len > 5 && !memcmp(text, "<?xml", 5))
        for (int i = 0; i < LEN(LANGS); i++)
            if (LANGS[i].flags & F_XML)
                return &LANGS[i];
    return NULL;
}

static bool starts(const char *s, int n, int i, const char *t)
{
    int k = t ? (int)strlen(t) : 0;
    return k && k <= n - i && !memcmp(s + i, t, (size_t)k);
}

static int find_str(const char *s, int n, int i, const char *t)
{
    const char *q = i < n ? memmem(s + i, (size_t)(n - i), t, strlen(t)) : NULL;
    return q ? (int)(q - s) : -1;
}

static void paint(uint8_t *at, int a, int b, int c)
{
    if (at && b > a)
        memset(at + a, c, (size_t)(b - a));
}

static bool is_keyword(const Lang *L, const char *s, int n)
{
    char t[40];
    if (n > 30)
        return false;
    t[0] = ' ';
    for (int i = 0; i < n; i++)
        t[i + 1] = (char)(L->flags & F_ICASE ? tolower((unsigned char)s[i]) : s[i]);
    t[n + 1] = ' ';
    t[n + 2] = 0;
    return strstr(L->words, t) != NULL;
}

int syntax_line(const Lang *L, const char *s, int n, int st, uint8_t *at)
{
    paint(at, 0, n, A_TEXT);
    if (n > HL_MAX)
        return ST_NONE;
    int i = 0;
    unsigned fl = L->flags;
    if (st) {
        const char *e = st == ST_COMMENT ? L->bc : st == ST_DQ3 ? "\"\"\"" : st == ST_SQ3 ? "'''" : "`";
        int color = st == ST_COMMENT ? H_COMMENT : H_STRING, q = find_str(s, n, 0, e);
        if (q < 0) {
            paint(at, 0, n, color);
            return st;
        }
        i = q + (int)strlen(e);
        paint(at, 0, i, color);
    } else {
        int k = 0;
        while (k < n && (s[k] == ' ' || s[k] == '\t'))
            k++;
        if ((fl & F_PRE) && k < n && s[k] == '#') {
            int e = k + 1;
            while (e < n && (s[e] == ' ' || isalpha((unsigned char)s[e])) && !(s[e] == ' ' && e > k + 1 && s[e - 1] != ' '))
                e++;
            paint(at, k, e, H_PRE);
            i = e;
            while (e < n && s[e] == ' ')
                e++;
            if (e < n && s[e] == '<' && find_str(s, e, k, "include") >= 0) {
                int q = find_str(s, n, e, ">");
                i = q < 0 ? n : q + 1;
                paint(at, e, i, H_STRING);
            }
        } else if (fl & F_DIFF) {
            int c = starts(s, n, 0, "@@") ? H_PRE
                    : starts(s, n, 0, "+++") || starts(s, n, 0, "---") || starts(s, n, 0, "diff ") ? H_KEYWORD
                    : n && s[0] == '+' ? H_STRING : n && s[0] == '-' ? A_CTRL : A_TEXT;
            paint(at, 0, n, c);
            return ST_NONE;
        } else if (fl & F_MD) {
            if (k < n && s[k] == '#') {
                paint(at, 0, n, H_KEYWORD);
                return ST_NONE;
            }
            if (k + 1 < n && strchr("-*+>", s[k]) && s[k + 1] == ' ')
                paint(at, k, k + 1, H_KEY);
        } else if (fl & F_KEYS) {
            if (k < n && s[k] == '[' && !(fl & F_DOLLAR)) {
                int e = find_str(s, n, k, "]");
                if (e > 0 && !strcmp(L->name, "Config")) {
                    paint(at, k, e + 1, H_PRE);
                    i = e + 1;
                }
            } else {
                while (k + 1 < n && s[k] == '-' && s[k + 1] == ' ')
                    k += 2;
                int e = k;
                while (e < n && !strchr(":=#;\"'{}(", s[e]) && s[e])
                    e++;
                if (e > k && e < n && (s[e] == '=' || (s[e] == ':' && (e + 1 == n || strchr(" \t=", s[e + 1]) || (fl & F_DOLLAR))))) {
                    paint(at, k, e, H_KEY);
                    i = e + 1;
                }
            }
        }
    }
    bool tag = false;
    while (i < n) {
        char c = s[i];
        if (L->bo && starts(s, n, i, L->bo)) {
            int e = find_str(s, n, i + (int)strlen(L->bo), L->bc);
            if (e < 0) {
                paint(at, i, n, H_COMMENT);
                return ST_COMMENT;
            }
            e += (int)strlen(L->bc);
            paint(at, i, e, H_COMMENT);
            i = e;
            continue;
        }
        if ((starts(s, n, i, L->lc) || starts(s, n, i, L->lc2)) &&
            !((fl & F_HASH) && (c == '#' || c == ';') && i > 0 && s[i - 1] != ' ' && s[i - 1] != '\t')) {
            paint(at, i, n, H_COMMENT);
            return ST_NONE;
        }
        if (fl & F_XML) {
            if (c == '<') {
                int e = i + 1;
                while (e < n && (is_word(s[e]) || strchr("/?!:-", s[e])) && s[e])
                    e++;
                paint(at, i, e, H_KEYWORD);
                tag = true;
                i = e;
                continue;
            }
            if (c == '>') {
                paint(at, i, i + 1, H_KEYWORD);
                tag = false;
                i++;
                continue;
            }
            if (c == '&') {
                int e = find_str(s, n, i, ";");
                if (e > 0 && e - i < 12) {
                    paint(at, i, e + 1, H_NUMBER);
                    i = e + 1;
                    continue;
                }
            }
            if (tag && is_word(c)) {
                int e = i;
                while (e < n && (is_word(s[e]) || s[e] == '-' || s[e] == ':'))
                    e++;
                paint(at, i, e, H_KEY);
                i = e;
                continue;
            }
            if (!tag) {
                i++;
                continue;
            }
        }
        if (c && strchr(L->quotes, c) && !((fl & F_KEYS) && i > 0 && is_word(s[i - 1]))) {
            if ((fl & F_TRIPLE) && i + 2 < n && s[i + 1] == c && s[i + 2] == c) {
                const char *t = c == '"' ? "\"\"\"" : "'''";
                int e = find_str(s, n, i + 3, t);
                if (e < 0) {
                    paint(at, i, n, H_STRING);
                    return c == '"' ? ST_DQ3 : ST_SQ3;
                }
                paint(at, i, e + 3, H_STRING);
                i = e + 3;
                continue;
            }
            int e = i + 1;
            while (e < n && s[e] != c)
                e += s[e] == '\\' && !(fl & F_NOESC) ? 2 : 1;
            if (e >= n) {
                if (c == '`' && (fl & F_TICK)) {
                    paint(at, i, n, H_STRING);
                    return ST_TICK;
                }
                if (c == '"')
                    paint(at, i, n, H_STRING);
                i = c == '"' ? n : i + 1; /* a lone ' is an apostrophe */
                continue;
            }
            e++;
            int color = H_STRING;
            if (fl & F_JSON) {
                int k = e;
                while (k < n && (s[k] == ' ' || s[k] == '\t'))
                    k++;
                if (k < n && s[k] == ':')
                    color = H_KEY;
            }
            paint(at, i, e, color);
            i = e;
            continue;
        }
        if (c == '$' && (fl & F_DOLLAR) && i + 1 < n) {
            int e = i + 1;
            if (s[e] == '{' || (s[e] == '(' && (fl & F_KEYS))) {
                int q = find_str(s, n, e, s[e] == '{' ? "}" : ")");
                e = q < 0 ? n : q + 1;
            } else if (is_word(s[e])) {
                while (e < n && is_word(s[e]))
                    e++;
            } else if (strchr("@#?$!*<^", s[e]) && s[e]) {
                e++;
            }
            paint(at, i, e, H_KEY);
            i = e;
            continue;
        }
        if (is_word(c)) {
            int e = i;
            bool num = isdigit((unsigned char)c);
            while (e < n && (is_word(s[e]) || (num && s[e] == '.')))
                e++;
            if (at && !(fl & F_MD))
                paint(at, i, e, num ? H_NUMBER : is_keyword(L, s + i, e - i) ? H_KEYWORD : A_TEXT);
            i = e;
            continue;
        }
        i++;
    }
    return ST_NONE;
}
