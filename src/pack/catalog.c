#include "motech/catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

constexpr uint32_t PPM_SCALE = 1000000u;
constexpr unsigned WORD_BITS = 32;
constexpr unsigned BYTE_BITS = 8;
constexpr size_t PNG_DEPTH_OFFSET = 24;
constexpr size_t PNG_COLOR_OFFSET = 25;
constexpr size_t PNG_HEADER_MIN = 33;
constexpr size_t WAV_TAG_OFFSET = 20;
constexpr size_t WAV_BITS_OFFSET = 34;
constexpr size_t PNG_WIDTH_OFFSET = 16;
constexpr size_t PNG_HEIGHT_OFFSET = 20;
constexpr size_t PATH_MOD_DIR = 4096;
constexpr unsigned char PNG_COLOR_INDEXED = 3;
constexpr unsigned char PNG_COLOR_RGBA = 6;
constexpr unsigned char PNG_DEPTH_8 = 8;
constexpr unsigned WAV_TAG_PCM = 1;
constexpr unsigned WAV_BITS_16 = 16;
static const char kEditionKey[] = "edition";

/** Tells whether the rule kind is one of the declared families. */
static bool rule_kind_known(MoTechRuleKind kind) {
    return (unsigned)kind <= (unsigned)MOTECH_RULE_FONT_GRID;
}

/** Judges the size bounds of a rule: the minimum scale and the maximum dimension. */
static MoTechRuleVerdict check_bounds(const MoTechAssetRule *r, uint32_t w, uint32_t h) {
    uint64_t scale = r->min_scale ? r->min_scale : 1;
    if ((uint64_t)w < (uint64_t)r->design_w * scale ||
        (uint64_t)h < (uint64_t)r->design_h * scale) {
        return MOTECH_VERDICT_TOO_SMALL;
    }
    if (r->max_dim != 0 && (w > r->max_dim || h > r->max_dim)) {
        return MOTECH_VERDICT_TOO_LARGE;
    }
    return MOTECH_VERDICT_OK;
}

/** A product of 96 bits, as its high 64 and low 32 bits. */
typedef struct Wide {
    uint64_t high;
    uint32_t low;
} Wide;

/** Multiplies without loss. */
static Wide multiply(uint64_t a, uint32_t b) {
    uint64_t low = (a & UINT32_MAX) * b;
    uint64_t high = (a >> WORD_BITS) * b + (low >> WORD_BITS);
    return (Wide){high, (uint32_t)low};
}

/** Judges whether the size keeps the design aspect ratio inside the tolerance. */
static MoTechRuleVerdict check_aspect(const MoTechAssetRule *r, uint32_t w, uint32_t h) {
    uint64_t lhs = (uint64_t)w * r->design_h;
    uint64_t rhs = (uint64_t)h * r->design_w;
    uint64_t diff = lhs > rhs ? lhs - rhs : rhs - lhs;
    Wide off = multiply(diff, PPM_SCALE);
    Wide allowed = multiply(rhs, r->aspect_tol_ppm);
    bool wider = off.high != allowed.high ? off.high > allowed.high : off.low > allowed.low;
    return wider ? MOTECH_VERDICT_BAD_ASPECT : MOTECH_VERDICT_OK;
}

/** Judges whether the size is a whole multiple of the design size on both axes. */
static MoTechRuleVerdict check_integer_scale(const MoTechAssetRule *r, uint32_t w, uint32_t h) {
    if (w % r->design_w != 0 || h % r->design_h != 0 || w / r->design_w != h / r->design_h) {
        return MOTECH_VERDICT_NOT_INTEGER_SCALE;
    }
    return MOTECH_VERDICT_OK;
}

/** Judges whether the columns and rows of a grid atlas divide the size evenly. */
static MoTechRuleVerdict check_grid(const MoTechAssetRule *r, uint32_t w, uint32_t h) {
    if (r->cols == 0 || r->rows == 0) {
        return MOTECH_VERDICT_INVALID_RULE;
    }
    return w % r->cols != 0 || h % r->rows != 0 ? MOTECH_VERDICT_GRID_NOT_DIVISIBLE
                                                : MOTECH_VERDICT_OK;
}

/** Runs the ordered rule stages and stops at the first failure. */
static MoTechRuleVerdict run_stages(const MoTechAssetRule *r, uint32_t w, uint32_t h) {
    MoTechRuleVerdict v = check_bounds(r, w, h);
    if (v == MOTECH_VERDICT_OK && r->kind == MOTECH_RULE_FONT_GRID) {
        v = check_grid(r, w, h);
    }
    if (v == MOTECH_VERDICT_OK) {
        v = check_aspect(r, w, h);
    }
    if (v == MOTECH_VERDICT_OK && r->require_integer_scale) {
        v = check_integer_scale(r, w, h);
    }
    return v;
}

MoTechRuleVerdict motech_asset_rule_check(const MoTechAssetRule *rule, uint32_t w, uint32_t h) {
    if (rule == nullptr) {
        return MOTECH_VERDICT_INVALID_RULE;
    }
    if (rule->kind == MOTECH_RULE_NONE) {
        return MOTECH_VERDICT_OK;
    }
    if (!rule_kind_known(rule->kind) || rule->design_w == 0 || rule->design_h == 0 || w == 0 ||
        h == 0) {
        return MOTECH_VERDICT_INVALID_RULE;
    }
    return run_stages(rule, w, h);
}

