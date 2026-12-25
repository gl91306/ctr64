#include "rom_title.h"
#include "dd_disk.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Display names: a table of well-known games by the two-letter game id of the ROM header
 * (bytes 0x3C-0x3D; 0x3B is the media type, 0x3E the region, 0x3F the revision). Unknown games
 * use a No-Intro style file name ("Name (Region) (Rev 1).z64") if the file has one, else the
 * header's internal name in title case. */

static const struct {
    char id[3];
    const char *title;
    /* words of the game's own internal names (header 0x20, letters and digits only, any region),
     * '|' between alternatives: a ROM with this id but none of them in its name is a hack (Smash
     * Remix keeps Super Smash Bros.' id) and is listed under its own name */
    const char *names;
} k_games[] = {
    {"SM", "Super Mario 64", "MARIO64"},
    {"ZL", "The Legend of Zelda: Ocarina of Time", "ZELDA"},
    {"ZS", "The Legend of Zelda: Majora's Mask", "ZELDA|MUJURA"},
    {"KT", "Mario Kart 64", "MARIOKART"},
    {"AL", "Super Smash Bros.", "SMASHBROTHERS|DAIRANTOU"},
    {"MQ", "Paper Mario", "PAPERMARIO|MARIOSTORY"},
    {"GE", "GoldenEye 007", "GOLDENEYE"},
    {"PD", "Perfect Dark", "PERFECTDARK"},
    {"BK", "Banjo-Kazooie", "BANJO"},
    {"B7", "Banjo-Tooie", "BANJO"},
    {"DY", "Diddy Kong Racing", "DIDDY"},
    {"DO", "Donkey Kong 64", "DONKEYKONG"},
    {"D6", "Densha de GO! 64", "GO64"},
    {"FZ", "F-Zero X", "FZERO"},
    {"YS", "Yoshi's Story", "YOSHI"},
    {"K4", "Kirby 64: The Crystal Shards", "KIRBY"},
    {"FU", "Conker's Bad Fur Day", "CONKER"},
    {"WR", "Wave Race 64", "WAVERACE"},
    {"FX", "Star Fox 64", "STARFOX|LYLATWARS"},
    {"TE", "1080\xC2\xB0 Snowboarding", "1080"},
    {"PF", "Pok\xC3\xA9mon Snap", "SNAP"},
    {"PO", "Pok\xC3\xA9mon Stadium", "STADIUM"},
    {"P3", "Pok\xC3\xA9mon Stadium 2", "STADIUM"},
    {"M8", "Mario Tennis", "TENNIS"},
    {"MF", "Mario Golf", "GOLF"},
    {"MW", "Mario Party 2", "MARIOPARTY"},
    {"MV", "Mario Party 3", "MARIOPARTY"},
    {"PW", "Pilotwings 64", "PILOTWINGS"},
    {"MX", "Excitebike 64", "EXCITEBIKE"},
    {"JF", "Jet Force Gemini", "JETFORCE"},
    {"BC", "Blast Corps", "BLASTCORPS|BLASTDOZER"},
    {"N6", "Dr. Mario 64", "DRMARIO"},
    {"SW", "Star Wars: Shadows of the Empire", "SHADOW"},
    {"RS", "Star Wars: Rogue Squadron", "ROGUE"},
};

static const char *region_name(char c)
{
    switch (c) {
    case 'E': return "USA";
    case 'J': return "Japan";
    case 'P': case 'X': case 'Y': return "Europe";
    case 'D': return "Germany";
    case 'F': return "France";
    case 'I': return "Italy";
    case 'S': return "Spain";
    case 'U': return "Australia";
    default: return NULL;
    }
}

/* "Legend of Zelda, The - Ocarina of Time (USA) (Rev 2).z64" -> "The Legend of Zelda: Ocarina of
 * Time" and "USA, Rev 2"; false if the name has no " (" tag (not a No-Intro style name) */
