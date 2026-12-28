#include "icons.h"

#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "dckit.h"

/* words: extensions or names in lower case, with spaces between them. */
typedef struct { const char *icon; int role; const char *words; } Icon;

static const Icon kinds[] = {
    {"\uf1c5", DK_S8, "png jpg jpeg gif webp bmp svg ico tif tiff psd xcf heic avif"},
    {"\uf1c7", DK_S4, "mp3 flac ogg oga opus wav m4a aac wma mid aif aiff"},
    {"\uf03a", DK_S4, "m3u m3u8 pls"},
    {"\uf1c8", DK_S4, "mp4 mkv avi mov webm mpg mpeg wmv"},
    {"\uf1c6", DK_WARN, "zip tar gz tgz bz2 xz zst 7z rar jar deb rpm txz tbz2 tzst whl"},
    {"\uf0a0", DK_WARN, "iso img vdi vmdk qcow2 vhdx"},
    {"\uf1c1", DK_BAD, "pdf ps djvu"},
    {"\uf02d", DK_BAD, "epub mobi azw3"},
    {"\uf1c2", DK_S3, "doc docx odt rtf"},
    {"\uf1c3", DK_GOOD, "xls xlsx ods"},
    {"\uf0ce", DK_GOOD, "csv tsv parquet"},
    {"\uf1c4", DK_S6, "ppt pptx odp"},
    {"\uf1c0", DK_S5, "db sqlite sqlite3 sql"},
    {"\ue61e", DK_S3, "c"},
    {"\uf0fd", DK_S4, "h hpp hh hxx"},
    {"\ue61d", DK_S3, "cpp cc cxx"},
    {"\ue73c", DK_S5, "py pyi pyw"},
    {"\uf02d", DK_S6, "ipynb"},
    {"\ue74e", DK_S5, "js mjs cjs"},
    {"\ue628", DK_S3, "ts mts"},
    {"\ue625", DK_S6, "jsx tsx"},
    {"\ue60b", DK_S5, "json jsonl ndjson geojson"},
    {"\ue736", DK_S6, "html htm xhtml"},
    {"\ue619", DK_S6, "xml xsl xsd plist"},
    {"\ue749", DK_S3, "css less"},
    {"\ue74b", DK_S4, "scss sass"},
    {"\ue6a0", DK_GOOD, "vue"},
    {"\ue697", DK_S6, "svelte"},
    {"\ue73e", DK_S1, "md markdown"},
    {"\ue7a8", DK_S6, "rs"},
    {"\ue627", DK_S1, "go"},
    {"\ue738", DK_BAD, "java class"},
    {"\ue634", DK_S4, "kt kts"},
    {"\ue755", DK_S6, "swift"},
    {"\ue737", DK_BAD, "scala"},
    {"\ue73d", DK_S4, "php"},
    {"\ue739", DK_BAD, "rb erb"},
    {"\ue769", DK_S3, "pl pm"},
    {"\ue620", DK_S3, "lua"},
    {"\ue62b", DK_GOOD, "vim"},
    {"\ue61f", DK_S4, "hs"},
    {"\ue62d", DK_S4, "ex exs"},
    {"\ue68a", DK_S3, "r"},
    {"\ue624", DK_S4, "jl"},
    {"\ue64c", DK_S1, "dart"},
    {"\ue648", DK_GOOD, "cs"},
    {"\ue6a9", DK_S5, "zig"},
    {"\ue677", DK_S5, "nim"},
    {"\ue67a", DK_S6, "ml mli"},
    {"\ue768", DK_GOOD, "clj cljs edn"},
    {"\ue6ab", DK_BAD, "asm s"},
    {"\ue69a", DK_S4, "tf tfvars"},
    {"\ue69b", DK_GOOD, "tex bib cls sty"},
    {"\uf120", DK_GOOD, "sh bash zsh fish ps1 bat cmd awk"},
    {"\uf17a", DK_S3, "exe dll msi lnk"},
    {"\uf17b", DK_GOOD, "apk"},
    {"\uf013", DK_DIM, "conf cfg ini toml yaml yml config env service desktop"},
    {"\uf023", DK_WARN, "lock gpg asc"},
    {"\uf084", DK_WARN, "key pem crt cer pub p12"},
    {"\uf031", DK_S8, "ttf otf woff woff2"},
    {"\ue728", DK_S6, "diff patch"},
    {"\uf076", DK_S4, "torrent"},
    {"\uf073", DK_S3, "ics"},
    {"\uf0e0", DK_S3, "eml mbox"},
    {"\uf0e8", DK_S6, "pcap pcapng"},
    {"\uf085", DK_DIM, "o a so ko pyc"},
    {"\uf1da", DK_DIM, "bak old orig swp tmp"},
    {"\uf03a", DK_DIM, "log"},
    {"\uf15c", DK_DIM, "txt text"},
};

