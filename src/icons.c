#include "icons.h"

#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "dckit.h"

/* The numbers are the same in the versions 2 and 3 of Nerd Fonts. */
static const struct { const char *icon; int role; const char *ext; } kinds[] = {
    {"\xef\x87\x85", DK_S8, "png jpg jpeg gif webp bmp svg ico tif tiff psd xcf heic avif"},
    {"\xef\x87\x87", DK_S4, "mp3 flac ogg opus wav m4a aac wma mid"},
    {"\xef\x87\x88", DK_S4, "mp4 mkv avi mov webm mpg mpeg wmv"},
    {"\xef\x87\x86", DK_WARN, "zip tar gz tgz bz2 xz zst 7z rar jar deb rpm iso txz tbz2 tzst"},
    {"\xef\x87\x81", DK_BAD, "pdf ps djvu"},
    {"\xef\x87\x82", DK_S3, "doc docx odt rtf epub"},
    {"\xef\x87\x83", DK_GOOD, "xls xlsx ods csv tsv"},
    {"\xef\x87\x84", DK_S6, "ppt pptx odp"},
    {"\xef\x87\x80", DK_S5, "db sqlite sqlite3 sql"},
    {"\xee\x98\x9e", DK_S3, "c"},
    {"\xef\x83\xbd", DK_S4, "h hpp hh"},
    {"\xee\x98\x9d", DK_S3, "cpp cc cxx"},
    {"\xee\x9c\xbc", DK_S5, "py"},
    {"\xee\x9d\x8e", DK_S5, "js mjs cjs"},
    {"\xee\x98\xa8", DK_S3, "ts tsx"},
    {"\xee\x98\x8b", DK_S5, "json jsonl"},
    {"\xee\x9c\xb6", DK_S6, "html htm xml"},
    {"\xee\x9d\x89", DK_S3, "css scss"},
    {"\xee\x9c\xbe", DK_S1, "md markdown"},
    {"\xee\x9e\xa8", DK_S6, "rs"},
    {"\xee\x98\xa7", DK_S1, "go"},
    {"\xee\x9c\xb8", DK_BAD, "java"},
    {"\xee\x9c\xbd", DK_S4, "php"},
    {"\xee\x9c\xb9", DK_BAD, "rb"},
    {"\xee\x98\xa0", DK_S3, "lua"},
    {"\xef\x84\xa0", DK_GOOD, "sh bash zsh fish ps1 bat cmd"},
    {"\xef\x80\x93", DK_DIM, "conf cfg ini toml yaml yml config env service"},
    {"\xef\x80\xa3", DK_WARN, "lock key pem gpg"},
    {"\xef\x85\x9c", DK_DIM, "txt log text"},
};

static bool has(const char *list, const char *word)
{
    size_t n = strlen(word);
    for (const char *s = list; *s; s += strspn(s, " ")) {
        size_t k = strcspn(s, " ");
        if (k == n && strncasecmp(s, word, n) == 0)
            return true;
        s += k;
    }
    return false;
}

const char *icon_for(const Entry *e, int *role)
{
    const char *name = path_base(e->name), *ext = path_ext(name);
    *role = DK_ACCENT;
    if (e->broken) {
        *role = DK_BAD;
        return "\xef\x84\xa7";
    }
    if (e->dir) {
        if (strcmp(name, ".git") == 0) {
            *role = DK_S6;
            return "\xee\x9c\x82";
        }
        return e->opened ? "\xef\x81\xbc" : "\xef\x81\xbb";
    }
    if (strncmp(name, ".git", 4) == 0) {
        *role = DK_S6;
        return "\xee\x9c\x82";
    }
    if (strcasecmp(name, "makefile") == 0 || strcasecmp(name, "dockerfile") == 0 || strcasecmp(name, "cmakelists.txt") == 0) {
        *role = DK_S6;
        return "\xef\x82\xad";
    }
    for (int i = 0; *ext && i < LEN(kinds); i++)
        if (has(kinds[i].ext, ext)) {
            *role = kinds[i].role;
            return kinds[i].icon;
        }
    if (!*ext && S_ISREG(e->mode) && e->mode & 0111) {
        *role = DK_GOOD;
        return "\xef\x82\x85";
    }
    *role = DK_DIM;
    return "\xef\x85\x9b";
}