const char *motech_rule_verdict_name(MoTechRuleVerdict verdict) {
    switch (verdict) {
    case MOTECH_VERDICT_OK:
        return "ok";
    case MOTECH_VERDICT_TOO_SMALL:
        return "smaller than the design size";
    case MOTECH_VERDICT_TOO_LARGE:
        return "larger than the maximum size";
    case MOTECH_VERDICT_BAD_ASPECT:
        return "aspect ratio differs from the design";
    case MOTECH_VERDICT_NOT_INTEGER_SCALE:
        return "not a whole multiple of the design size";
    case MOTECH_VERDICT_GRID_NOT_DIVISIBLE:
        return "grid does not divide the size";
    case MOTECH_VERDICT_INVALID_RULE:
        return "invalid rule";
    }
    return "unknown verdict";
}

int motech_asset_rule_scale(const MoTechAssetRule *rule, uint32_t w, uint32_t h, float *sx,
                            float *sy) {
    if (rule == nullptr || sx == nullptr || sy == nullptr || rule->design_w == 0 ||
        rule->design_h == 0 || w == 0 || h == 0) {
        return MOTECH_ERR_INVALID;
    }
    *sx = (float)w / (float)rule->design_w;
    *sy = (float)h / (float)rule->design_h;
    return MOTECH_OK;
}

int motech_asset_rule_cell(const MoTechAssetRule *rule, uint32_t w, uint32_t h, uint32_t *cell_w,
                           uint32_t *cell_h) {
    if (rule == nullptr || cell_w == nullptr || cell_h == nullptr || w == 0 || h == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (check_grid(rule, w, h) != MOTECH_VERDICT_OK) {
        return MOTECH_ERR_FORMAT;
    }
    *cell_w = w / rule->cols;
    *cell_h = h / rule->rows;
    return MOTECH_OK;
}

/** Tells whether some size can pass both the minimum scale and the size cap of a rule. */
static bool cap_reachable(const MoTechAssetRule *r) {
    uint64_t scale = r->min_scale ? r->min_scale : 1;
    return r->max_dim == 0 ||
           (r->design_w * scale <= r->max_dim && r->design_h * scale <= r->max_dim);
}

/** Tells whether a rule is declared fully: design size, grid and size cap agree. */
static bool rule_declared(const MoTechAssetRule *r) {
    if (r->kind == MOTECH_RULE_NONE) {
        return true;
    }
    if (!rule_kind_known(r->kind) || r->design_w == 0 || r->design_h == 0 || !cap_reachable(r)) {
        return false;
    }
    if (r->kind != MOTECH_RULE_FONT_GRID) {
        return true;
    }
    return r->cols != 0 && r->rows != 0 && r->design_w % r->cols == 0 && r->design_h % r->rows == 0;
}

/** Tells whether an asset of the kind can have the format at all. */
static bool format_fits(MoTechAssetKind kind, MoTechAssetFormat format) {
    switch (format) {
    case MOTECH_FORMAT_ANY:
        return true;
    case MOTECH_FORMAT_PNG_RGBA8:
    case MOTECH_FORMAT_PNG_INDEXED:
        return kind == MOTECH_ASSET_IMAGE;
    case MOTECH_FORMAT_WAV_PCM16:
        return kind == MOTECH_ASSET_SOUND;
    }
    return false;
}

/** Tells whether an expectation names a canonical path of the stated kind with a sound rule. */
static bool expect_declared(const MoTechAssetExpect *e) {
    return e->path != nullptr && motech_pack_validate_path(e->path) == MOTECH_OK &&
           motech_pack_classify(e->path) == e->kind && format_fits(e->kind, e->format) &&
           rule_declared(&e->rule);
}

/** Tells whether every expectation of a table is declared. */
static bool table_declared(const MoTechAssetExpect *table, size_t count) {
    if (count != 0 && table == nullptr) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (!expect_declared(&table[i])) {
            return false;
        }
    }
    return true;
}

/** Tells whether an edition has an id, a readable manifest path if any and two sound tables. */
static bool edition_declared(const MoTechEditionCatalog *ed) {
    bool manifest =
        ed->manifest_path == nullptr || motech_pack_validate_path(ed->manifest_path) == MOTECH_OK;
    /* a longer id could never equal the manifest value */
    return ed->edition_id != nullptr && ed->edition_id[0] != 0 &&
           strlen(ed->edition_id) < MOTECH_BOOT_DETAIL_MAX && manifest &&
           table_declared(ed->common, ed->common_count) &&
           table_declared(ed->extras, ed->extras_count);
}