static const Icon names[] = {
    {"\ue702", DK_S6, ".gitignore .gitattributes .gitmodules .gitconfig"},
    {"\uf0ad", DK_S6, "makefile cmakelists.txt meson.build build.ninja justfile configure"},
    {"\ue7b0", DK_S3, "dockerfile containerfile docker-compose.yml compose.yaml compose.yml .dockerignore"},
    {"\ue71e", DK_BAD, "package.json package-lock.json .npmrc"},
    {"\ue7a8", DK_S6, "cargo.toml cargo.lock"},
    {"\ue627", DK_S1, "go.mod go.sum"},
    {"\ue73c", DK_S5, "requirements.txt pyproject.toml"},
    {"\uf05a", DK_S1, "readme readme.md readme.txt"},
    {"\uf24e", DK_S5, "license license.md license.txt copying"},
    {"\uf120", DK_GOOD, ".bashrc .zshrc .profile .bash_profile .bash_history"},
    {"\ue62b", DK_GOOD, ".vimrc"},
    {"\uf023", DK_WARN, ".env"},
};

static const Icon folders[] = {
    {"\uf09b", DK_S6, ".github"},
    {"\ue702", DK_S6, ".git"},
    {"\ue71e", DK_BAD, "node_modules"},
    {"\uf013", DK_DIM, ".config etc config conf"},
    {"\uf121", DK_S3, "src source lib include code projects repos"},
    {"\uf0c3", DK_GOOD, "test tests spec"},
    {"\uf02d", DK_S1, "doc docs documents man"},
    {"\uf019", DK_GOOD, "downloads"},
    {"\uf03e", DK_S8, "pictures photos images img screenshots icons"},
    {"\uf001", DK_S4, "music"},
    {"\uf008", DK_S4, "videos movies"},
    {"\uf108", DK_S3, "desktop"},
    {"\uf1b3", DK_S6, "build dist target out vendor packages"},
    {"\uf120", DK_GOOD, "bin sbin scripts"},
    {"\uf1f8", DK_DIM, "trash .trash"},
    {"\uf0a0", DK_DIM, "mnt media dev"},
    {"\uf015", DK_ACCENT, "home"},
    {"\uf084", DK_WARN, ".ssh .gnupg"},
    {"\uf1e0", DK_S8, "public shared templates"},
    {"\uf1da", DK_DIM, ".cache tmp backup backups"},
    {"\uf11b", DK_S5, "games"},
};