static bool from_file(const char *file, char *title, size_t tn, char *tags, size_t gn)
{
    char t[128];
    snprintf(t, sizeof(t), "%s", file);
    char *dot = strrchr(t, '.');
    if (dot)
        *dot = 0;
    char *par = strstr(t, " (");
    if (!par)
        return false;
    /* tags */
    size_t n = 0;
    for (char *p = par; *p && n + 3 < gn;) {
        if (*p == '(' || *p == ')' || *p == '[' || *p == ']' || (*p == ' ' && n == 0)) {
            p++;
            continue;
        }
        if (*p == ' ' && p[1] == '(') {
            tags[n++] = ',';
            tags[n++] = ' ';
            p += 2;
            continue;
        }
        tags[n++] = *p++;
    }
    tags[n] = 0;
    *par = 0;
    /* "Name, The - Sub" -> "The Name: Sub" */
    char *dash = strstr(t, " - ");
    char sub[96] = "";
    if (dash) {
        snprintf(sub, sizeof(sub), "%s", dash + 3);
        *dash = 0;
    }
    size_t l = strlen(t);
    if (l > 5 && !strcmp(t + l - 5, ", The")) {
        t[l - 5] = 0;
        snprintf(title, tn, "The %s%s%s", t, sub[0] ? ": " : "", sub);
    } else {
        snprintf(title, tn, "%s%s%s", t, sub[0] ? ": " : "", sub);
    }
    return true;
}

/* Japanese headers spell names in half-width katakana (JIS X 0201, 0xA6-0xDF), which the
 * menu font has no letters for: written in upper-case romaji instead ("\xC3\xDE\xDD\xBC\xAC" ->
 * "DENSHA"). Other bytes above 0x7F are dropped. */
static void header_ascii(const unsigned char *src, int n, char *out, size_t on)
{
    static const char *const kana[0xDE - 0xA6] = {
        "WO", "a", "i", "u", "e", "o", "ya", "yu", "yo", "tsu", "-", /* A6-B0: small kana, long mark */
        "A", "I", "U", "E", "O", "KA", "KI", "KU", "KE", "KO", "SA", "SHI", "SU", "SE", "SO",
        "TA", "CHI", "TSU", "TE", "TO", "NA", "NI", "NU", "NE", "NO", "HA", "HI", "FU", "HE", "HO",
        "MA", "MI", "MU", "ME", "MO", "YA", "YU", "YO", "RA", "RI", "RU", "RE", "RO", "WA", "N"};
    size_t k = 0;
    bool sokuon = false; /* small tsu: double the next consonant */
    size_t last = 0;     /* where the last syllable starts, and its kana */
    unsigned lastc = 0;
    for (int i = 0; i < n && k + 4 < on; i++) {
        const unsigned c = src[i];
        if (c < 0x80) {
            out[k++] = (char)c;
            lastc = 0;
            continue;
        }
        if (c < 0xA6 || c > 0xDF)
            continue;
        if (c == 0xDE || c == 0xDF) { /* (han)dakuten: voice the syllable just written */
            static const char *const dak[] = {"GA", "GI", "GU", "GE", "GO", "ZA", "JI", "ZU", "ZE", "ZO",
                                              "DA", "JI", "ZU", "DE", "DO"}; /* KA-TO */
            static const char *const hd[] = {"BA", "BI", "BU", "BE", "BO"}, *const hp[] = {"PA", "PI", "PU", "PE", "PO"};
            const char *v = NULL;
            if (c == 0xDE && lastc >= 0xB6 && lastc <= 0xC4)
                v = dak[lastc - 0xB6];
            else if (lastc >= 0xCA && lastc <= 0xCE)
                v = (c == 0xDE ? hd : hp)[lastc - 0xCA];
            else if (c == 0xDE && lastc == 0xB3)
                v = "VU";
            if (v) {
                k = last;
                while (*v && k + 1 < on)
                    out[k++] = *v++;
            }
            lastc = 0;
            continue;
        }
        const char *r = kana[c - 0xA6];
        if (c == 0xAF) { /* small tsu */
            sokuon = true;
            continue;
        }
        if (c >= 0xAC && c <= 0xAE && k >= 2 && out[k - 1] == 'I') { /* KI + small YA -> KYA, SHI + YA -> SHA */
            const bool palatal = (k >= 3 && (!strncmp(&out[k - 3], "SHI", 3) || !strncmp(&out[k - 3], "CHI", 3))) ||
                                 out[k - 2] == 'J';
            k--;
            if (!palatal)
                out[k++] = 'Y';
            out[k++] = (char)toupper((unsigned char)r[1]);
            continue;
        }
        if (sokuon && r[0] && !strchr("AIUEOaiueo-", r[0]))
            out[k++] = r[0] == 'C' ? 'T' : r[0];
        sokuon = false;
        last = k;
        lastc = c;
        for (const char *q = r; *q && k + 1 < on; q++)
            out[k++] = (char)toupper((unsigned char)*q);
    }
    out[k] = 0;
}