int motech_modpack_decl_validate(const MoTechModpackDecl *decl, bool has_reload) {
    if (decl == nullptr || decl->editions == nullptr || decl->edition_count == 0) {
        return MOTECH_ERR_CONTRACT;
    }
    if ((decl->capabilities & ~MOTECH_MOD_ALL) != 0 ||
        ((decl->capabilities & MOTECH_MOD_LIVE_RELOAD) != 0 && !has_reload)) {
        return MOTECH_ERR_CONTRACT;
    }
    if (decl->allowed_prefix_count != 0 && decl->allowed_prefixes == nullptr) {
        return MOTECH_ERR_CONTRACT;
    }
    for (size_t i = 0; i < decl->allowed_prefix_count; i++) {
        if (!motech_pack_prefix_valid(decl->allowed_prefixes[i])) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    for (size_t i = 0; i < decl->edition_count; i++) {
        if (!edition_declared(&decl->editions[i])) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    return MOTECH_OK;
}

/**
 * The state of one gate: the views, the detected edition, the scan cursor and the issue list.
 * @behavior Holds everything a scan needs, so the step call keeps no global state.
 * @invariant cursor never exceeds total and only the first MOTECH_BOOT_ISSUES_MAX issues are
 * stored.
 */
struct MoTechBootGate {
    MoTechBootConfig cfg;
    MoTechVfs *base;
    MoTechVfs *views[MOTECH_BOOT_MODS_MAX]; /* one per mounted mod, holding that mod alone */
    size_t view_count;
    const MoTechEditionCatalog *edition;
    size_t cursor;
    size_t total;
    MoTechBootIssue issues[MOTECH_BOOT_ISSUES_MAX];
    size_t issue_total;
    bool mod_bad[MOTECH_BOOT_MODS_MAX];
    size_t masked; /* how many mods mod_bad masks */
    bool fatal;
};

/**
 * The result of one file probe.
 * @behavior Carries the reason and the exact rule text of a failed check.
 * @invariant The detail text always ends with a NUL byte.
 */
typedef struct Probe {
    MoTechBootReason reason;
    char detail[MOTECH_BOOT_DETAIL_MAX];
} Probe;

/** Reads a big endian 32 bit value. */
static uint32_t read_be32(const unsigned char *p) {
    uint32_t value = 0;
    for (size_t i = 0; i < sizeof(value); i++) {
        value = (value << BYTE_BITS) | (uint32_t)p[i];
    }
    return value;
}

/** Reads a little endian 16 bit value. */
static unsigned read_le16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << BYTE_BITS);
}

/** Records a failed probe with its reason and detail text. */
static bool probe_fail(Probe *p, MoTechBootReason reason, const char *detail) {
    p->reason = reason;
    (void)snprintf(p->detail, sizeof(p->detail), "%s", detail);
    return false;
}

/** Checks the pixel layout of a validated PNG against the expected format. */
static bool probe_png(const MoTechAssetExpect *e, const unsigned char *d, size_t n, Probe *p) {
    if (n < PNG_HEADER_MIN) {
        return probe_fail(p, MOTECH_BOOT_CORRUPT, "png header is short");
    }
    bool rgba = d[PNG_DEPTH_OFFSET] == PNG_DEPTH_8 && d[PNG_COLOR_OFFSET] == PNG_COLOR_RGBA;
    bool indexed = d[PNG_COLOR_OFFSET] == PNG_COLOR_INDEXED;
    if ((e->format == MOTECH_FORMAT_PNG_RGBA8 && !rgba) ||
        (e->format == MOTECH_FORMAT_PNG_INDEXED && !indexed)) {
        return probe_fail(p, MOTECH_BOOT_WRONG_FORMAT, "png pixel layout differs from the catalog");
    }
    uint32_t w = read_be32(d + PNG_WIDTH_OFFSET);
    uint32_t h = read_be32(d + PNG_HEIGHT_OFFSET);
    MoTechRuleVerdict v = motech_asset_rule_check(&e->rule, w, h);
    if (v != MOTECH_VERDICT_OK) {
        char text[MOTECH_BOOT_DETAIL_MAX];
        (void)snprintf(text, sizeof(text), "%ux%u: %s", w, h, motech_rule_verdict_name(v));
        return probe_fail(p, MOTECH_BOOT_BAD_GEOMETRY, text);
    }
    return true;
}

/** Checks that a validated WAV, whose format chunk is whole, holds 16 bit linear samples. */
static bool probe_wav(const unsigned char *d, Probe *p) {
    if (read_le16(d + WAV_TAG_OFFSET) != WAV_TAG_PCM ||
        read_le16(d + WAV_BITS_OFFSET) != WAV_BITS_16) {
        return probe_fail(p, MOTECH_BOOT_WRONG_FORMAT, "wav is not 16 bit pcm");
    }
    return true;
}

/** Checks a validated file against the format and geometry the catalog expects. */
static bool probe_asset(const MoTechAssetExpect *e, const void *data, size_t size, Probe *p) {
    const unsigned char *d = (const unsigned char *)data;
    if (e->kind == MOTECH_ASSET_IMAGE && e->format != MOTECH_FORMAT_ANY) {
        return probe_png(e, d, size, p);
    }
    if (e->kind == MOTECH_ASSET_IMAGE && e->rule.kind != MOTECH_RULE_NONE) {
        return probe_png(e, d, size, p);
    }
    if (e->kind == MOTECH_ASSET_SOUND && e->format == MOTECH_FORMAT_WAV_PCM16) {
        return probe_wav(d, p);
    }
    return true;
}

/** Records one issue and counts it, keeping the first MOTECH_BOOT_ISSUES_MAX for display. */
static void add_issue(MoTechBootGate *g, const char *path, const Probe *p, bool fatal,
                      const char *layer) {
    g->issue_total++;
    g->fatal = g->fatal || fatal;
    if (g->issue_total > MOTECH_BOOT_ISSUES_MAX) {
        return;
    }
    MoTechBootIssue *out = &g->issues[g->issue_total - 1];
    (void)snprintf(out->path, sizeof(out->path), "%s", path);
    for (char *c = out->path; *c != 0; c++) {
        if (*c < ' ' || *c > '~') {
            *c = '?'; /* a mod chose the file name and the recovery screen prints it */
        }
    }
    (void)snprintf(out->layer, sizeof(out->layer), "%s", layer);
    (void)snprintf(out->detail, sizeof(out->detail), "%s", p->detail);
    out->reason = p->reason;
    out->fatal = fatal;
}