static const Icon programs[] = {
    {"\uf120", DK_ACCENT, "shell bash zsh fish sh"},
    {"\uf044", DK_S1, "dcedit nano micro ed editor"},
    {"\uf02d", DK_S5, "dcnotes"},
    {"\uf0ae", DK_S3, "dcboard"},
    {"\ue60b", DK_S5, "dcjson jq"},
    {"\uf001", DK_S4, "dcamp cmus mpd mpv"},
    {"\uf080", DK_GOOD, "dctop top htop btop"},
    {"\uf0e4", DK_S8, "dcmon nvtop iotop"},
    {"\uf0e8", DK_S6, "dcprobe tcpdump tshark"},
    {"\ue7b0", DK_S3, "dcdocker docker podman"},
    {"\uf09e", DK_S6, "dcrss newsboat"},
    {"\uf201", DK_GOOD, "dcfolio dccroxter"},
    {"\uf0ac", DK_BAD, "dcwar lynx w3m links curl wget"},
    {"\uf11b", DK_S5, "dcgame"},
    {"\uf186", DK_S4, "dcsaver"},
    {"\uf17a", DK_S3, "dc96"},
    {"\uf0ed", DK_S1, "dcinstall apt dnf pacman"},
    {"\ue62b", DK_GOOD, "vim vi nvim"},
    {"\ue702", DK_S6, "git tig lazygit"},
    {"\ue73c", DK_S5, "python python3 ipython"},
    {"\ue718", DK_GOOD, "node"},
    {"\ue71e", DK_BAD, "npm yarn pnpm"},
    {"\ue7a8", DK_S6, "cargo rustc"},
    {"\uf0ad", DK_S6, "make ninja cmake gcc cc gdb"},
    {"\uf233", DK_S8, "ssh mosh sftp"},
    {"\uf009", DK_S2, "tmux screen dcos"},
    {"\uf02d", DK_S1, "man less more"},
    {"\uf07b", DK_ACCENT, "mc ranger nnn lf"},
    {"\uf1c0", DK_S5, "psql mysql sqlite3 redis-cli"},
};

const char *const ends_name[ENDS] = {"round", "slant", "arrow", "plain"};
const uint32_t ends_icon[ENDS][2] = {{0xE0B6, 0xE0B4}, {0xE0BA, 0xE0BC}, {0xE0B2, 0xE0B0}, {0, 0}};

static bool on;

void icons_use(bool yes) { on = yes; }
bool icons_on(void) { return on; }
const char *icon_or(const char *icon, const char *plain) { return on ? icon : plain; }

static const Icon *find(const Icon *list, int count, const char *word)
{
    size_t n = strlen(word);
    if (!n || strchr(word, ' '))
        return NULL;
    for (int i = 0; i < count; i++)
        for (const char *s = list[i].words; *s; s += strspn(s, " ")) {
            size_t k = strcspn(s, " ");
            if (k == n && strncasecmp(s, word, n) == 0)
                return &list[i];
            s += k;
        }
    return NULL;
}

const char *icon_for(const Entry *e, int *role)
{
    const char *name = path_base(e->name);
    const Icon *found;
    *role = DK_ACCENT;
    if (e->broken) {
        *role = DK_BAD;
        return "\uf127";
    }
    if (e->dir) {
        if ((found = find(folders, LEN(folders), name))) {
            *role = found->role;
            return found->icon;
        }
        return e->opened ? I_OPENED : I_FOLDER;
    }
    if (S_ISREG(e->mode) && !(e->mode & 0444)) {
        *role = DK_WARN;
        return "\uf023";
    }
    if ((found = find(names, LEN(names), name)) || (found = find(kinds, LEN(kinds), path_ext(name)))) {
        *role = found->role;
        return found->icon;
    }
    if (S_ISREG(e->mode) && e->mode & 0111) {
        *role = DK_GOOD;
        return "\uf085";
    }
    *role = DK_DIM;
    return I_FILE;
}

const char *icon_app(const char *name, int *role)
{
    const Icon *found = find(programs, LEN(programs), name);
    if (found)
        *role = found->role;
    return found ? found->icon : NULL;
}

const char *icon_battery(int left)
{
    static const char *const steps[] = {"\uf244", "\uf243", "\uf242", "\uf241", "\uf240"};
    return steps[iclamp((left + 12) / 25, 0, 4)];
}
