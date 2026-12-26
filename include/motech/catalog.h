#ifndef MOTECH_CATALOG_H
#define MOTECH_CATALOG_H

#include <stddef.h>
#include <stdint.h>

#include "motech/fs.h"
#include "motech/pack.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The boot asset catalog, the integrity gate and the additive modpack rules, where a mod
 * overrides only when opted in. A declaration MUST outlive every gate built from it.
 */

/**
 * Modpack capability flags a game ORs into MoTechModpackDecl.capabilities.
 * @behavior Names what a game lets a modpack change. Zero means the game mounts base alone.
 * @invariant MOTECH_MOD_NONE is 0 and every other flag is one distinct bit.
 */
constexpr uint32_t MOTECH_MOD_NONE = 0u;
constexpr uint32_t MOTECH_MOD_ASSETS_OVERRIDE = 1u << 0; /* mods may replace files of base */
constexpr uint32_t MOTECH_MOD_HD_TEXTURES = 1u << 1;     /* an image may exceed its design size */
constexpr uint32_t MOTECH_MOD_HD_FONTS = 1u << 2;    /* a font grid may exceed its design size */
constexpr uint32_t MOTECH_MOD_LIVE_RELOAD = 1u << 3; /* the game reloads assets without a restart */
constexpr uint32_t MOTECH_MOD_ADDITIVE = 1u << 4; /* mods may add files and entries beside base */
constexpr uint32_t MOTECH_MOD_OVERRIDE = 1u << 5; /* a marked mod entry may replace an entry */

/**
 * Every declared capability bit.
 * @behavior Lets a declaration and a merge refuse a bit that no flag names.
 * @invariant The value is the OR of every MOTECH_MOD flag.
 */
constexpr uint32_t MOTECH_MOD_ALL = (MOTECH_MOD_OVERRIDE << 1u) - 1u;

/**
 * The container format an asset must have beyond its kind.
 * @behavior Pins the exact pixel or sample layout the game decodes.
 * @invariant MOTECH_FORMAT_ANY is 0 and accepts every file that passes the kind check.
 */
typedef enum MoTechAssetFormat {
    MOTECH_FORMAT_ANY = 0,
    MOTECH_FORMAT_PNG_RGBA8,   /* 8 bit per channel with alpha */
    MOTECH_FORMAT_PNG_INDEXED, /* palette image */
    MOTECH_FORMAT_WAV_PCM16    /* 16 bit linear samples */
} MoTechAssetFormat;

/**
 * The geometry rule family of an asset.
 * @behavior Selects how the pixel size of an image is judged against its design size.
 * @invariant MOTECH_RULE_NONE is 0 and accepts every size.
 */
typedef enum MoTechRuleKind {
    MOTECH_RULE_NONE = 0,
    MOTECH_RULE_IMAGE_RATIO, /* skins, icons, 9 slice panels, sprites, SDF atlases */
    MOTECH_RULE_FONT_GRID    /* fixed grid atlas: columns and rows must divide the size */
} MoTechRuleKind;

/**
 * The geometry rule of one asset, stated in design units so any resolution can satisfy it.
 * @behavior Accepts a pixel size that keeps the design aspect ratio and stays between min_scale
 * times the design size and max_dim. A grid also divides evenly into its cells.
 * @invariant A zero min_scale means 1, a zero max_dim means no upper cap, and a zero
 * aspect_tol_ppm means the aspect must match exactly.
 */
typedef struct MoTechAssetRule {
    MoTechRuleKind kind;
    uint32_t design_w; /* logical 1x width */
    uint32_t design_h; /* logical 1x height */
    uint32_t min_scale;
    uint32_t max_dim;
    uint32_t aspect_tol_ppm;
    bool require_integer_scale;
    uint32_t cols; /* grid only */
    uint32_t rows; /* grid only */
} MoTechAssetRule;

/**
 * The verdict of a geometry rule.
 * @behavior Names why a pixel size passes or fails its rule.
 * @invariant MOTECH_VERDICT_OK is 0 and every failure is nonzero.
 */
typedef enum MoTechRuleVerdict {
    MOTECH_VERDICT_OK = 0,
    MOTECH_VERDICT_TOO_SMALL,
    MOTECH_VERDICT_TOO_LARGE,
    MOTECH_VERDICT_BAD_ASPECT,
    MOTECH_VERDICT_NOT_INTEGER_SCALE,
    MOTECH_VERDICT_GRID_NOT_DIVISIBLE,
    MOTECH_VERDICT_INVALID_RULE
} MoTechRuleVerdict;

/**
 * Judges a pixel size against a rule.
 * @behavior Returns MOTECH_VERDICT_OK when the size satisfies the rule, else the first failure.
 * @invariant The check is pure integer math, so a 2x, 4x or 8x pack passes the same rule.
 */