/** Masks one mod back to base and counts it once. */
static void mask_mod(MoTechBootGate *g, size_t mod) {
    g->masked += g->mod_bad[mod] ? 0 : 1;
    g->mod_bad[mod] = true;
}

/** Skips JSON white space. */
static const char *skip_space(const char *p) {
    while (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') {
        p++;
    }
    return p;
}

/** Returns the closing quote of the string that opens at p in valid JSON. */
static const char *closing_quote(const char *p) {
    for (p++; *p != '"'; p++) {
        if (*p == '\\') {
            p++;
        }
    }
    return p;
}

/** Returns the value of the member when the string from p to end is the key, else null. */
static const char *value_of(const char *p, const char *end, const char *key) {
    const char *after = skip_space(end + 1);
    size_t len = strlen(key);
    bool named = *after == ':' && (size_t)(end - p - 1) == len && memcmp(p + 1, key, len) == 0;
    return named ? skip_space(after + 1) : nullptr;
}

/** Finds the value of a key of the top object of valid JSON. A repeated key gives null. */
static const char *json_member(const char *p, const char *key) {
    const char *found = nullptr;
    size_t hits = 0;
    int depth = 0;
    for (; *p != 0; p++) {
        depth += (*p == '{' || *p == '[') - (*p == '}' || *p == ']');
        if (*p != '"') {
            continue;
        }
        const char *end = closing_quote(p);
        const char *value = depth == 1 ? value_of(p, end, key) : nullptr;
        if (value != nullptr) {
            found = value;
            hits++;
        }
        p = end;
    }
    return hits == 1 ? found : nullptr;
}

/** Copies the string value of a key of the top object of valid JSON into out. */
static bool json_string(const char *text, const char *key, char *out, size_t cap) {
    const char *p = json_member(text, key);
    if (p == nullptr || *p != '"') {
        return false;
    }
    const char *end = closing_quote(p);
    if ((size_t)(end - p - 1) >= cap) {
        return false;
    }
    memcpy(out, p + 1, (size_t)(end - p - 1));
    out[end - p - 1] = 0;
    return true;
}

/** Tells whether the manifest of an edition names that edition. */
static bool edition_matches(const MoTechBootGate *g, const MoTechEditionCatalog *ed) {
    if (ed->manifest_path == nullptr) {
        return true;
    }
    void *data = nullptr;
    size_t size = 0;
    if (motech_vfs_read(g->base, ed->manifest_path, &data, &size) != MOTECH_OK) {
        return false;
    }
    char id[MOTECH_BOOT_DETAIL_MAX];
    /* the manifest path may name a kind that the read did not check as JSON */
    bool same = motech_pack_validate_data(MOTECH_ASSET_DATA, data, size) == MOTECH_OK &&
                json_string((const char *)data, kEditionKey, id, sizeof(id)) &&
                strcmp(id, ed->edition_id) == 0;
    motech_vfs_free(data);
    return same;
}

/** Picks the first declared edition that the pack manifest names. */
static const MoTechEditionCatalog *detect_edition(const MoTechBootGate *g) {
    for (size_t i = 0; i < g->cfg.decl->edition_count; i++) {
        if (edition_matches(g, &g->cfg.decl->editions[i])) {
            return &g->cfg.decl->editions[i];
        }
    }
    return nullptr;
}

/** Looks up the expectation at a flat index across the shared and the edition table. */
static const MoTechAssetExpect *expect_at(const MoTechEditionCatalog *ed, size_t i) {
    return i < ed->common_count ? &ed->common[i] : &ed->extras[i - ed->common_count];
}

/** Tells whether the path starts with one of the folders a mod may touch. */
static bool prefix_allowed(const MoTechModpackDecl *d, const char *path) {
    if (d->allowed_prefix_count == 0) {
        return true;
    }
    for (size_t i = 0; i < d->allowed_prefix_count; i++) {
        if (strncmp(path, d->allowed_prefixes[i], strlen(d->allowed_prefixes[i])) == 0) {
            return true;
        }
    }
    return false;
}