/* "SUPER MARIO 64  " -> "Super Mario 64"; short all-capital words (CPU, NBA) stay as they are */
static void from_header(const unsigned char *h, char *title, size_t tn)
{
    char raw[64];
    header_ascii(h + 0x20, 20, raw, sizeof(raw));
    for (int i = (int)strlen(raw) - 1; i >= 0 && raw[i] == ' '; i--)
        raw[i] = 0;
    size_t n = 0;
    bool start = true;
    for (const char *p = raw; *p && n + 1 < tn;) {
        const char *e = p;
        while (*e && *e != ' ')
            e++;
        const size_t wl = (size_t)(e - p);
        const bool small = !start && ((wl == 2 && !strncmp(p, "OF", 2)) ||
                                      (wl == 3 && (!strncmp(p, "THE", 3) || !strncmp(p, "AND", 3))));
        for (size_t i = 0; i < wl && n + 1 < tn; i++) {
            char c = p[i];
            if (small || (wl > 3 && i > 0 && p[i - 1] != '-'))
                c = (char)tolower((unsigned char)c);
            title[n++] = c;
        }
        start = false;
        p = e;
        while (*p == ' ' && n + 1 < tn) {
            title[n++] = ' ';
            p++;
        }
    }
    title[n] = 0;
}

/* the header's internal name (letters and digits, upper case) contains one of names */
/* Known dumps: the header checksums (0x10-0x17, CRC1 CRC2) of every ROM in the core's ROM catalog
 * (mupen64plus.ini, built into the core as `inifile`: ~3200 entries, retail games plus known
 * translations and fixes). A hack that changes the first megabyte of the game must fix these
 * checksums or the boot code refuses it, so a ROM with a well-known game's ID but checksums that are
 * not in the catalog is a hack even when it kept the internal name (TTYD64 is "PAPER MARIO"). */
extern char inifile[];
static uint64_t *g_known;
static int g_known_n = -1;