MoTechRuleVerdict motech_asset_rule_check(const MoTechAssetRule *rule, uint32_t w, uint32_t h);
/**
 * Names a verdict.
 * @behavior Returns the short printable reason of the verdict.
 * @invariant The result is a read only string.
 */
const char *motech_rule_verdict_name(MoTechRuleVerdict verdict);
/**
 * Measures the scale of an override against the design size.
 * @behavior Writes pixels per design unit on each axis, so 9 slice insets scale by the same
 * factors.
 * @invariant A refused call writes nothing.
 */
int motech_asset_rule_scale(const MoTechAssetRule *rule, uint32_t w, uint32_t h, float *sx,
                            float *sy);
/**
 * Measures one cell of a grid atlas.
 * @behavior Writes the pixel width and height of a single glyph cell of the size.
 * @invariant MOTECH_ERR_FORMAT refuses a size that the grid does not divide, and a grid of 0.
 */
int motech_asset_rule_cell(const MoTechAssetRule *rule, uint32_t w, uint32_t h, uint32_t *cell_w,
                           uint32_t *cell_h);

/**
 * One file a game expects in a recognized edition.
 * @behavior States the canonical path, the kind, the exact format, the geometry rule and the
 * fate of boot when the file is bad.
 * @invariant The path passes motech_pack_validate_path and has the stated kind.
 */
typedef struct MoTechAssetExpect {
    const char *path;
    MoTechAssetKind kind;
    MoTechAssetFormat format;
    MoTechAssetRule rule;
    bool fatal_if_missing;                             /* a bad base file blocks Continue */
    bool allow_mod_override;                           /* a mod may replace the file */
    MOTECH_NULLABLE(const MoTechDigest *) base_sha256; /* clean extraction, nullptr skips */
} MoTechAssetExpect;

/**
 * The files of one recognized ROM pack edition.
 * @behavior Holds a shared table and an edition table so editions never repeat shared paths.
 * @invariant The edition is detected when the top object of the JSON in manifest_path holds one
 * "edition" member, a string equal to edition_id. A nullptr manifest_path matches any pack. An
 * edition_id has fewer than MOTECH_BOOT_DETAIL_MAX bytes.
 */
typedef struct MoTechEditionCatalog {
    const char *edition_id;
    const char *display_name;
    const char *manifest_path;
    const MoTechAssetExpect *common MOTECH_COUNTED_BY(common_count);
    size_t common_count;
    const MoTechAssetExpect *extras MOTECH_COUNTED_BY(extras_count);
    size_t extras_count;
} MoTechEditionCatalog;

/**
 * How a game declares modpack support in code.
 * @behavior Lists the capabilities, the folders open to a mod, the recognized editions and an
 * optional re-extraction callback.
 * @invariant The declaration is read only and outlives every gate built from it.
 */
typedef struct MoTechModpackDecl {
    uint32_t capabilities;
    /* Such as "images/". An empty list means every canonical folder. */
    const char *const *allowed_prefixes MOTECH_COUNTED_BY(allowed_prefix_count);
    size_t allowed_prefix_count;
    const MoTechEditionCatalog *editions MOTECH_COUNTED_BY(edition_count);
    size_t edition_count;
    int (*reextract)(void *self, const char *root); /* optional, rebuilds base from the ROM */
} MoTechModpackDecl;

/**
 * Validates a declaration.
 * @behavior Returns MOTECH_OK for a sound declaration. Returns MOTECH_ERR_CONTRACT for a live
 * reload flag without a reload hook, an unknown capability bit, a non canonical prefix, an invalid
 * path or an invalid rule.
 * @invariant Nothing is read from disk. A null declaration or one without editions is refused.
 */
int motech_modpack_decl_validate(const MoTechModpackDecl *decl, bool has_reload);

/**
 * Why a file failed the gate.
 * @behavior Classifies one issue of the recovery list.
 * @invariant MOTECH_BOOT_NONE is 0 and every failure reason is distinct and nonzero.
 */
typedef enum MoTechBootReason {
    MOTECH_BOOT_NONE = 0,
    MOTECH_BOOT_MISSING,
    MOTECH_BOOT_CORRUPT,
    MOTECH_BOOT_WRONG_FORMAT,
    MOTECH_BOOT_BAD_GEOMETRY,
    MOTECH_BOOT_DIGEST_MISMATCH,
    MOTECH_BOOT_INVALID_OVERRIDE,
    MOTECH_BOOT_UNKNOWN_EDITION,
    MOTECH_BOOT_COLLISION /* an additive mod holds a file that an earlier layer holds */
} MoTechBootReason;

