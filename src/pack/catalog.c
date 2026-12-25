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
constexpr size_t PATH_BUFFER = 256;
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
    return ed->edition_id != nullptr && ed->edition_id[0] != 0 && manifest &&
           table_declared(ed->common, ed->common_count) &&
           table_declared(ed->extras, ed->extras_count);
}

int motech_modpack_decl_validate(const MoTechModpackDecl *decl, bool has_reload) {
    if (decl == nullptr || decl->editions == nullptr || decl->edition_count == 0) {
        return MOTECH_ERR_CONTRACT;
    }
    if ((decl->capabilities & MOTECH_MOD_LIVE_RELOAD) != 0 && !has_reload) {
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
 * The state of one gate: two views, the detected edition, the scan cursor and the issue list.
 * @behavior Holds everything a scan needs, so the step call keeps no global state.
 * @invariant cursor never exceeds total and only the first MOTECH_BOOT_ISSUES_MAX issues are
 * stored.
 */
struct MoTechBootGate {
    MoTechBootConfig cfg;
    MoTechVfs *base;
    MoTechVfs *merged;
    const MoTechEditionCatalog *edition;
    size_t cursor;
    size_t total;
    MoTechBootIssue issues[MOTECH_BOOT_ISSUES_MAX];
    size_t issue_total;
    bool mod_bad[MOTECH_BOOT_MODS_MAX];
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
    (void)snprintf(out->layer, sizeof(out->layer), "%s", layer);
    (void)snprintf(out->detail, sizeof(out->detail), "%s", p->detail);
    out->reason = p->reason;
    out->fatal = fatal;
}

/** Skips JSON white space. */
static const char *skip_space(const char *p) {
    while (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') {
        p++;
    }
    return p;
}

/** Finds the value of a key in flat JSON text and steps over a value that equals the key. */
static const char *json_member(const char *text, const char *key) {
    char needle[PATH_BUFFER];
    (void)snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = strstr(text, needle);
    while (p != nullptr) {
        p = skip_space(p + strlen(needle));
        if (*p == ':') {
            return skip_space(p + 1);
        }
        p = strstr(p, needle);
    }
    return nullptr;
}

/** Copies the string value of a key in flat JSON text into out. */
static bool json_string(const char *text, const char *key, char *out, size_t cap) {
    const char *p = json_member(text, key);
    if (p == nullptr) {
        return false;
    }
    const char *end = *p == '"' ? strchr(p + 1, '"') : nullptr;
    if (end == nullptr || (size_t)(end - p - 1) >= cap) {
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
    bool same = json_string((const char *)data, kEditionKey, id, sizeof(id)) &&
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

/** Mounts a fresh vfs on the root with the given mods. */
static int mount_view(const MoTechBootConfig *c, const char *const *mods, size_t n,
                      MoTechVfs **out) {
    MoTechVfs *vfs = motech_vfs_create();
    if (vfs == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    motech_vfs_set_fs(vfs, c->fs);
    int rc = motech_vfs_mount(vfs, c->root, mods, n);
    if (rc != MOTECH_OK) {
        motech_vfs_destroy(vfs);
        return rc;
    }
    *out = vfs;
    return MOTECH_OK;
}

/** Builds the base view and the merged view, then detects the edition and queues the scan. */
static int build_views(MoTechBootGate *g) {
    const MoTechBootConfig *c = &g->cfg;
    bool overrides = (c->decl->capabilities & MOTECH_MOD_ASSETS_OVERRIDE) != 0;
    int rc = mount_view(c, nullptr, 0, &g->base);
    if (rc == MOTECH_OK) {
        rc = mount_view(c, c->mods, overrides ? c->mod_count : 0, &g->merged);
    }
    g->edition = rc == MOTECH_OK ? detect_edition(g) : nullptr;
    g->total = g->edition ? g->edition->common_count + g->edition->extras_count : 0;
    g->cursor = 0;
    g->issue_total = 0;
    g->fatal = false;
    memset(g->mod_bad, 0, sizeof(g->mod_bad));
    return rc;
}

/** Frees both views. */
static void drop_views(MoTechBootGate *g) {
    motech_vfs_destroy(g->base);
    motech_vfs_destroy(g->merged);
    g->base = nullptr;
    g->merged = nullptr;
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

/** Marks the mod of a layer bad and records the invalid override issue. */
static void flag_override(MoTechBootGate *g, const MoTechAssetExpect *e, size_t layer,
                          const char *detail) {
    Probe p = {MOTECH_BOOT_INVALID_OVERRIDE, ""};
    (void)snprintf(p.detail, sizeof(p.detail), "%s", detail);
    if (layer >= 1 && layer - 1 < MOTECH_BOOT_MODS_MAX) {
        g->mod_bad[layer - 1] = true;
    }
    add_issue(g, e->path, &p, false, motech_vfs_layer_name(g->merged, layer));
}

/** Judges the override file that wins in the merged view and flags a bad one. */
static void judge_override(MoTechBootGate *g, const MoTechAssetExpect *e, size_t layer) {
    void *data = nullptr;
    size_t size = 0;
    Probe p = {0, ""};
    if (!override_permitted(g->cfg.decl, e)) {
        flag_override(g, e, layer, "the game does not allow this override");
        return;
    }
    int rc = motech_vfs_read(g->merged, e->path, &data, &size);
    if (rc != MOTECH_OK) {
        flag_override(g, e, layer, motech_status_name(rc));
        return;
    }
    if (!probe_asset(e, data, size, &p)) {
        flag_override(g, e, layer, p.detail);
    } else if (e->kind == MOTECH_ASSET_IMAGE && !hd_permitted(g->cfg.decl, &e->rule, data)) {
        flag_override(g, e, layer, "oversized image needs an HD capability the game lacks");
    }
    motech_vfs_free(data);
}

/** Checks the winning mod override of one expected file, if a mod layer wins. */
static void check_override(MoTechBootGate *g, const MoTechAssetExpect *e) {
    size_t layer = 0;
    if (motech_vfs_resolve(g->merged, e->path, nullptr, 0, &layer) == MOTECH_OK && layer > 0) {
        judge_override(g, e, layer);
    }
}

size_t motech_boot_gate_step(MoTechBootGate *gate, size_t max_items) {
    if (gate == nullptr) {
        return 0;
    }
    for (size_t n = 0; n < max_items && gate->cursor < gate->total; n++) {
        const MoTechAssetExpect *e = expect_at(gate->edition, gate->cursor);
        check_base(gate, e);
        check_override(gate, e);
        gate->cursor++;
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
    bool overrides = (gate->cfg.decl->capabilities & MOTECH_MOD_ASSETS_OVERRIDE) != 0;
    for (size_t i = 0; overrides && i < gate->cfg.mod_count; i++) {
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