static int cmp_u64(const void *a, const void *b)
{
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static bool crc_known(const unsigned char *h)
{
    if (g_known_n < 0) { /* first call: collect and sort the catalog's "CRC=XXXXXXXX YYYYYYYY" lines */
        g_known_n = 0;
        int cap = 0;
        for (const char *p = inifile; (p = strstr(p, "\nCRC=")) != NULL; p += 5) {
            char *e;
            const unsigned long a = strtoul(p + 5, &e, 16);
            if (e != p + 13 || *e != ' ')
                continue;
            const unsigned long b = strtoul(e + 1, &e, 16);
            if (g_known_n == cap) {
                cap = cap ? cap * 2 : 4096;
                uint64_t *n = realloc(g_known, (size_t)cap * sizeof(*n));
                if (!n)
                    break;
                g_known = n;
            }
            g_known[g_known_n++] = (uint64_t)a << 32 | (uint32_t)b;
        }
        qsort(g_known, (size_t)g_known_n, sizeof(*g_known), cmp_u64);
    }
    if (g_known_n == 0)
        return true; /* no catalog: cannot tell */
    const uint64_t k = (uint64_t)h[0x10] << 56 | (uint64_t)h[0x11] << 48 | (uint64_t)h[0x12] << 40 |
                       (uint64_t)h[0x13] << 32 | (uint64_t)h[0x14] << 24 | (uint64_t)h[0x15] << 16 |
                       (uint64_t)h[0x16] << 8 | h[0x17];
    return bsearch(&k, g_known, (size_t)g_known_n, sizeof(*g_known), cmp_u64) != NULL;
}

static bool internal_name_matches(const unsigned char *h, const char *names)
{
    char n[24];
    size_t k = 0;
    for (int i = 0x20; i < 0x34 && k + 1 < sizeof(n); i++)
        if (isalnum(h[i]))
            n[k++] = (char)toupper(h[i]);
    n[k] = 0;
    if (!k)
        return true; /* no name to go by */
    for (const char *p = names; *p;) {
        const char *e = strchr(p, '|');
        const size_t l = e ? (size_t)(e - p) : strlen(p);
        char w[24];
        snprintf(w, sizeof(w), "%.*s", (int)l, p);
        if (strstr(n, w))
            return true;
        p += l + (e ? 1 : 0);
    }
    return false;
}

/* Both Ocarina of Time games on the GameCube disc call themselves revision 15; h: a ROM header, big endian */
static bool is_master_quest(const unsigned char *h)
{
    static const unsigned char crc[][4] = {{0xF0, 0x34, 0x00, 0x1A}, {0x1D, 0x41, 0x36, 0xF3}, {0xF4, 0x3B, 0x45, 0xBA}};
    for (unsigned i = 0; i < sizeof(crc) / sizeof(crc[0]); i++)
        if (!memcmp(h + 0x10, crc[i], 4))
            return true;
    return false;
}

void rom_title_from_header(const unsigned char hdr[64], const char *file, char *title, size_t tn, char *tags, size_t gn)
{
    unsigned char h[64];
    if (hdr[0] == 0x37 && hdr[1] == 0x80) /* .v64: 16-bit swapped */
        for (int i = 0; i < 64; i++)
            h[i] = hdr[i ^ 1];
    else if (hdr[0] == 0x40 && hdr[1] == 0x12) /* .n64: 32-bit little endian */
        for (int i = 0; i < 64; i++)
            h[i] = hdr[(i & ~3) | (3 - (i & 3))];
    else
        memcpy(h, hdr, 64);
    title[0] = tags[0] = 0;
    const char id[3] = {(char)h[0x3C], (char)h[0x3D], 0};
    for (unsigned i = 0; i < sizeof(k_games) / sizeof(k_games[0]); i++)
        if (!strcmp(id, k_games[i].id)) {
            if (!internal_name_matches(h, k_games[i].names)) { /* a hack: listed by its own name */
                from_header(h, title, tn);
                if (title[0]) {
                    snprintf(tags, gn, "%s hack", k_games[i].title);
                    return;
                }
            }
            if (file && !crc_known(h)) { /* a hack with the game's own name: listed by its file name */
                char ft[16];
                if (!from_file(file, title, tn, ft, sizeof(ft))) {
                    snprintf(title, tn, "%s", file);
                    char *dot = strrchr(title, '.');
                    if (dot)
                        *dot = 0;
                }
                snprintf(tags, gn, "%s hack", k_games[i].title);
                return;
            }
            snprintf(title, tn, "%s", k_games[i].title);
            const char *r = region_name((char)h[0x3E]);
            if (is_master_quest(h)) {
                snprintf(title, tn, "The Legend of Zelda: Master Quest"); /* the whole name does not fit the list */
                snprintf(tags, gn, "%s", r ? r : "");
                return;
            }
            if (!strcmp(id, "ZL") && h[0x3F] == 15 && r) {
                snprintf(tags, gn, "%s, GameCube", r);
                return;
            }
            if (h[0x3F] && r)
                snprintf(tags, gn, "%s, Rev %d", r, h[0x3F]);
            else if (r)
                snprintf(tags, gn, "%s", r);
            return;
        }
    if (file && from_file(file, title, tn, tags, gn))
        return;
    from_header(h, title, tn);
    if (!title[0] && file) {
        snprintf(title, tn, "%s", file);
        char *dot = strrchr(title, '.');
        if (dot)
            *dot = 0;
    }
}

/* iQue games (China) have an empty header: no name, no ID, no checksums. The first three
 * instructions of the game (ROM 0x1000: where its memory to clear starts and how much) differ in all
 * of them. The IDs are the cartridge's with region C, which no cartridge has: for the box art. */
static const struct {
    uint32_t code[3];
    char id[5];
} k_ique[] = {
    {{0x3c088004, 0x35086980, 0x34099720}, "NAFC"}, /* Animal Crossing */
    {{0x3c088007, 0x3508f7e0, 0x3c09000d}, "NRZC"}, /* Custom Robo */
    {{0x3c088001, 0x350818e0, 0x3c090001}, "NN6C"}, /* Dr. Mario 64 */
    {{0x3c08800d, 0x3508c090, 0x3c090002}, "NMXC"}, /* Excitebike 64 */
    {{0x3c08800c, 0x3508b4c0, 0x3c090002}, "NFZC"}, /* F-Zero X */
    {{0x3c08800f, 0x35083b50, 0x3c09000a}, "NKTC"}, /* Mario Kart 64 */
    {{0x3c08800a, 0x25089170, 0x3c090004}, "NMQC"}, /* Paper Mario */
    {{0x3c088007, 0x25089140, 0x3c090004}, "NGUC"}, /* Sin and Punishment */
    {{0x3c08800d, 0x3508c6f0, 0x3c090009}, "NFXC"}, /* Star Fox 64 */
    {{0x3c088031, 0x3508f1b0, 0x3c090003}, "NSMC"}, /* Super Mario 64 */
    {{0x3c088004, 0x35080950, 0x3c090006}, "NALC"}, /* Super Smash Bros. */
    {{0x3c088000, 0x3508aba0, 0x340984a0}, "NZLC"}, /* Ocarina of Time, China */
    {{0x3c088000, 0x3508a640, 0x340984b0}, "NZLC"}, /* Ocarina of Time, Taiwan */
    {{0x3c08800e, 0x3508e3d0, 0x3c09000e}, "NWRC"}, /* Wave Race 64 */
    {{0x3c08800c, 0x35086160, 0x3c090006}, "NYSC"}, /* Yoshi's Story */
};

/* a byte of the ROM file at i, whatever its byte order (first: the file's first byte) */
static int ordered(int first, int i)
{
    return first == 0x37 ? i ^ 1 : first == 0x40 ? i ^ 3 : i;
}

static const char *ique_id(const unsigned char h[64], const unsigned char code[12])
{
    for (int i = 0x20; i < 64; i++)
        if (h[i])
            return NULL;
    uint32_t c[3] = {0, 0, 0};
    for (int i = 0; i < 12; i++)
        c[i / 4] = c[i / 4] << 8 | code[ordered(h[0], i)];
    for (unsigned i = 0; i < sizeof(k_ique) / sizeof(k_ique[0]); i++)
        if (!memcmp(c, k_ique[i].code, sizeof(c)))
            return k_ique[i].id;
    return NULL;
}

/* 64DD disks: the code in their disk ID. Two have none of their own; their game's first instructions
 * (block 24) tell which they are, the ID here is for the box art. */
static const struct {
    char id[5];
    uint32_t code[2];
    const char *title;
} k_disks[] = {
    {"D64J", {0x3c08804b, 0x3c090003}, "Super Mario 64: Disk Version"},
    {"DMPT", {0x3c08800e, 0x3c090005}, "Mario Artist: Paint Studio (Beta)"},
    {"DEZA", {0}, "Dezaemon DD"},
    {"DKDJ", {0}, "Doshin the Giant"},
    {"DKIJ", {0}, "Doshin the Giant (Demo)"},
    {"DKKJ", {0}, "Doshin the Giant: Tinkling Toddler Liberation Front!"},
    {"DMBJ", {0}, "Mario Artist: Communication Kit"},
    {"DMGJ", {0}, "Mario Artist: Polygon Studio"},
    {"DMPJ", {0}, "Mario Artist: Paint Studio"},
    {"DMTJ", {0}, "Mario Artist: Talent Studio"},
    {"DPGJ", {0}, "Japan Pro Golf Tour 64"},
    {"DRDJ", {0}, "Randnet Disk"},
    {"DSCJ", {0}, "SimCity 64"},
    {"EFZJ", {0}, "F-Zero X: Expansion Kit"},
};

/* the disk's title (NULL: not a known one); its ID and version to info */
static const char *disk_title(const char *path, DdInfo *info)
{
    unsigned char b[8] = {0};
    uint32_t code[2];
    const bool named = dd_read_info(path, info) && info->id[0] && strcmp(info->id, "TEST");
    FILE *f = named ? NULL : fopen(path, "rb");
    if (f) {
        if (fseek(f, 24 * 0x4D08, SEEK_SET) || fread(b, 1, sizeof(b), f) != sizeof(b))
            memset(b, 0, sizeof(b));
        fclose(f);
    }
    for (int i = 0; i < 2; i++)
        code[i] = (uint32_t)b[i * 4] << 24 | b[i * 4 + 1] << 16 | b[i * 4 + 2] << 8 | b[i * 4 + 3];
    for (unsigned i = 0; i < sizeof(k_disks) / sizeof(k_disks[0]); i++)
        if (named ? !memcmp(info->id, k_disks[i].id, 3) && !k_disks[i].code[0]
                  : k_disks[i].code[0] && !memcmp(code, k_disks[i].code, sizeof(code))) {
            snprintf(info->id, sizeof(info->id), "%s", named ? info->id : k_disks[i].id);
            return k_disks[i].title;
        }
    return NULL;
}

void rom_title_read(const char *path, char *title, size_t tn, char *tags, size_t gn)
{
    rom_title_read_id(path, title, tn, tags, gn, NULL);
}

void rom_title_read_id(const char *path, char *title, size_t tn, char *tags, size_t gn, char id[5])
{
    unsigned char h[64] = {0}, code[12];
    const char *ique = NULL;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (dd_is_disk_name(base)) {
        char t[24] = "";
        DdInfo info;
        const char *known = disk_title(path, &info);
        if (known) {
            snprintf(title, tn, "%s", known);
            snprintf(tags, gn, info.id[3] == 'J' && info.version ? "64DD, Rev %d" : "64DD", info.version);
            if (id)
                snprintf(id, 5, "%s", info.id);
            return;
        }
        if (!from_file(base, title, tn, t, sizeof(t))) {
            snprintf(title, tn, "%s", base);
            char *dot = strrchr(title, '.'); /* a long name was cut before it */
            if (dot)
                *dot = 0;
        }
        snprintf(tags, gn, "64DD%s%s", t[0] ? ", " : "", t);
        if (id)
            snprintf(id, 5, "%s", info.id);
        return;
    }
    FILE *f = fopen(path, "rb");
    if (f) {
        if (fread(h, 1, sizeof(h), f) != sizeof(h))
            memset(h, 0, sizeof(h));
        if (id && !h[0x3B] && !h[0x3C] && !h[0x3D] && !fseek(f, 0x1000, SEEK_SET) &&
            fread(code, 1, sizeof(code), f) == sizeof(code))
            ique = ique_id(h, code);
        fclose(f);
    }
    rom_title_from_header(h, base, title, tn, tags, gn);
    if (id) {
        unsigned char k[64];
        if (h[0] == 0x37 && h[1] == 0x80)
            for (int i = 0; i < 64; i++)
                k[i] = h[i ^ 1];
        else if (h[0] == 0x40 && h[1] == 0x12)
            for (int i = 0; i < 64; i++)
                k[i] = h[(i & ~3) | (3 - (i & 3))];
        else
            memcpy(k, h, 64);
        for (int i = 0; i < 4; i++)
            id[i] = isalnum(k[0x3B + i]) ? (char)toupper(k[0x3B + i]) : 0;
        id[4] = 0;
        if (!id[0] || !id[1] || !id[2] || !id[3])
            id[0] = 0;
        if (ique)
            snprintf(id, 5, "%s", ique);
        else if (is_master_quest(k) && id[3] != 'J')
            id[2] = 'M'; /* CZME, NZMP: a cover of its own (boxart.c) */
    }
}
