#include "motech/rom_screen.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include "motech/font.h"

constexpr float SAFE_PERCENT = 5.0f;
constexpr float LOGO_SCALE = 2.5f;
constexpr float TEXT_SCALE = 1.0f;
/* Below this size the pixels per font unit are subnormal, too coarse to keep lines apart. */
constexpr float MIN_FONT_SIZE = FLT_MIN * (float)MOTECH_FONT_UNITS_PER_EM;
/* The distance between two baselines as a multiple of the line height. */
constexpr float LINE_SPACING = 1.4f;
constexpr double BLINK_PERIOD_SECONDS = 1.0;
constexpr double BLINK_SHOWN_SECONDS = BLINK_PERIOD_SECONDS / 2.0;

static const MoTechRomCode k_platforms[] = {
    {"NUS", "Nintendo 64"},
    {"DOL", "GameCube"},
    {"SCPH", "PlayStation"},
};

/* The media character of a cartridge header. */
static const MoTechRomCode k_games[] = {
    {"N", "Cartridge"},      {"D", "Disk drive title"}, {"C", "Expandable cartridge"},
    {"E", "Disk expansion"}, {"Z", "Arcade board"},
};

/* The country character of a cartridge header. */
static const MoTechRomCode k_regions[] = {
    {"E", "North America"}, {"J", "Japan"}, {"P", "Europe"}, {"U", "Australia"}, {"D", "Germany"},
    {"F", "France"},        {"I", "Italy"}, {"S", "Spain"},  {"K", "Korea"},     {"B", "Brazil"},
};

/* The version byte of a cartridge header. */
static const MoTechRomCode k_revisions[] = {
    {"00", "Revision 1.0"},
    {"01", "Revision 1.1"},
    {"02", "Revision 1.2"},
    {"03", "Revision 1.3"},
};

static const MoTechRomCode k_formats[] = {
    {"z64", "Big endian cartridge image"},
    {"v64", "Byte swapped cartridge image"},
    {"n64", "Little endian cartridge image"},
    {"iso", "Disc image"},
};

/** The table of one code kind with the heading its screen line starts with. */
typedef struct CodeTable {
    const char *heading;
    const MoTechRomCode *codes;
    size_t count;
} CodeTable;

#define CODE_TABLE(heading, codes) {heading, codes, sizeof(codes) / sizeof((codes)[0])}

static const CodeTable k_tables[MOTECH_ROM_KIND_COUNT] = {
    [MOTECH_ROM_PLATFORM] = CODE_TABLE("PLATFORM", k_platforms),
    [MOTECH_ROM_GAME] = CODE_TABLE("GAME", k_games),
    [MOTECH_ROM_REGION] = CODE_TABLE("REGION", k_regions),
    [MOTECH_ROM_REVISION] = CODE_TABLE("REVISION", k_revisions),
    [MOTECH_ROM_FORMAT] = CODE_TABLE("FORMAT", k_formats),
};

/** The text and the role of a line that does not come from a code table. */
typedef struct FixedLine {
    MoTechRomLineRole role;
    const char *text;
} FixedLine;

/* The lines above the code lines, then the prompt below them. */
static const FixedLine k_head[] = {
    {MOTECH_ROM_LINE_LOGO, "> MoTech_"},
    {MOTECH_ROM_LINE_COPY, "Terminal ROM Loader"},
    {MOTECH_ROM_LINE_COPY, "Supply a ROM that you own. Accepted codes:"},
};
static const FixedLine k_prompt = {MOTECH_ROM_LINE_PROMPT, "> select a ROM file "};
static const char CURSOR_GLYPH[] = "M";
static const char CODE_GAP[] = "  ";

constexpr size_t HEAD_LINES = sizeof k_head / sizeof k_head[0];
static_assert(HEAD_LINES + MOTECH_ROM_KIND_COUNT + 1 == MOTECH_ROM_SCREEN_LINES,
              "the screen holds the head, one line per kind and the prompt");

/** Finds the table of a kind, or null for an unknown one. */
static const CodeTable *table_of(MoTechRomKind kind) {
    int index = (int)kind;
    return index >= 0 && index < (int)MOTECH_ROM_KIND_COUNT ? &k_tables[index] : nullptr;
}