/** Mounts a fresh vfs on the base of the root. */
static int mount_base(const MoTechBootConfig *c, MoTechVfs **out) {
    MoTechVfs *vfs = motech_vfs_create();
    if (vfs == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    motech_vfs_set_fs(vfs, c->fs);
    int rc = motech_vfs_mount(vfs, c->root, nullptr, 0);
    if (rc != MOTECH_OK) {
        motech_vfs_destroy(vfs);
        return rc;
    }
    *out = vfs;
    return MOTECH_OK;
}

/** Tells whether the game mounts mods at all. */
static bool mods_mounted(const MoTechModpackDecl *d) {
    return (d->capabilities & (MOTECH_MOD_ASSETS_OVERRIDE | MOTECH_MOD_ADDITIVE)) != 0;
}

/** Tells whether mods may only add files, so a file that is already held is a collision. */
static bool additive_only(const MoTechModpackDecl *d) {
    return (d->capabilities & (MOTECH_MOD_ASSETS_OVERRIDE | MOTECH_MOD_ADDITIVE)) ==
           MOTECH_MOD_ADDITIVE;
}

/** What the listing of one mod is judged against. */
typedef struct Claim {
    MoTechBootGate *gate;
    const MoTechVfs *held; /* base and every earlier clean mod, null when mods may replace files */
    size_t mod;
} Claim;

/** Masks one mod and records why. */
static void refuse_mod(MoTechBootGate *g, size_t mod, const char *path, MoTechBootReason reason,
                       const char *detail) {
    Probe p = {0, ""};
    (void)probe_fail(&p, reason, detail);
    mask_mod(g, mod);
    add_issue(g, path, &p, false, g->cfg.mods[mod]);
}

/**
 * Refuses a mod for a file with a path no pack may hold, and an additive mod for a file that is
 * already held or lies outside the open folders. One issue names the mod.
 */
static void judge_file(void *user, const char *path, size_t layer) {
    (void)layer;
    const Claim *c = (const Claim *)user;
    MoTechBootGate *g = c->gate;
    if (g->mod_bad[c->mod]) {
        return;
    }
    if (motech_pack_validate_path(path) != MOTECH_OK) {
        refuse_mod(g, c->mod, path, MOTECH_BOOT_INVALID_OVERRIDE, "not a canonical asset path");
    } else if (c->held != nullptr && motech_vfs_exists(c->held, path)) {
        refuse_mod(g, c->mod, path, MOTECH_BOOT_COLLISION,
                   "an earlier layer already holds this file");
    } else if (c->held != nullptr && !prefix_allowed(g->cfg.decl, path)) {
        refuse_mod(g, c->mod, path, MOTECH_BOOT_INVALID_OVERRIDE, "the folder is not open to mods");
    }
}

/** Writes the folder of one mod into dir. */
static int mod_folder(const MoTechBootConfig *c, size_t mod, char dir[PATH_MOD_DIR]) {
    int n = snprintf(dir, PATH_MOD_DIR, "%s/%s/%s", c->root, MOTECH_PACK_MODS_DIR, c->mods[mod]);
    return n < (int)PATH_MOD_DIR ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** Builds the view that holds one mod alone. */
static int mount_mod(MoTechBootGate *g, size_t mod) {
    const char *name = g->cfg.mods[mod];
    char dir[PATH_MOD_DIR];
    if (!motech_pack_name_valid(name) || mod_folder(&g->cfg, mod, dir) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    MoTechVfs *vfs = motech_vfs_create();
    if (vfs == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    motech_vfs_set_fs(vfs, g->cfg.fs);
    g->views[mod] = vfs;
    g->view_count = mod + 1;
    return motech_vfs_add_layer(vfs, name, dir);
}

/** Refuses a mod whose folders cannot be listed, naming the mod folder. */
static void refuse_unlisted(MoTechBootGate *g, size_t mod, int status) {
    char folder[MOTECH_BOOT_PATH_MAX];
    (void)snprintf(folder, sizeof(folder), "%s/%s", MOTECH_PACK_MODS_DIR, g->cfg.mods[mod]);
    const char *detail =
        status == MOTECH_ERR_INVALID ? "a path in the mod is too long" : motech_status_name(status);
    refuse_mod(g, mod, folder, MOTECH_BOOT_CORRUPT, detail);
}

/** Judges the files of one mod and, when all pass, adds it to the held view if there is one. */
static int screen_mod(MoTechBootGate *g, MoTechVfs *held, size_t mod) {
    Claim claim = {g, held, mod};
    int rc = motech_vfs_list(g->views[mod], nullptr, judge_file, &claim);
    if (rc == MOTECH_ERR_NOMEM) {
        return rc;
    }
    if (rc != MOTECH_OK) {
        refuse_unlisted(g, mod, rc);
        return MOTECH_OK;
    }
    if (held == nullptr || g->mod_bad[mod]) {
        return MOTECH_OK;
    }
    char dir[PATH_MOD_DIR];
    rc = mod_folder(&g->cfg, mod, dir);
    return rc == MOTECH_OK ? motech_vfs_add_layer(held, g->cfg.mods[mod], dir) : rc;
}

/** Screens every mod in load order, so the first holder of an added file keeps it. */
static int screen_mods(MoTechBootGate *g) {
    MoTechVfs *held = nullptr;
    int rc = additive_only(g->cfg.decl) ? mount_base(&g->cfg, &held) : MOTECH_OK;
    for (size_t i = 0; rc == MOTECH_OK && i < g->view_count; i++) {
        rc = screen_mod(g, held, i);
    }
    motech_vfs_destroy(held);
    return rc;
}

/** Builds the base view and the mod views, then detects the edition and queues the scan. */
static int build_views(MoTechBootGate *g) {
    const MoTechBootConfig *c = &g->cfg;
    size_t mods = mods_mounted(c->decl) ? c->mod_count : 0;
    int rc = mount_base(c, &g->base);
    for (size_t i = 0; rc == MOTECH_OK && i < mods; i++) {
        rc = mount_mod(g, i);
    }
    g->edition = rc == MOTECH_OK ? detect_edition(g) : nullptr;
    g->total = g->edition ? g->edition->common_count + g->edition->extras_count : 0;
    g->cursor = 0;
    g->issue_total = 0;
    g->fatal = false;
    g->masked = 0;
    memset(g->mod_bad, 0, sizeof(g->mod_bad));
    return rc == MOTECH_OK ? screen_mods(g) : rc;
}

/** Frees every view. */
static void drop_views(MoTechBootGate *g) {
    motech_vfs_destroy(g->base);
    for (size_t i = 0; i < g->view_count; i++) {
        motech_vfs_destroy(g->views[i]);
        g->views[i] = nullptr;
    }
    g->base = nullptr;
    g->view_count = 0;
}

/** Records the unknown edition issue when no declared edition matched. */
static void flag_unknown_edition(MoTechBootGate *g) {
    Probe p = {MOTECH_BOOT_UNKNOWN_EDITION, "no declared edition matches the pack manifest"};
    if (g->edition == nullptr) {
        add_issue(g, "base", &p, true, "base");
    }
}

int motech_boot_gate_create(const MoTechBootConfig *config, MoTechBootGate **out) {
    if (config == nullptr || out == nullptr || config->root == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (config->mod_count > MOTECH_BOOT_MODS_MAX || (config->mod_count && !config->mods)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_modpack_decl_validate(config->decl, true);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechBootGate *g = calloc(1, sizeof(*g));
    if (g == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    g->cfg = *config;
    rc = build_views(g);
    if (rc != MOTECH_OK) {
        motech_boot_gate_destroy(g);
        return rc;
    }
    flag_unknown_edition(g);
    *out = g;
    return MOTECH_OK;
}

void motech_boot_gate_destroy(MoTechBootGate *gate) {
    if (gate == nullptr) {
        return;
    }
    drop_views(gate);
    free(gate);
}

/** Checks the digest of a clean base file when the catalog states one. */
static bool probe_digest(const MoTechAssetExpect *e, const void *data, size_t size, Probe *p) {
    if (e->base_sha256 == nullptr) {
        return true;
    }
    MoTechDigest got;
    motech_pack_sha256(data, size, &got);
    if (motech_pack_digest_equal(&got, e->base_sha256)) {
        return true;
    }
    return probe_fail(p, MOTECH_BOOT_DIGEST_MISMATCH,
                      "base file differs from the clean extraction");
}

/** Checks the base copy of one expected file and records any issue. */
static void check_base(MoTechBootGate *g, const MoTechAssetExpect *e) {
    void *data = nullptr;
    size_t size = 0;
    Probe p = {0, ""};
    int rc = motech_vfs_read(g->base, e->path, &data, &size);
    if (rc != MOTECH_OK) {
        bool missing = rc == MOTECH_ERR_NOT_FOUND;
        p.reason = missing ? MOTECH_BOOT_MISSING : MOTECH_BOOT_CORRUPT;
        (void)snprintf(p.detail, sizeof(p.detail), "%s", motech_status_name(rc));
        add_issue(g, e->path, &p, e->fatal_if_missing, MOTECH_PACK_BASE_DIR);
        return;
    }
    if (!probe_asset(e, data, size, &p) || !probe_digest(e, data, size, &p)) {
        add_issue(g, e->path, &p, e->fatal_if_missing, MOTECH_PACK_BASE_DIR);
    }
    motech_vfs_free(data);
}

/** Tells whether the declaration lets a mod override this file at all. */
static bool override_permitted(const MoTechModpackDecl *d, const MoTechAssetExpect *e) {
    return (d->capabilities & MOTECH_MOD_ASSETS_OVERRIDE) != 0 && e->allow_mod_override &&
           prefix_allowed(d, e->path);
}

/** Tells whether the HD capability that the rule needs is declared for an oversized file. */
static bool hd_permitted(const MoTechModpackDecl *d, const MoTechAssetRule *r, const void *data) {
    const unsigned char *png = (const unsigned char *)data;
    if (r->kind == MOTECH_RULE_NONE || r->design_w == 0) {
        return true;
    }
    bool larger = read_be32(png + PNG_WIDTH_OFFSET) > r->design_w ||
                  read_be32(png + PNG_HEIGHT_OFFSET) > r->design_h;
    uint32_t need = r->kind == MOTECH_RULE_FONT_GRID ? MOTECH_MOD_HD_FONTS : MOTECH_MOD_HD_TEXTURES;
    return !larger || (d->capabilities & need) != 0;
}

/** Masks the mod and records the invalid override issue. */
static void flag_override(MoTechBootGate *g, const MoTechAssetExpect *e, size_t mod,
                          const char *detail) {
    Probe p = {MOTECH_BOOT_INVALID_OVERRIDE, ""};
    (void)snprintf(p.detail, sizeof(p.detail), "%s", detail);
    mask_mod(g, mod);
    add_issue(g, e->path, &p, false, g->cfg.mods[mod]);
}

/** Judges the file that one mod holds for an expectation and flags a bad one. */
static void judge_override(MoTechBootGate *g, const MoTechAssetExpect *e, size_t mod) {
    void *data = nullptr;
    size_t size = 0;
    Probe p = {0, ""};
    bool adds = (g->cfg.decl->capabilities & MOTECH_MOD_ADDITIVE) != 0 &&
                prefix_allowed(g->cfg.decl, e->path) && !motech_vfs_exists(g->base, e->path);
    if (!adds && !override_permitted(g->cfg.decl, e)) {
        flag_override(g, e, mod, "the game does not allow this override");
        return;
    }
    int rc = motech_vfs_read(g->views[mod], e->path, &data, &size);
    if (rc != MOTECH_OK) {
        flag_override(g, e, mod, motech_status_name(rc));
        return;
    }
    if (!probe_asset(e, data, size, &p)) {
        flag_override(g, e, mod, p.detail);
    } else if (e->kind == MOTECH_ASSET_IMAGE && !hd_permitted(g->cfg.decl, &e->rule, data)) {
        flag_override(g, e, mod, "oversized image needs an HD capability the game lacks");
    }
    motech_vfs_free(data);
}

/**
 * Judges the mod files of one expected file from the last mod down to the first one that stays
 * mounted, because a masked mod uncovers the copy below it. A repeat skips the masked mods, whose
 * issues are already recorded.
 */
static void check_override(MoTechBootGate *g, const MoTechAssetExpect *e, bool repeat) {
    if (additive_only(g->cfg.decl) && motech_vfs_exists(g->base, e->path)) {
        return; /* a mod copy was already refused as a collision */
    }
    for (size_t mod = g->view_count; mod-- > 0;) {
        if ((repeat && g->mod_bad[mod]) || !motech_vfs_exists(g->views[mod], e->path)) {
            continue;
        }
        judge_override(g, e, mod);
        if (!g->mod_bad[mod]) {
            return;
        }
    }
}

/** Judges the earlier overrides again for as long as a newly masked mod uncovers files. */
static void recheck_overrides(MoTechBootGate *g, size_t seen) {
    while (g->masked != seen) {
        seen = g->masked;
        for (size_t i = 0; i < g->cursor; i++) {
            check_override(g, expect_at(g->edition, i), true);
        }
    }
}

size_t motech_boot_gate_step(MoTechBootGate *gate, size_t max_items) {
    if (gate == nullptr) {
        return 0;
    }
    for (size_t n = 0; n < max_items && gate->cursor < gate->total; n++) {
        const MoTechAssetExpect *e = expect_at(gate->edition, gate->cursor);
        size_t masked = gate->masked;
        check_base(gate, e);
        check_override(gate, e, false);
        gate->cursor++;
        recheck_overrides(gate, masked);
    }
    return gate->total - gate->cursor;
}

void motech_boot_gate_progress(const MoTechBootGate *gate, size_t *checked, size_t *total) {
    if (gate == nullptr || checked == nullptr || total == nullptr) {
        return;
    }
    *checked = gate->cursor;
    *total = gate->total;
}

size_t motech_boot_gate_issue_count(const MoTechBootGate *gate) {
    return gate ? gate->issue_total : 0;
}

bool motech_boot_gate_issue(const MoTechBootGate *gate, size_t index, MoTechBootIssue *out) {
    if (gate == nullptr || out == nullptr || index >= gate->issue_total ||
        index >= MOTECH_BOOT_ISSUES_MAX) {
        return false;
    }
    *out = gate->issues[index];
    return true;
}

const char *motech_boot_gate_edition(const MoTechBootGate *gate) {
    return gate && gate->edition ? gate->edition->edition_id : nullptr;
}

bool motech_boot_gate_action_enabled(const MoTechBootGate *gate, MoTechBootAction action) {
    if (gate == nullptr) {
        return false;
    }
    switch (action) {
    case MOTECH_BOOT_ACTION_EXIT:
        return true;
    case MOTECH_BOOT_ACTION_REEXTRACT:
        return gate->cfg.decl->reextract != nullptr;
    case MOTECH_BOOT_ACTION_CONTINUE:
        return gate->cursor >= gate->total && !gate->fatal;
    case MOTECH_BOOT_ACTION_NONE:
        return false;
    }
    return false;
}

int motech_boot_gate_continue(const MoTechBootGate *gate, MoTechVfs *target) {
    if (gate == nullptr || target == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE)) {
        return MOTECH_ERR_CONTRACT;
    }
    const char *clean[MOTECH_BOOT_MODS_MAX];
    size_t n = 0;
    bool mounted = mods_mounted(gate->cfg.decl);
    for (size_t i = 0; mounted && i < gate->cfg.mod_count; i++) {
        if (!gate->mod_bad[i]) {
            clean[n++] = gate->cfg.mods[i];
        }
    }
    return motech_vfs_remount(target, gate->cfg.root, clean, n);
}

int motech_boot_gate_reextract(MoTechBootGate *gate, void *self) {
    if (gate == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (gate->cfg.decl->reextract == nullptr) {
        return MOTECH_ERR_CONTRACT;
    }
    int rc = gate->cfg.decl->reextract(self, gate->cfg.root);
    if (rc != MOTECH_OK) {
        return rc;
    }
    drop_views(gate);
    rc = build_views(gate);
    if (rc != MOTECH_OK) {
        gate->fatal = true; /* nothing was scanned, so nothing may continue */
        return rc;
    }
    flag_unknown_edition(gate);
    return MOTECH_OK;
}

/** Returns the table of a layer: 0 is base and i + 1 is mod i. */
static const MoTechEntryTable *layer_table(const MoTechMergeInput *in, size_t layer) {
    return layer == 0 ? in->base : &in->mods[layer - 1];
}

/** Tells whether the text is a nonempty id that ends inside MOTECH_ENTRY_ID_MAX bytes. */
static bool id_bounded(const char *id) {
    if (id == nullptr || id[0] == 0) {
        return false;
    }
    for (size_t i = 1; i < MOTECH_ENTRY_ID_MAX; i++) {
        if (id[i] == 0) {
            return true;
        }
    }
    return false;
}

/** Tells whether an entry has a known kind, a known intent and an id that fits its kind. */
static bool entry_formed(const MoTechEntry *e) {
    if (e->kind <= MOTECH_ENTRY_NONE || e->kind > MOTECH_ENTRY_ASSET ||
        (unsigned)e->intent > (unsigned)MOTECH_ENTRY_OVERRIDE || !id_bounded(e->id)) {
        return false;
    }
    return e->kind != MOTECH_ENTRY_ASSET || motech_pack_validate_path(e->id) == MOTECH_OK;
}

/** Tells whether two well formed entries share a kind and an id. */
static bool same_entry(const MoTechEntry *a, const MoTechEntry *b) {
    return a->kind == b->kind && strcmp(a->id, b->id) == 0;
}

/** Tells whether one of the first count entries of a table has the kind and id of e. */
static bool table_holds(const MoTechEntryTable *t, size_t count, const MoTechEntry *e) {
    for (size_t i = 0; i < count; i++) {
        if (same_entry(&t->entries[i], e)) {
            return true;
        }
    }
    return false;
}

/** Tells whether a layer below this one has the kind and id of e. */
static bool held_below(const MoTechMergeInput *in, size_t layer, const MoTechEntry *e) {
    for (size_t l = 0; l < layer; l++) {
        if (table_holds(layer_table(in, l), layer_table(in, l)->count, e)) {
            return true;
        }
    }
    return false;
}

/** Judges what a well formed mod entry asks for against the capabilities of the game. */
static int entry_permitted(const MoTechModpackDecl *d, const MoTechEntry *e) {
    uint32_t need = e->intent == MOTECH_ENTRY_ADD ? MOTECH_MOD_ADDITIVE : MOTECH_MOD_OVERRIDE;
    bool open = e->kind != MOTECH_ENTRY_ASSET || prefix_allowed(d, e->id);
    return (d->capabilities & need) != 0 && open ? MOTECH_OK : MOTECH_ERR_UNSUPPORTED;
}

/** Judges one entry against every entry before it, which has already passed. */
static int entry_status(const MoTechMergeInput *in, size_t layer, size_t index) {
    const MoTechEntryTable *t = layer_table(in, layer);
    const MoTechEntry *e = &t->entries[index];
    if (!entry_formed(e) || (layer == 0 && e->intent != MOTECH_ENTRY_ADD)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = layer == 0 ? MOTECH_OK : entry_permitted(in->decl, e);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (table_holds(t, index, e)) {
        return MOTECH_ERR_EXISTS;
    }
    bool below = held_below(in, layer, e);
    if (e->intent == MOTECH_ENTRY_ADD) {
        return below ? MOTECH_ERR_EXISTS : MOTECH_OK;
    }
    return below ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

/** Tells whether the capabilities are known and the open folders are canonical. */
static bool merge_decl_readable(const MoTechModpackDecl *d) {
    if ((d->capabilities & ~MOTECH_MOD_ALL) != 0 ||
        (d->allowed_prefix_count != 0 && d->allowed_prefixes == nullptr)) {
        return false;
    }
    for (size_t i = 0; i < d->allowed_prefix_count; i++) {
        if (!motech_pack_prefix_valid(d->allowed_prefixes[i])) {
            return false;
        }
    }
    return true;
}

/** Tells whether the arguments of a merge can be read at all. */
static bool merge_readable(const MoTechMergeInput *in) {
    if (in == nullptr || in->decl == nullptr || in->base == nullptr ||
        in->mod_count > MOTECH_BOOT_MODS_MAX || (in->mod_count != 0 && in->mods == nullptr) ||
        !merge_decl_readable(in->decl)) {
        return false;
    }
    for (size_t l = 0; l <= in->mod_count; l++) {
        if (layer_table(in, l)->count != 0 && layer_table(in, l)->entries == nullptr) {
            return false;
        }
    }
    return true;
}

/** Judges the entries of one layer, adds its additions to total and names a refused entry. */
static int layer_check(const MoTechMergeInput *in, size_t layer, size_t *total,
                       MoTechMergedEntry *refused) {
    const MoTechEntryTable *t = layer_table(in, layer);
    for (size_t i = 0; i < t->count; i++) {
        int rc = entry_status(in, layer, i);
        if (rc != MOTECH_OK) {
            if (refused != nullptr) {
                *refused = (MoTechMergedEntry){t->entries[i], layer};
            }
            return rc;
        }
        *total += t->entries[i].intent == MOTECH_ENTRY_ADD ? 1 : 0;
    }
    return MOTECH_OK;
}

/** Appends an addition, or puts an override in the place of its target. */
static void merge_one(MoTechMergedEntry *out, size_t *n, const MoTechEntry *e, size_t layer) {
    size_t at = 0;
    while (at < *n && !same_entry(&out[at].entry, e)) {
        at++;
    }
    if (at == *n) {
        (*n)++;
    }
    out[at] = (MoTechMergedEntry){*e, layer};
}

int motech_catalog_merge(const MoTechMergeInput *input, MoTechMergedEntry *out, size_t cap,
                         size_t *count, MoTechMergedEntry *refused) {
    if (!merge_readable(input) || count == nullptr || (cap != 0 && out == nullptr)) {
        return MOTECH_ERR_INVALID;
    }
    size_t total = 0;
    for (size_t l = 0; l <= input->mod_count; l++) {
        int rc = layer_check(input, l, &total, refused);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    if (total > cap) {
        return MOTECH_ERR_FULL;
    }
    size_t n = 0;
    for (size_t l = 0; l <= input->mod_count; l++) {
        for (size_t i = 0; i < layer_table(input, l)->count; i++) {
            merge_one(out, &n, &layer_table(input, l)->entries[i], l);
        }
    }
    *count = n;
    return MOTECH_OK;
}