constexpr size_t MOTECH_BOOT_PATH_MAX = 128;
constexpr size_t MOTECH_BOOT_DETAIL_MAX = 96;
constexpr size_t MOTECH_BOOT_LAYER_MAX = 65;
constexpr size_t MOTECH_BOOT_ISSUES_MAX = 32;
constexpr size_t MOTECH_BOOT_MODS_MAX = 16;

/**
 * One failed file.
 * @behavior Names the path, the reason, the layer that holds the bad file and the exact rule.
 * @invariant A mod layer issue is never fatal. A base issue is fatal when the file is fatal if
 * missing, and an unknown edition is always fatal.
 */
typedef struct MoTechBootIssue {
    char path[MOTECH_BOOT_PATH_MAX];
    MoTechBootReason reason;
    bool fatal;
    char layer[MOTECH_BOOT_LAYER_MAX];
    char detail[MOTECH_BOOT_DETAIL_MAX];
} MoTechBootIssue;

/**
 * What the player picks on the recovery screen.
 * @behavior Names the three actions of the recovery screen.
 * @invariant MOTECH_BOOT_ACTION_NONE is 0.
 */
typedef enum MoTechBootAction {
    MOTECH_BOOT_ACTION_NONE = 0,
    MOTECH_BOOT_ACTION_CONTINUE,
    MOTECH_BOOT_ACTION_REEXTRACT,
    MOTECH_BOOT_ACTION_EXIT
} MoTechBootAction;

/**
 * Settings for one gate.
 * @behavior Names the pack root, the active mods, the declaration and an optional disk seam.
 * @invariant Every pointer outlives the gate. A nullptr fs selects the real disk.
 */
typedef struct MoTechBootConfig {
    MOTECH_NULLABLE(const MoTechFs *) fs;
    const char *root;
    const char *const *mods MOTECH_COUNTED_BY(mod_count);
    size_t mod_count;
    const MoTechModpackDecl *decl;
} MoTechBootConfig;

/**
 * The background integrity gate.
 * @behavior Checks every expected file of the detected edition in small steps.
 * @invariant The gate starts no thread. A host that wants a background scan drives the step call
 * from its own worker, and a headless test drives it from the main thread.
 */
typedef struct MoTechBootGate MoTechBootGate;

/**
 * Creates a gate and detects the edition.
 * @behavior Validates the declaration, mounts a base view and one view per mod, and queues the
 * scan. A mod that holds a path motech_pack_validate_path refuses or a file outside the open
 * folders, or that cannot be listed, as with a folder path over 255 bytes, is an issue that masks
 * its whole mod. With MOTECH_MOD_ADDITIVE and no MOTECH_MOD_ASSETS_OVERRIDE, so is a mod file that
 * base or an earlier mod holds. With MOTECH_MOD_ASSETS_OVERRIDE and no MOTECH_MOD_ADDITIVE, so is
 * a mod file that neither base nor the catalog of the edition holds.
 * @invariant A refused call leaves no gate. More than MOTECH_BOOT_MODS_MAX mods is refused, and so
 * are two mounted mods of one name. These checks record one issue for each mod they mask. The
 * caller checks the live reload flag against its hook through motech_modpack_decl_validate.
 */
[[nodiscard]] int motech_boot_gate_create(const MoTechBootConfig *config, MoTechBootGate **out);
/**
 * Destroys a gate.
 * @behavior Frees every view and the gate.
 * @invariant A nullptr is accepted.
 */
void motech_boot_gate_destroy(MoTechBootGate *gate);
/**
 * Checks the next files.
 * @behavior Checks up to max_items files and returns how many remain. When a mod gets masked, the
 * earlier files it shadowed are judged again, so no unchecked copy is ever mounted.
 * @invariant Each base file is checked once and no pixel is decoded.
 */
size_t motech_boot_gate_step(MoTechBootGate *gate, size_t max_items);
/**
 * Reports progress.
 * @behavior Writes how many files were checked and how many exist in total.
 * @invariant checked never exceeds total.
 */
void motech_boot_gate_progress(const MoTechBootGate *gate, size_t *checked, size_t *total);
/**
 * Counts issues.
 * @behavior Returns every issue found, including those past the stored list.
 * @invariant The count only grows during a scan.
 */
size_t motech_boot_gate_issue_count(const MoTechBootGate *gate);
/**
 * Reads one stored issue.
 * @behavior Copies the issue at the index and returns true, or returns false past the list.
 * @invariant At most MOTECH_BOOT_ISSUES_MAX issues are stored: the first ones, except that a later
 * fatal issue takes the place of the last nonfatal one.
 */
