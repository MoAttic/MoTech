#include <string.h>

#include "catalog_internal.h"

constexpr uint32_t PPM_SCALE = 1000000u;
constexpr unsigned WORD_BITS = 32;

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
    bool oversize = w > r->max_dim || h > r->max_dim;
    if (r->max_dim != 0 && oversize) {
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
    bool unsized = rule->design_w == 0 || rule->design_h == 0;
    bool empty = w == 0 || h == 0;
    if (!rule_kind_known(rule->kind) || unsized || empty) {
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
    bool absent = rule == nullptr || sx == nullptr || sy == nullptr;
    bool unsized = absent || rule->design_w == 0 || rule->design_h == 0;
    if (unsized || w == 0 || h == 0) {
        return MOTECH_ERR_INVALID;
    }
    *sx = (float)w / (float)rule->design_w;
    *sy = (float)h / (float)rule->design_h;
    return MOTECH_OK;
}

int motech_asset_rule_cell(const MoTechAssetRule *rule, uint32_t w, uint32_t h, uint32_t *cell_w,
                           uint32_t *cell_h) {
    bool absent = rule == nullptr || cell_w == nullptr || cell_h == nullptr;
    if (absent || w == 0 || h == 0) {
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
    if (r->max_dim == 0) {
        return true;
    }
    return r->design_w * scale <= r->max_dim && r->design_h * scale <= r->max_dim;
}

/** Tells whether a rule is declared fully: design size, grid and size cap agree. */
static bool rule_declared(const MoTechAssetRule *r) {
    if (r->kind == MOTECH_RULE_NONE) {
        return true;
    }
    bool unsized = r->design_w == 0 || r->design_h == 0;
    if (!rule_kind_known(r->kind) || unsized || !cap_reachable(r)) {
        return false;
    }
    if (r->kind != MOTECH_RULE_FONT_GRID) {
        return true;
    }
    bool gridded = r->cols != 0 && r->rows != 0;
    return gridded && r->design_w % r->cols == 0 && r->design_h % r->rows == 0;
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
    bool placed = e->path != nullptr && motech_pack_validate_path(e->path) == MOTECH_OK &&
                  motech_pack_classify(e->path) == e->kind;
    return placed && format_fits(e->kind, e->format) && rule_declared(&e->rule);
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
    bool named = ed->edition_id != nullptr && ed->edition_id[0] != 0 &&
                 strlen(ed->edition_id) < MOTECH_BOOT_DETAIL_MAX;
    bool declared = named && manifest && table_declared(ed->common, ed->common_count);
    return declared && table_declared(ed->extras, ed->extras_count);
}

/** Checks that the path prefixes a title allows are there and valid. */
static bool prefixes_declared(const MoTechModpackDecl *decl) {
    if (decl->allowed_prefix_count != 0 && decl->allowed_prefixes == nullptr) {
        return false;
    }
    for (size_t i = 0; i < decl->allowed_prefix_count; i++) {
        if (!motech_pack_prefix_valid(decl->allowed_prefixes[i])) {
            return false;
        }
    }
    return true;
}

int motech_modpack_decl_validate(const MoTechModpackDecl *decl, bool has_reload) {
    if (decl == nullptr || decl->editions == nullptr || decl->edition_count == 0) {
        return MOTECH_ERR_CONTRACT;
    }
    bool reload_missing = (decl->capabilities & MOTECH_MOD_LIVE_RELOAD) != 0 && !has_reload;
    if ((decl->capabilities & ~MOTECH_MOD_ALL) != 0 || reload_missing) {
        return MOTECH_ERR_CONTRACT;
    }
    if (!prefixes_declared(decl)) {
        return MOTECH_ERR_CONTRACT;
    }
    for (size_t i = 0; i < decl->edition_count; i++) {
        if (!edition_declared(&decl->editions[i])) {
            return MOTECH_ERR_CONTRACT;
        }
    }
    return MOTECH_OK;
}

bool motech_catalog_prefix_allowed(const MoTechModpackDecl *d, const char *path) {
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
    bool unknown_kind = e->kind <= MOTECH_ENTRY_NONE || e->kind > MOTECH_ENTRY_ASSET;
    bool unknown_intent = (unsigned)e->intent > (unsigned)MOTECH_ENTRY_OVERRIDE;
    if (unknown_kind || unknown_intent || !id_bounded(e->id)) {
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
    bool open = e->kind != MOTECH_ENTRY_ASSET || motech_catalog_prefix_allowed(d, e->id);
    return (d->capabilities & need) != 0 && open ? MOTECH_OK : MOTECH_ERR_UNSUPPORTED;
}

/** Judges one entry against every entry before it, which has already passed. */
static int entry_status(const MoTechMergeInput *in, size_t layer, size_t index) {
    const MoTechEntryTable *t = layer_table(in, layer);
    const MoTechEntry *e = &t->entries[index];
    bool refused = !entry_formed(e);
    if (!refused) {
        refused = layer == 0 && e->intent != MOTECH_ENTRY_ADD;
    }
    if (refused) {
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
    bool prefixes_missing = d->allowed_prefix_count != 0 && d->allowed_prefixes == nullptr;
    if ((d->capabilities & ~MOTECH_MOD_ALL) != 0 || prefixes_missing) {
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
    bool refused = in == nullptr || in->decl == nullptr || in->base == nullptr;
    refused = refused || in->mod_count > MOTECH_BOOT_MODS_MAX;
    if (!refused) {
        refused = in->mod_count != 0 && in->mods == nullptr;
    }
    if (refused || !merge_decl_readable(in->decl)) {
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
    bool out_missing = cap != 0 && out == nullptr;
    if (!merge_readable(input) || count == nullptr || out_missing) {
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