int motech_rom_code_count(MoTechRomKind kind, size_t *out) {
    const CodeTable *table = table_of(kind);
    if (table == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = table->count;
    return MOTECH_OK;
}

int motech_rom_code_at(MoTechRomKind kind, size_t index, MoTechRomCode *out) {
    const CodeTable *table = table_of(kind);
    if (table == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (index >= table->count) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = table->codes[index];
    return MOTECH_OK;
}

/** Tells whether a text ends within the code capacity and is not empty, reading no further. */
static bool code_sized(const char *code) {
    for (size_t i = 0; i < MOTECH_ROM_CODE_CAP; i++) {
        if (code[i] == '\0') {
            return i > 0;
        }
    }
    return false;
}

int motech_rom_code_find(MoTechRomKind kind, const char *code, MoTechRomCode *out) {
    const CodeTable *table = table_of(kind);
    bool unset = table == nullptr || code == nullptr || out == nullptr;
    if (unset || !code_sized(code)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < table->count; i++) {
        if (strcmp(table->codes[i].code, code) == 0) {
            *out = table->codes[i];
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

/** Appends a piece to the text of a line, or fails when it does not fit with its NUL. */
static int append(MoTechRomLine *line, const char *piece) {
    size_t used = strlen(line->text);
    size_t size = strlen(piece);
    if (size >= sizeof line->text - used) {
        return MOTECH_ERR_FULL;
    }
    memcpy(line->text + used, piece, size + 1);
    return MOTECH_OK;
}

/** Writes the heading of a code kind and every one of its codes into a line. */
static int write_codes(const CodeTable *table, MoTechRomLine *line) {
    line->role = MOTECH_ROM_LINE_CODES;
    int rc = append(line, table->heading);
    for (size_t i = 0; rc == MOTECH_OK && i < table->count; i++) {
        rc = append(line, CODE_GAP);
        if (rc == MOTECH_OK) {
            rc = append(line, table->codes[i].code);
        }
    }
    return rc;
}

/** Writes a fixed text and its role into a line. */
static int write_fixed(const FixedLine *fixed, MoTechRomLine *line) {
    line->role = fixed->role;
    return append(line, fixed->text);
}

/** Writes the role and the text of every line of a zeroed screen. */
static int write_lines(MoTechRomScreen *screen) {
    int rc = MOTECH_OK;
    size_t at = 0;
    for (size_t i = 0; rc == MOTECH_OK && i < HEAD_LINES; i++) {
        rc = write_fixed(&k_head[i], &screen->lines[at++]);
    }
    for (size_t i = 0; rc == MOTECH_OK && i < MOTECH_ROM_KIND_COUNT; i++) {
        rc = write_codes(&k_tables[i], &screen->lines[at++]);
    }
    return rc == MOTECH_OK ? write_fixed(&k_prompt, &screen->lines[at]) : rc;
}

/** Gives the font size of a line as a multiple of the body size. */
static float role_scale(MoTechRomLineRole role) {
    return role == MOTECH_ROM_LINE_LOGO ? LOGO_SCALE : TEXT_SCALE;
}

/** The size of the whole block and the cursor advance, all per pixel of body size. */
typedef struct Extent {
    float width;
    float height;
    float cursor_x;
    float cursor_width;
} Extent;

/** Measures a text at a font size of one pixel. */
static int unit_width(const char *text, float *out) {
    float em = 0.0f;
    int rc = motech_font_measure(text, (float)MOTECH_FONT_UNITS_PER_EM, &em);
    if (rc == MOTECH_OK) {
        *out = em / (float)MOTECH_FONT_UNITS_PER_EM;
    }
    return rc;
}

/** Measures the block that the written lines and the cursor take. */
static int measure_block(const MoTechRomScreen *screen, Extent *extent) {
    int rc = unit_width(CURSOR_GLYPH, &extent->cursor_width);
    for (size_t i = 0; rc == MOTECH_OK && i < MOTECH_ROM_SCREEN_LINES; i++) {
        const MoTechRomLine *line = &screen->lines[i];
        float scale = role_scale(line->role);
        float width = 0.0f;
        rc = unit_width(line->text, &width);
        width *= scale;
        if (line->role == MOTECH_ROM_LINE_PROMPT) {
            extent->cursor_x = width;
            width += extent->cursor_width;
        }
        extent->width = fmaxf(extent->width, width);
        extent->height += motech_font_line_height(scale) * LINE_SPACING;
    }
    return rc;
}

/** Places every line and the cursor inside the safe rectangle at a body size. */
static void place(MoTechRomScreen *screen, const Extent *extent, float size) {
    float top = screen->safe.y;
    for (size_t i = 0; i < MOTECH_ROM_SCREEN_LINES; i++) {
        MoTechRomLine *line = &screen->lines[i];
        line->size = size * role_scale(line->role);
        line->x = screen->safe.x;
        line->baseline_y = top + motech_font_ascent(line->size);
        if (line->role == MOTECH_ROM_LINE_PROMPT) {
            screen->cursor =
                (MoTechRect){line->x + extent->cursor_x * size, top, extent->cursor_width * size,
                             motech_font_line_height(line->size)};
        }
        top += motech_font_line_height(line->size) * LINE_SPACING;
    }
}

/** Tells whether a surface side is finite and above 0. */
static bool side_ok(float side) {
    return isfinite(side) && side > 0.0f;
}

int motech_rom_screen_layout(float width, float height, MoTechRomScreen *out) {
    if (out == nullptr || !side_ok(width) || !side_ok(height)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechRomScreen screen = {.safe = motech_ui_safe_rect(width, height, SAFE_PERCENT)};
    Extent extent = {0};
    int rc = write_lines(&screen);
    if (rc == MOTECH_OK) {
        rc = measure_block(&screen, &extent);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    float size = fminf(screen.safe.w / extent.width, screen.safe.h / extent.height);
    if (!(size >= MIN_FONT_SIZE)) {
        return MOTECH_ERR_INVALID;
    }
    place(&screen, &extent, size);
    *out = screen;
    return MOTECH_OK;
}

/** Tells whether a blink phase lies inside the period, which no NaN does. */
static bool phase_ok(double phase) {
    return phase >= 0.0 && phase < BLINK_PERIOD_SECONDS;
}

int motech_rom_blink_advance(MoTechRomBlink *blink, double dt) {
    bool elapsed = dt >= 0.0 && dt <= DBL_MAX;
    if (blink == nullptr || !phase_ok(blink->phase) || !elapsed) {
        return MOTECH_ERR_INVALID;
    }
    /* each term is wrapped first, so a huge dt never swallows the phase */
    blink->phase = fmod(blink->phase + fmod(dt, BLINK_PERIOD_SECONDS), BLINK_PERIOD_SECONDS);
    return MOTECH_OK;
}

bool motech_rom_blink_visible(const MoTechRomBlink *blink) {
    return blink != nullptr && phase_ok(blink->phase) && blink->phase < BLINK_SHOWN_SECONDS;
}