bool motech_boot_gate_issue(const MoTechBootGate *gate, size_t index, MoTechBootIssue *out);
/**
 * Names the detected edition.
 * @behavior Returns the edition id, or nullptr while no edition matched.
 * @invariant The string belongs to the declaration.
 */
MOTECH_NULLABLE(const char *) motech_boot_gate_edition(const MoTechBootGate *gate);
/**
 * Tests a recovery action.
 * @behavior Returns true when the action is allowed now. Continue is off while a fatal issue stands
 * and while the scan is unfinished. Exit is always on.
 * @invariant Re-extract is on only when the declaration has a callback.
 */
bool motech_boot_gate_action_enabled(const MoTechBootGate *gate, MoTechBootAction action);
/**
 * Continues into the game.
 * @behavior Remounts the target with the base and, in load order, every mod that has no issue.
 * @invariant A refusal, MOTECH_ERR_CONTRACT while continue is off, leaves the target untouched.
 */
int motech_boot_gate_continue(const MoTechBootGate *gate, MoTechVfs *target);
/**
 * Re-extracts and scans again.
 * @behavior Runs the declaration callback, rebuilds every view and queues the scan from the start.
 * @invariant No callback gives MOTECH_ERR_CONTRACT. A failed one keeps the old results. A failed
 * rebuild disables continue until one succeeds. Both failures return their status.
 */
int motech_boot_gate_reextract(MoTechBootGate *gate, void *self);

constexpr size_t MOTECH_ENTRY_ID_MAX = 128; /* id bytes, the NUL included */

/**
 * What a game entry is.
 * @behavior Separates the id spaces, so a roster and an arena may share one id.
 * @invariant MOTECH_ENTRY_NONE is 0 and is refused.
 */
typedef enum MoTechEntryKind {
    MOTECH_ENTRY_NONE = 0,
    MOTECH_ENTRY_ROSTER,
    MOTECH_ENTRY_ARENA,
    MOTECH_ENTRY_MODE,
    MOTECH_ENTRY_ASSET /* the id is a canonical pack path */
} MoTechEntryKind;

/**
 * How an entry joins the merged catalog.
 * @behavior An addition needs a new id. An override replaces the entry that already has the id.
 * @invariant MOTECH_ENTRY_ADD is 0, so an entry overrides only when it says so.
 */
typedef enum MoTechEntryIntent { MOTECH_ENTRY_ADD = 0, MOTECH_ENTRY_OVERRIDE } MoTechEntryIntent;

/**
 * One roster, arena, mode or asset entry.
 * @behavior Names the entry and carries the data of the game, which MoTech never reads.
 * @invariant The kind and the id together identify the entry.
 */
typedef struct MoTechEntry {
    MoTechEntryKind kind;
    MoTechEntryIntent intent;
    const char *id;
    const void *data;
} MoTechEntry;

/**
 * The entries of one layer, base or a mod.
 * @behavior Lists the entries in the order the layer registers them.
 * @invariant A zero count may have no array.
 */
typedef struct MoTechEntryTable {
    const MoTechEntry *entries MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechEntryTable;

/**
 * One entry of the merged catalog, or the entry that a merge refused.
 * @behavior Holds an entry and the layer it came from: 0 is base and i + 1 is mod i.
 * @invariant The id and data pointers are those of the source table.
 */
typedef struct MoTechMergedEntry {
    MoTechEntry entry;
    size_t layer;
} MoTechMergedEntry;

/**
 * The input of one merge.
 * @behavior Names the declaration, the base table and the mod tables in load order.
 * @invariant Only the capabilities and the allowed folders of the declaration are read.
 */
typedef struct MoTechMergeInput {
    const MoTechModpackDecl *decl;
    const MoTechEntryTable *base;
    const MoTechEntryTable *mods MOTECH_COUNTED_BY(mod_count);
    size_t mod_count;
} MoTechMergeInput;

/**
 * Merges the entries of base and of every mod into one catalog.
 * @behavior Writes base, then additions in load order. The last override of an id takes its place.
 * A bad entry refuses the merge: MOTECH_ERR_INVALID if malformed or an override in base,
 * MOTECH_ERR_EXISTS for a taken or repeated id, MOTECH_ERR_NOT_FOUND for an override of nothing
 * and MOTECH_ERR_UNSUPPORTED for a missing capability or a closed folder. A short output gives
 * MOTECH_ERR_FULL.
 * @invariant A refused call writes neither out nor count, and writes refused only for a bad entry.
 */
[[nodiscard]] int motech_catalog_merge(const MoTechMergeInput *input, MoTechMergedEntry *out,
                                       size_t cap, size_t *count, MoTechMergedEntry *refused);

#endif
