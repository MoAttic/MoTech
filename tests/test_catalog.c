#include "memfs.h"
#include "motech/catalog.h"

static const char ROOT[] = "pack";
static const char BASE[] = "pack/base";
static const char MOD_HD[] = "pack/mods/hd";
constexpr uint32_t SKIN_W = 64;
constexpr uint32_t SKIN_H = 32;
constexpr uint32_t FONT_W = 128;
constexpr uint32_t FONT_H = 48;

static const char kSkin[] = "images/skin.png";
static const char kFont[] = "images/font.png";
static const char kClick[] = "audio/click.wav";
static const char kManifest[] = "data/pack_manifest.json";
static const char kEuOnly[] = "data/eu_only.json";
static const char kUsManifest[] = "{\"edition\": \"us\"}";

static const MoTechAssetExpect kCommon[] = {
    {kManifest, MOTECH_ASSET_DATA, MOTECH_FORMAT_ANY, {}, true, false, nullptr},
    {kSkin,
     MOTECH_ASSET_IMAGE,
     MOTECH_FORMAT_PNG_RGBA8,
     {MOTECH_RULE_IMAGE_RATIO, SKIN_W, SKIN_H, 1, 512, 0, false, 0, 0},
     true,
     true,
     nullptr},
    {kFont,
     MOTECH_ASSET_IMAGE,
     MOTECH_FORMAT_PNG_RGBA8,
     {MOTECH_RULE_FONT_GRID, FONT_W, FONT_H, 1, 1024, 0, false, 16, 6},
     true,
     true,
     nullptr},
    {kClick, MOTECH_ASSET_SOUND, MOTECH_FORMAT_WAV_PCM16, {}, false, true, nullptr},
};
static const MoTechAssetExpect kEuExtras[] = {
    {kEuOnly, MOTECH_ASSET_DATA, MOTECH_FORMAT_ANY, {}, true, false, nullptr},
};
static const MoTechEditionCatalog kEditions[] = {
    {"us", "United States", kManifest, kCommon, 4, nullptr, 0},
    {"eu", "Europe", kManifest, kCommon, 4, kEuExtras, 1},
};
static const char *const kPrefixes[] = {"images/", "audio/"};

static int g_reextracts;

/** Writes a 33 byte PNG header with the given size and color type. */
static void put_png(MemFs *fs, const char *root, const char *rel, uint32_t w, uint32_t h,
                    unsigned char color) {
    unsigned char png[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                             13,   'I', 'H', 'D', 'R',  0,    0,    0,    0, 0, 0,
                             0,    0,   8,   6,   0,    0,    0,    0,    0, 0, 0};
    for (unsigned i = 0; i < 4; i++) {
        png[16 + i] = (unsigned char)(w >> (24u - 8u * i));
        png[20 + i] = (unsigned char)(h >> (24u - 8u * i));
    }
    png[25] = color;
    memfs_bytes(fs, root, rel, png, sizeof(png));
}

/** Writes the clean base of the us edition. */
static void put_base(MemFs *fs) {
    memfs_text(fs, BASE, kManifest, kUsManifest);
    put_png(fs, BASE, kSkin, SKIN_W, SKIN_H, 6);
    put_png(fs, BASE, kFont, FONT_W, FONT_H, 6);
    memfs_wav(fs, BASE, kClick);
}

/** Builds the declaration of the test game. */
static MoTechModpackDecl decl_with(uint32_t caps) {
    return (MoTechModpackDecl){caps, kPrefixes, 2, kEditions, 2, nullptr};
}

/** Runs one gate to the end over the mods. */
static MoTechBootGate *scan(MemFs *fs, const MoTechModpackDecl *decl, const char *const *mods,
                            size_t mod_count) {
    MoTechBootConfig cfg = {&fs->api, ROOT, mods, mod_count, decl};
    MoTechBootGate *gate = nullptr;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_OK);
    while (gate != nullptr && motech_boot_gate_step(gate, 2) > 0) {
    }
    return gate;
}

/** Reads the first stored issue. */
static MoTechBootIssue first_issue(const MoTechBootGate *gate) {
    MoTechBootIssue issue = {};
    CHECK(motech_boot_gate_issue(gate, 0, &issue));
    return issue;
}

static void test_rule_accepts_every_scale(void) {
    MoTechAssetRule r = {MOTECH_RULE_IMAGE_RATIO, SKIN_W, SKIN_H, 1, 4096, 0, false, 0, 0};
    for (uint32_t s = 1; s <= 8; s *= 2) {
        CHECK_EQ(motech_asset_rule_check(&r, SKIN_W * s, SKIN_H * s), MOTECH_VERDICT_OK);
    }
    CHECK_EQ(motech_asset_rule_check(&r, SKIN_W - 1, SKIN_H), MOTECH_VERDICT_TOO_SMALL);
    CHECK_EQ(motech_asset_rule_check(&r, SKIN_W * 128, SKIN_H * 128), MOTECH_VERDICT_TOO_LARGE);
    CHECK_EQ(motech_asset_rule_check(&r, SKIN_W * 2, SKIN_H * 2 + 1), MOTECH_VERDICT_BAD_ASPECT);
    r.aspect_tol_ppm = 50000;
    CHECK_EQ(motech_asset_rule_check(&r, SKIN_W * 2, SKIN_H * 2 + 1), MOTECH_VERDICT_OK);
    r.require_integer_scale = true;
    CHECK_EQ(motech_asset_rule_check(&r, SKIN_W * 3 / 2, SKIN_H * 3 / 2),
             MOTECH_VERDICT_NOT_INTEGER_SCALE);
    CHECK_EQ(motech_asset_rule_check(&r, SKIN_W * 2, SKIN_H * 2 + 1),
             MOTECH_VERDICT_NOT_INTEGER_SCALE);
    CHECK_EQ(motech_asset_rule_check(nullptr, 1, 1), MOTECH_VERDICT_INVALID_RULE);
}

static void test_rule_scale_and_grid(void) {
    MoTechAssetRule g = kCommon[2].rule;
    float sx = 0;
    float sy = 0;
    uint32_t cw = 0;
    uint32_t ch = 0;
    CHECK_EQ(motech_asset_rule_check(&g, FONT_W * 4, FONT_H * 4), MOTECH_VERDICT_OK);
    CHECK_EQ(motech_asset_rule_check(&g, FONT_W * 4 + 1, FONT_H * 4),
             MOTECH_VERDICT_GRID_NOT_DIVISIBLE);
    CHECK_EQ(motech_asset_rule_cell(&g, FONT_W * 4, FONT_H * 4, &cw, &ch), MOTECH_OK);
    CHECK_EQ(cw, 32u);
    CHECK_EQ(ch, 32u);
    CHECK_EQ(motech_asset_rule_cell(&g, FONT_W * 4 + 1, FONT_H * 4, &cw, &ch), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_asset_rule_scale(&g, FONT_W * 4, FONT_H * 2, &sx, &sy), MOTECH_OK);
    CHECK_NEAR(sx, 4.0, 1e-6);
    CHECK_NEAR(sy, 2.0, 1e-6);
    CHECK_EQ(motech_asset_rule_scale(nullptr, 1, 1, &sx, &sy), MOTECH_ERR_INVALID);
    CHECK_STR(motech_rule_verdict_name(MOTECH_VERDICT_BAD_ASPECT),
              "aspect ratio differs from the design");
}

/* The rule math is exact at its edges and never wraps for sizes up to 32 bits. */
static void test_rule_edges(void) {
    MoTechAssetRule r = {MOTECH_RULE_IMAGE_RATIO, 1, 1, 0, 0, 1, false, 0, 0};
    /* one part in a million is inside, the next pixel is outside */
    CHECK_EQ(motech_asset_rule_check(&r, 1000001, 1000000), MOTECH_VERDICT_OK);
    CHECK_EQ(motech_asset_rule_check(&r, 1000002, 1000000), MOTECH_VERDICT_BAD_ASPECT);
    r.aspect_tol_ppm = 0;
    CHECK_EQ(motech_asset_rule_check(&r, UINT32_MAX, UINT32_MAX), MOTECH_VERDICT_OK);
    CHECK_EQ(motech_asset_rule_check(&r, UINT32_MAX, UINT32_MAX - 1), MOTECH_VERDICT_BAD_ASPECT);
    /* a difference near 64 bits, so its millionfold needs the high word */
    r.design_h = UINT32_MAX;
    r.aspect_tol_ppm = UINT32_MAX;
    CHECK_EQ(motech_asset_rule_check(&r, UINT32_MAX, UINT32_MAX), MOTECH_VERDICT_BAD_ASPECT);
    /* a minimum scale past 32 bits refuses, where a wrapped product would accept */
    r = (MoTechAssetRule){MOTECH_RULE_IMAGE_RATIO, 0x80000000u, 0x80000000u, 2, 0, 0, false, 0, 0};
    CHECK_EQ(motech_asset_rule_check(&r, UINT32_MAX, UINT32_MAX), MOTECH_VERDICT_TOO_SMALL);
    r = (MoTechAssetRule){MOTECH_RULE_IMAGE_RATIO, 1337, 777, 1, 20000, 0, true, 0, 0};
    CHECK_EQ(motech_asset_rule_check(&r, 1337 * 14, 777 * 14), MOTECH_VERDICT_OK);
    CHECK_EQ(motech_asset_rule_check(&r, 1337 * 15, 777 * 15), MOTECH_VERDICT_TOO_LARGE);
    CHECK_EQ(motech_asset_rule_check(&r, 1, 1), MOTECH_VERDICT_TOO_SMALL);
    CHECK_EQ(motech_asset_rule_check(&r, 0, 777), MOTECH_VERDICT_INVALID_RULE);
    CHECK_EQ(motech_asset_rule_check(&r, 1337, 0), MOTECH_VERDICT_INVALID_RULE);
    /* values no enumerator has, copied in as a hostile table would hold them */
    const int kind_past = MOTECH_RULE_FONT_GRID + 1;
    static_assert(sizeof(r.kind) == sizeof(kind_past));
    memcpy(&r.kind, &kind_past, sizeof(r.kind));
    CHECK_EQ(motech_asset_rule_check(&r, 1337, 777), MOTECH_VERDICT_INVALID_RULE);
    r.kind = MOTECH_RULE_FONT_GRID;
    CHECK_EQ(motech_asset_rule_check(&r, 1337, 777), MOTECH_VERDICT_INVALID_RULE);
    uint32_t cw = 7;
    uint32_t ch = 7;
    CHECK_EQ(motech_asset_rule_cell(&r, 1337, 777, &cw, &ch), MOTECH_ERR_FORMAT);
    CHECK(cw == 7 && ch == 7);

    static const char *const names[] = {"ok",
                                        "smaller than the design size",
                                        "larger than the maximum size",
                                        "aspect ratio differs from the design",
                                        "not a whole multiple of the design size",
                                        "grid does not divide the size",
                                        "invalid rule"};
    for (unsigned v = 0; v < sizeof(names) / sizeof(names[0]); v++) {
        CHECK_STR(motech_rule_verdict_name((MoTechRuleVerdict)v), names[v]);
    }
    const int verdict_past = MOTECH_VERDICT_INVALID_RULE + 1;
    MoTechRuleVerdict wild = MOTECH_VERDICT_OK;
    static_assert(sizeof(wild) == sizeof(verdict_past));
    memcpy(&wild, &verdict_past, sizeof(wild));
    CHECK_STR(motech_rule_verdict_name(wild), "unknown verdict");
}

static void test_decl_validation(void) {
    MoTechModpackDecl ok = decl_with(MOTECH_MOD_ASSETS_OVERRIDE);
    CHECK_EQ(motech_modpack_decl_validate(&ok, false), MOTECH_OK);
    MoTechModpackDecl live = decl_with(MOTECH_MOD_LIVE_RELOAD);
    CHECK_EQ(motech_modpack_decl_validate(&live, false), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_modpack_decl_validate(&live, true), MOTECH_OK);
    static const char *const bad_prefix[] = {"Images/"};
    MoTechModpackDecl p = decl_with(0);
    p.allowed_prefixes = bad_prefix;
    p.allowed_prefix_count = 1;
    CHECK_EQ(motech_modpack_decl_validate(&p, false), MOTECH_ERR_CONTRACT);
    static const char *const every_prefix[] = {"textures/", "fonts/"};
    p.allowed_prefixes = every_prefix;
    p.allowed_prefix_count = 2;
    CHECK_EQ(motech_modpack_decl_validate(&p, false), MOTECH_OK);
    MoTechModpackDecl none = decl_with(0);
    none.edition_count = 0;
    CHECK_EQ(motech_modpack_decl_validate(&none, false), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_modpack_decl_validate(nullptr, false), MOTECH_ERR_CONTRACT);
    MoTechAssetExpect grid = kCommon[2];
    grid.rule.cols = 15; /* 128 is not divisible by 15 */
    MoTechEditionCatalog ed = {"us", "x", nullptr, &grid, 1, nullptr, 0};
    MoTechModpackDecl g = {0, nullptr, 0, &ed, 1, nullptr};
    CHECK_EQ(motech_modpack_decl_validate(&g, false), MOTECH_ERR_CONTRACT);
    MoTechAssetExpect wrong_kind = kCommon[1];
    wrong_kind.kind = MOTECH_ASSET_SOUND;
    ed.common = &wrong_kind;
    CHECK_EQ(motech_modpack_decl_validate(&g, false), MOTECH_ERR_CONTRACT);
}

/* Kinds and formats past their range, and a manifest path that no pack can hold. */
static void test_hostile_declarations(void) {
    constexpr int past = 99;
    MoTechAssetExpect expect = kCommon[1];
    MoTechEditionCatalog ed = {"us", "x", nullptr, &expect, 1, nullptr, 0};
    MoTechModpackDecl decl = {0, nullptr, 0, &ed, 1, nullptr};
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_OK);

    /* copied in as bytes, the way a hostile table would hold it */
    memcpy(&expect.rule.kind, &past, sizeof(expect.rule.kind));
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_asset_rule_check(&expect.rule, SKIN_W, SKIN_H), MOTECH_VERDICT_INVALID_RULE);

    expect = kCommon[1];
    memcpy(&expect.format, &past, sizeof(expect.format));
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
    expect.format = MOTECH_FORMAT_WAV_PCM16; /* a sound format on an image */
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
    expect = kCommon[3];
    expect.format = MOTECH_FORMAT_PNG_INDEXED; /* an image format on a sound */
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);

    expect = kCommon[1];
    ed.manifest_path = "../pack_manifest.json";
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
    ed.manifest_path = "";
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
    ed.manifest_path = kManifest;
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_OK);
}

static void test_clean_pack_passes(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    MoTechModpackDecl decl = decl_with(0);
    MoTechBootConfig cfg = {&fs.api, ROOT, nullptr, 0, &decl};
    MoTechBootGate *gate = nullptr;
    size_t checked = 0;
    size_t total = 0;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_OK);
    CHECK_STR(motech_boot_gate_edition(gate), "us");
    CHECK(!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    CHECK_EQ(motech_boot_gate_step(gate, 1), 3u);
    motech_boot_gate_progress(gate, &checked, &total);
    CHECK_EQ(checked, 1u);
    CHECK_EQ(total, 4u);
    CHECK_EQ(motech_boot_gate_step(gate, 100), 0u);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    CHECK(!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_REEXTRACT));
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_EXIT));
    MoTechVfs *target = motech_vfs_create();
    motech_vfs_set_fs(target, &fs.api);
    CHECK_EQ(motech_boot_gate_continue(gate, target), MOTECH_OK);
    CHECK_EQ(motech_vfs_layer_count(target), 1u);
    motech_vfs_destroy(target);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_missing_and_corrupt_base_block_continue(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    CHECK_EQ(memfs_remove_all(&fs, "pack/base/images/skin.png"), MOTECH_OK);
    memfs_text(&fs, BASE, kFont, "not a png at all, only text bytes of some length here");
    MoTechModpackDecl decl = decl_with(0);
    MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
    MoTechBootIssue a = first_issue(gate);
    MoTechBootIssue b = {};
    CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
    CHECK(motech_boot_gate_issue(gate, 1, &b));
    CHECK_STR(a.path, kSkin);
    CHECK_EQ(a.reason, MOTECH_BOOT_MISSING);
    CHECK(a.fatal);
    CHECK_EQ(b.reason, MOTECH_BOOT_CORRUPT);
    CHECK(!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_EXIT));
    CHECK(!motech_boot_gate_issue(gate, 2, &b));
    MoTechVfs *target = motech_vfs_create();
    CHECK_EQ(motech_boot_gate_continue(gate, target), MOTECH_ERR_CONTRACT);
    motech_vfs_destroy(target);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_wrong_format_and_digest(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, BASE, kSkin, SKIN_W, SKIN_H, 3); /* indexed instead of RGBA8 */
    MoTechDigest zero = {};
    MoTechAssetExpect strict[] = {kCommon[3]};
    strict[0].base_sha256 = &zero;
    strict[0].fatal_if_missing = true;
    MoTechEditionCatalog ed = {"us", "United States", kManifest, kCommon, 4, strict, 1};
    MoTechModpackDecl decl = {0, nullptr, 0, &ed, 1, nullptr};
    MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
    MoTechBootIssue a = first_issue(gate);
    MoTechBootIssue b = {};
    CHECK_EQ(a.reason, MOTECH_BOOT_WRONG_FORMAT);
    CHECK(motech_boot_gate_issue(gate, 1, &b));
    CHECK_EQ(b.reason, MOTECH_BOOT_DIGEST_MISMATCH);
    CHECK(b.fatal);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_hd_override_is_accepted(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, MOD_HD, kSkin, SKIN_W * 4, SKIN_H * 4, 6);
    put_png(&fs, MOD_HD, kFont, FONT_W * 8, FONT_H * 8, 6);
    const char *mods[] = {"hd"};
    MoTechModpackDecl decl =
        decl_with(MOTECH_MOD_ASSETS_OVERRIDE | MOTECH_MOD_HD_TEXTURES | MOTECH_MOD_HD_FONTS);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 1);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    MoTechVfs *target = motech_vfs_create();
    motech_vfs_set_fs(target, &fs.api);
    CHECK_EQ(motech_boot_gate_continue(gate, target), MOTECH_OK);
    CHECK_EQ(motech_vfs_layer_count(target), 2u);
    motech_vfs_destroy(target);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_bad_override_is_masked_to_base(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, MOD_HD, kFont, FONT_W * 4 + 1, FONT_H * 4, 6); /* grid does not divide */
    const char *mods[] = {"hd"};
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ASSETS_OVERRIDE | MOTECH_MOD_HD_FONTS);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 1);
    MoTechBootIssue a = first_issue(gate);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 1u);
    CHECK_EQ(a.reason, MOTECH_BOOT_INVALID_OVERRIDE);
    CHECK(!a.fatal);
    CHECK_STR(a.layer, "hd");
    CHECK(strstr(a.detail, "grid does not divide") != nullptr);
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    MoTechVfs *target = motech_vfs_create();
    motech_vfs_set_fs(target, &fs.api);
    CHECK_EQ(motech_boot_gate_continue(gate, target), MOTECH_OK);
    CHECK_EQ(motech_vfs_layer_count(target), 1u);
    motech_vfs_destroy(target);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_override_needs_declared_capability(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, MOD_HD, kSkin, SKIN_W * 2, SKIN_H * 2, 6);
    memfs_text(&fs, MOD_HD, kManifest, kUsManifest);
    const char *mods[] = {"hd"};
    MoTechModpackDecl no_hd = decl_with(MOTECH_MOD_ASSETS_OVERRIDE);
    no_hd.allowed_prefix_count = 0; /* every folder is open, so only the file lock is at fault */
    MoTechBootGate *gate = scan(&fs, &no_hd, mods, 1);
    MoTechBootIssue a = first_issue(gate); /* the manifest is locked against overrides */
    MoTechBootIssue b = {};
    CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
    CHECK_EQ(a.reason, MOTECH_BOOT_INVALID_OVERRIDE);
    CHECK(strstr(a.detail, "does not allow") != nullptr);
    CHECK(motech_boot_gate_issue(gate, 1, &b)); /* the skin lacks the HD flag */
    CHECK(strstr(b.detail, "HD capability") != nullptr);
    motech_boot_gate_destroy(gate);
    MoTechModpackDecl base_only = decl_with(0);
    gate = scan(&fs, &base_only, mods, 1); /* no capability: mods are ignored */
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static int fake_reextract(void *self, const char *root) {
    (void)root;
    g_reextracts++;
    put_base((MemFs *)self);
    return MOTECH_OK;
}

/** Removes the whole base folder, as an extraction that broke half way does. */
static int losing_reextract(void *self, const char *root) {
    (void)root;
    return memfs_remove_all(self, BASE);
}

static void test_reextract_rescans_without_restart(void) {
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, BASE, kManifest, kUsManifest);
    MoTechModpackDecl decl = decl_with(0);
    decl.reextract = fake_reextract;
    MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 3u);
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_REEXTRACT));
    CHECK_EQ(motech_boot_gate_reextract(gate, &fs), MOTECH_OK);
    CHECK_EQ(g_reextracts, 1);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    while (motech_boot_gate_step(gate, 8) > 0) {
    }
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));

    /* a rebuild that cannot mount the base has scanned nothing and may not continue */
    decl.reextract = losing_reextract;
    CHECK_EQ(motech_boot_gate_reextract(gate, &fs), MOTECH_ERR_NOT_FOUND);
    CHECK(!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    decl.reextract = fake_reextract;
    CHECK_EQ(motech_boot_gate_reextract(gate, &fs), MOTECH_OK);
    while (motech_boot_gate_step(gate, 8) > 0) {
    }
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    CHECK(motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    motech_boot_gate_destroy(gate);
    MoTechModpackDecl plain = decl_with(0);
    gate = scan(&fs, &plain, nullptr, 0);
    CHECK_EQ(motech_boot_gate_reextract(gate, &fs), MOTECH_ERR_CONTRACT);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_edition_detection(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    memfs_text(&fs, BASE, kManifest, "{\"edition\": \"eu\"}");
    memfs_text(&fs, BASE, kEuOnly, "{}");
    MoTechModpackDecl decl = decl_with(0);
    MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
    CHECK_STR(motech_boot_gate_edition(gate), "eu");
    CHECK_EQ(motech_boot_gate_issue_count(gate), 0u);
    motech_boot_gate_destroy(gate);
    /* a value that reads like the key does not hide the key */
    memfs_text(&fs, BASE, kManifest, "{\"kind\": \"edition\", \"edition\": \"eu\"}");
    gate = scan(&fs, &decl, nullptr, 0);
    CHECK_STR(motech_boot_gate_edition(gate), "eu");
    motech_boot_gate_destroy(gate);
    memfs_text(&fs, BASE, kManifest, "{\"edition\": \"jp\"}");
    gate = scan(&fs, &decl, nullptr, 0);
    CHECK(motech_boot_gate_edition(gate) == nullptr);
    CHECK_EQ(first_issue(gate).reason, MOTECH_BOOT_UNKNOWN_EDITION);
    CHECK(!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

constexpr size_t MERGE_CAP = 16;
constexpr size_t UNTOUCHED = 99;
constexpr int PAST_RANGE = 99;

static const MoTechEntry kBaseEntries[] = {
    {MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, "hero", "base hero"},
    {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_ADD, "yard", "base yard"},
    {MOTECH_ENTRY_MODE, MOTECH_ENTRY_ADD, "duel", "base duel"},
    {MOTECH_ENTRY_ASSET, MOTECH_ENTRY_ADD, "images/skin.png", "base skin"},
};
static const MoTechEntryTable kBaseTable = {kBaseEntries, 4};

/** Merges base and the mods under the capabilities, with the test folders open. */
static int merge(uint32_t caps, const MoTechEntryTable *mods, size_t mod_count,
                 MoTechMergedEntry out[MERGE_CAP], size_t *count, MoTechMergedEntry *bad) {
    MoTechModpackDecl decl = decl_with(caps);
    MoTechMergeInput in = {&decl, &kBaseTable, mods, mod_count};
    return motech_catalog_merge(&in, out, MERGE_CAP, count, bad);
}

/** Tells whether the merged entry has the id and came from the layer. */
static bool merged_is(const MoTechMergedEntry *m, const char *id, size_t layer) {
    return strcmp(m->entry.id, id) == 0 && m->layer == layer;
}

static void test_merge_appends_in_load_order(void) {
    static const MoTechEntry first[] = {
        {MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, "rogue", nullptr},
        {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_ADD, "hero", nullptr}, /* ids are per kind */
    };
    static const MoTechEntry second[] = {
        {MOTECH_ENTRY_MODE, MOTECH_ENTRY_ADD, "race", nullptr},
        {MOTECH_ENTRY_ASSET, MOTECH_ENTRY_ADD, "audio/click.wav", nullptr},
    };
    MoTechEntryTable mods[] = {{first, 2}, {nullptr, 0}, {second, 2}};
    MoTechMergedEntry out[MERGE_CAP] = {};
    size_t count = 0;
    CHECK_EQ(merge(MOTECH_MOD_ADDITIVE, mods, 3, out, &count, nullptr), MOTECH_OK);
    CHECK_EQ(count, 8u);
    CHECK(merged_is(&out[0], "hero", 0));
    CHECK(merged_is(&out[3], "images/skin.png", 0));
    CHECK(merged_is(&out[4], "rogue", 1));
    CHECK(merged_is(&out[5], "hero", 1));
    CHECK(merged_is(&out[6], "race", 3));
    CHECK(merged_is(&out[7], "audio/click.wav", 3));
}

/** Expects the merge to be refused at the entry with nothing written. */
static void refused(uint32_t caps, const MoTechEntryTable *mods, size_t mod_count, int status,
                    size_t layer, size_t index) {
    MoTechMergedEntry out[MERGE_CAP] = {};
    size_t count = UNTOUCHED;
    MoTechMergedEntry at = {{}, UNTOUCHED};
    CHECK_EQ(merge(caps, mods, mod_count, out, &count, &at), status);
    CHECK_EQ(count, UNTOUCHED);
    CHECK(out[0].entry.id == nullptr);
    CHECK_EQ(at.layer, layer);
    if (layer != UNTOUCHED) {
        CHECK(at.entry.id == mods[layer - 1].entries[index].id);
        CHECK_EQ(at.entry.kind, mods[layer - 1].entries[index].kind);
    }
}

static void test_merge_refuses_collisions(void) {
    static const MoTechEntry taken[] = {{MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, "hero", nullptr}};
    static const MoTechEntry fresh[] = {{MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, "rogue", nullptr}};
    static const MoTechEntry twice[] = {
        {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_ADD, "pit", nullptr},
        {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_ADD, "pit", nullptr},
    };
    MoTechEntryTable with_base[] = {{taken, 1}};
    MoTechEntryTable between_mods[] = {{fresh, 1}, {fresh, 1}};
    MoTechEntryTable inside_one[] = {{twice, 2}};
    uint32_t caps = MOTECH_MOD_ADDITIVE | MOTECH_MOD_OVERRIDE;
    refused(caps, with_base, 1, MOTECH_ERR_EXISTS, 1, 0);
    refused(caps, between_mods, 2, MOTECH_ERR_EXISTS, 2, 0);
    refused(caps, inside_one, 1, MOTECH_ERR_EXISTS, 1, 1);
}

static void test_merge_override_is_opt_in(void) {
    static const MoTechEntry over[] = {
        {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_OVERRIDE, "yard", "mod yard"}};
    static const MoTechEntry later[] = {
        {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_OVERRIDE, "yard", "later yard"}};
    static const MoTechEntry nothing[] = {
        {MOTECH_ENTRY_ARENA, MOTECH_ENTRY_OVERRIDE, "moon", nullptr}};
    MoTechEntryTable mods[] = {{over, 1}, {later, 1}};
    MoTechEntryTable unknown[] = {{nothing, 1}};
    MoTechMergedEntry out[MERGE_CAP] = {};
    size_t count = 0;
    CHECK_EQ(merge(MOTECH_MOD_OVERRIDE, mods, 1, out, &count, nullptr), MOTECH_OK);
    CHECK_EQ(count, 4u);
    CHECK(merged_is(&out[0], "hero", 0));
    CHECK(merged_is(&out[1], "yard", 1));
    CHECK_STR((const char *)out[1].entry.data, "mod yard");
    CHECK(merged_is(&out[2], "duel", 0));
    CHECK_EQ(merge(MOTECH_MOD_OVERRIDE, mods, 2, out, &count, nullptr), MOTECH_OK);
    CHECK_STR((const char *)out[1].entry.data, "later yard");
    refused(MOTECH_MOD_ADDITIVE, mods, 1, MOTECH_ERR_UNSUPPORTED, 1, 0);
    refused(MOTECH_MOD_OVERRIDE, unknown, 1, MOTECH_ERR_NOT_FOUND, 1, 0);
}

static void test_merge_refuses_hostile_entries(void) {
    char endless[MOTECH_ENTRY_ID_MAX];
    memset(endless, 'a', sizeof(endless));
    MoTechEntry bad = {MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, nullptr, nullptr};
    MoTechEntryTable mods[] = {{&bad, 1}};
    uint32_t caps = MOTECH_MOD_ADDITIVE;
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    bad.id = "";
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    bad.id = endless;
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    bad.id = "ok";
    bad.kind = MOTECH_ENTRY_NONE;
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    memcpy(&bad.kind, &PAST_RANGE, sizeof(bad.kind));
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    bad.kind = MOTECH_ENTRY_ASSET;
    bad.id = "../escape.png";
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    bad.id = "data/extra.json"; /* canonical, but data/ is not open to mods */
    refused(caps, mods, 1, MOTECH_ERR_UNSUPPORTED, 1, 0);
    bad.id = "images/new.png";
    memcpy(&bad.intent, &PAST_RANGE, sizeof(bad.intent));
    refused(caps, mods, 1, MOTECH_ERR_INVALID, 1, 0);
    bad.intent = MOTECH_ENTRY_ADD;
    refused(MOTECH_MOD_NONE, mods, 1, MOTECH_ERR_UNSUPPORTED, 1, 0);
    refused(~MOTECH_MOD_NONE, mods, 1, MOTECH_ERR_INVALID, UNTOUCHED, UNTOUCHED);
}

static void test_merge_refuses_hostile_arguments(void) {
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechEntryTable hollow = {nullptr, 1};
    MoTechMergeInput in = {&decl, &kBaseTable, nullptr, 1};
    MoTechMergedEntry out[MERGE_CAP] = {};
    size_t count = UNTOUCHED;
    CHECK_EQ(motech_catalog_merge(&in, out, MERGE_CAP, &count, nullptr), MOTECH_ERR_INVALID);
    in.mods = &hollow;
    CHECK_EQ(motech_catalog_merge(&in, out, MERGE_CAP, &count, nullptr), MOTECH_ERR_INVALID);
    in.mod_count = MOTECH_BOOT_MODS_MAX + 1;
    CHECK_EQ(motech_catalog_merge(&in, out, MERGE_CAP, &count, nullptr), MOTECH_ERR_INVALID);
    in.mod_count = 0;
    CHECK_EQ(motech_catalog_merge(nullptr, out, MERGE_CAP, &count, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_catalog_merge(&in, nullptr, MERGE_CAP, &count, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_catalog_merge(&in, out, MERGE_CAP, nullptr, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_catalog_merge(&in, out, kBaseTable.count - 1, &count, nullptr),
             MOTECH_ERR_FULL);
    CHECK_EQ(count, UNTOUCHED);
    CHECK(out[0].entry.id == nullptr);
    MoTechEntry marked = kBaseEntries[0];
    marked.intent = MOTECH_ENTRY_OVERRIDE;
    MoTechEntryTable marked_base = {&marked, 1};
    in.base = &marked_base;
    CHECK_EQ(motech_catalog_merge(&in, out, MERGE_CAP, &count, nullptr), MOTECH_ERR_INVALID);
    MoTechModpackDecl unknown_bit = decl_with(MOTECH_MOD_ALL + 1u);
    CHECK_EQ(motech_modpack_decl_validate(&unknown_bit, true), MOTECH_ERR_CONTRACT);
}

/** Continues through the gate and returns how many layers the target mounted. */
static size_t continued_layers(MemFs *fs, const MoTechBootGate *gate) {
    MoTechVfs *target = motech_vfs_create();
    motech_vfs_set_fs(target, &fs->api);
    CHECK_EQ(motech_boot_gate_continue(gate, target), MOTECH_OK);
    size_t layers = motech_vfs_layer_count(target);
    motech_vfs_destroy(target);
    return layers;
}

static void test_additive_pack_files(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, MOD_HD, "images/new.png", SKIN_W, SKIN_H, 6);
    put_png(&fs, "pack/mods/more", "images/other.png", SKIN_W, SKIN_H, 6);
    put_png(&fs, "pack/mods/clash", kSkin, SKIN_W, SKIN_H, 6);
    put_png(&fs, "pack/mods/late", "images/new.png", SKIN_W, SKIN_H, 6);
    const char *mods[] = {"hd", "more", "clash", "late"};
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 4);
    MoTechBootIssue a = first_issue(gate);
    MoTechBootIssue b = {};
    CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
    CHECK_EQ(a.reason, MOTECH_BOOT_COLLISION);
    CHECK_STR(a.layer, "clash");
    CHECK_STR(a.path, kSkin);
    CHECK(!a.fatal);
    CHECK(motech_boot_gate_issue(gate, 1, &b));
    CHECK_STR(b.layer, "late");
    CHECK_STR(b.path, "images/new.png");
    CHECK_EQ(continued_layers(&fs, gate), 3u);
    motech_boot_gate_destroy(gate);

    memfs_text(&fs, MOD_HD, "data/extra.json", "{}"); /* data/ is not open to mods */
    gate = scan(&fs, &decl, mods, 1);
    CHECK_STR(first_issue(gate).path, "data/extra.json");
    CHECK_EQ(continued_layers(&fs, gate), 1u);
    motech_boot_gate_destroy(gate);

    MoTechModpackDecl both = decl_with(MOTECH_MOD_ADDITIVE | MOTECH_MOD_ASSETS_OVERRIDE);
    gate = scan(&fs, &both, mods, 3); /* replacing files opens no closed folder */
    CHECK_EQ(motech_boot_gate_issue_count(gate), 1u);
    CHECK_STR(first_issue(gate).path, "data/extra.json");
    CHECK_EQ(continued_layers(&fs, gate), 3u);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

/** Tells whether the continued target mounted exactly the named layers in order. */
static bool continued_as(MemFs *fs, const MoTechBootGate *gate, const char *const *names,
                         size_t count) {
    MoTechVfs *target = motech_vfs_create();
    motech_vfs_set_fs(target, &fs->api);
    bool same = motech_boot_gate_continue(gate, target) == MOTECH_OK &&
                motech_vfs_layer_count(target) == count;
    for (size_t i = 0; same && i < count; i++) {
        same = strcmp(motech_vfs_layer_name(target, i), names[i]) == 0;
    }
    motech_vfs_destroy(target);
    return same;
}

/** Tells whether the stored issue at the index has the layer, the path and the reason. */
static bool issue_is(const MoTechBootGate *gate, size_t index, const char *layer, const char *path,
                     MoTechBootReason reason) {
    MoTechBootIssue issue = {};
    return motech_boot_gate_issue(gate, index, &issue) && strcmp(issue.layer, layer) == 0 &&
           strcmp(issue.path, path) == 0 && issue.reason == reason && !issue.fatal;
}

/** Writes a canonical WAV with 8 bit samples, which the catalog refuses. */
static void put_wav8(MemFs *fs, const char *root) {
    static const unsigned char wav[36] = {
        'R', 'I', 'F', 'F', 28, 0, 0,    0,    'W', 'A', 'V',  'E',  'f', 'm', 't', ' ', 16, 0,
        0,   0,   1,   0,   1,  0, 0x44, 0xac, 0,   0,   0x44, 0xac, 0,   0,   1,   0,   8,  0};
    memfs_bytes(fs, root, kClick, wav, sizeof(wav));
}

static void test_additive_stack_drops_only_bad_mods(void) {
    static const char *const mods[] = {"m1", "m2", "m3", "m4", "m5", "m6", "m7", "m8"};
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    for (size_t i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
        char root[32];
        char file[32];
        test_format(root, sizeof(root), "pack/mods/%s", mods[i]);
        test_format(file, sizeof(file), "images/%s.png", mods[i]);
        put_png(&fs, root, file, SKIN_W, SKIN_H, 6);
    }
    put_png(&fs, "pack/mods/m3", kSkin, SKIN_W, SKIN_H, 6);           /* base holds it */
    memfs_text(&fs, "pack/mods/m5", "data/closed.json", "{}");        /* closed folder */
    put_png(&fs, "pack/mods/m7", "images/m2.png", SKIN_W, SKIN_H, 6); /* m2 holds it */
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 8);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 3u);
    CHECK(issue_is(gate, 0, "m3", kSkin, MOTECH_BOOT_COLLISION));
    CHECK(issue_is(gate, 1, "m5", "data/closed.json", MOTECH_BOOT_INVALID_OVERRIDE));
    CHECK(issue_is(gate, 2, "m7", "images/m2.png", MOTECH_BOOT_COLLISION));
    static const char *const kept[] = {"base", "m1", "m2", "m4", "m6", "m8"};
    CHECK(continued_as(&fs, gate, kept, 6));
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

/* A refused mod must not stand in front of the copy that will really be mounted. */
static void test_refused_mod_does_not_hide_a_bad_addition(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    CHECK_EQ(memfs_remove_all(&fs, "pack/base/audio/click.wav"), MOTECH_OK);
    put_wav8(&fs, "pack/mods/first");
    memfs_wav(&fs, "pack/mods/second", kClick);
    static const char *const mods[] = {"first", "second"};
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 2);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 3u); /* collision, base missing, bad wav */
    CHECK(issue_is(gate, 0, "second", kClick, MOTECH_BOOT_COLLISION));
    CHECK(issue_is(gate, 2, "first", kClick, MOTECH_BOOT_INVALID_OVERRIDE));
    static const char *const kept[] = {"base"};
    CHECK(continued_as(&fs, gate, kept, 1));
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

/* Masking a mod uncovers lower copies, for the same file and for files checked earlier. */
static void test_masked_mod_uncovers_shadowed_overrides(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, "pack/mods/low", kSkin, SKIN_W, SKIN_H, 3);
    put_png(&fs, "pack/mods/high", kSkin, SKIN_W, SKIN_H, 6);
    put_png(&fs, "pack/mods/high", kFont, FONT_W, FONT_H, 3);
    memfs_wav(&fs, "pack/mods/clean", kClick);
    static const char *const mods[] = {"clean", "low", "high"};
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ASSETS_OVERRIDE);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 3);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
    CHECK(issue_is(gate, 0, "high", kFont, MOTECH_BOOT_INVALID_OVERRIDE));
    CHECK(issue_is(gate, 1, "low", kSkin, MOTECH_BOOT_INVALID_OVERRIDE));
    static const char *const kept[] = {"base", "clean"};
    CHECK(continued_as(&fs, gate, kept, 2));
    motech_boot_gate_destroy(gate);

    put_png(&fs, "pack/mods/high", kSkin, SKIN_W, SKIN_H, 3); /* both skins are bad now */
    gate = scan(&fs, &decl, mods, 3);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 3u);
    CHECK(issue_is(gate, 0, "high", kSkin, MOTECH_BOOT_INVALID_OVERRIDE));
    CHECK(issue_is(gate, 1, "low", kSkin, MOTECH_BOOT_INVALID_OVERRIDE));
    CHECK(continued_as(&fs, gate, kept, 2));
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_addition_needs_an_open_folder(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    memfs_text(&fs, BASE, kManifest, "{\"edition\": \"eu\"}");
    memfs_text(&fs, MOD_HD, kEuOnly, "{}"); /* data/ is not open to mods */
    static const char *const mods[] = {"hd"};
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE | MOTECH_MOD_ASSETS_OVERRIDE);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 1);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
    MoTechBootIssue issue = {};
    CHECK(motech_boot_gate_issue(gate, 0, &issue)); /* before the missing base file */
    CHECK_EQ(issue.reason, MOTECH_BOOT_INVALID_OVERRIDE);
    CHECK_STR(issue.layer, "hd");
    CHECK_STR(issue.path, kEuOnly);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

/* A mod may neither add nor replace a file of a closed folder, listed in the catalog or not. */
static void test_override_keeps_closed_folders_shut(void) {
    static const char *const mods[] = {"adds", "swaps", "clean"};
    static const uint32_t caps[] = {MOTECH_MOD_ASSETS_OVERRIDE,
                                    MOTECH_MOD_ASSETS_OVERRIDE | MOTECH_MOD_ADDITIVE};
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    memfs_text(&fs, BASE, "data/tuning.json", "{}");
    memfs_text(&fs, "pack/mods/adds", "data/extra.json", "{}");
    memfs_text(&fs, "pack/mods/swaps", "data/tuning.json", "{}");
    put_png(&fs, "pack/mods/clean", kSkin, SKIN_W, SKIN_H, 6);
    static const char *const kept[] = {"base", "clean"};
    for (size_t i = 0; i < 2; i++) {
        MoTechModpackDecl decl = decl_with(caps[i]);
        MoTechBootGate *gate = scan(&fs, &decl, mods, 3);
        CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
        CHECK(issue_is(gate, 0, "adds", "data/extra.json", MOTECH_BOOT_INVALID_OVERRIDE));
        CHECK(issue_is(gate, 1, "swaps", "data/tuning.json", MOTECH_BOOT_INVALID_OVERRIDE));
        CHECK(continued_as(&fs, gate, kept, 2));
        motech_boot_gate_destroy(gate);
    }
    memfs_free(&fs);
}

constexpr size_t STACK_MODS = 8;
constexpr size_t STACK_KINDS = 4;
constexpr size_t STACK_BASE = 4;
constexpr size_t STACK_CAP = STACK_BASE + STACK_MODS * STACK_KINDS;

static const char *const kStackIds[STACK_MODS] = {"a1", "a2", "a3", "a4", "a5", "a6", "a7", "a8"};
static const char *const kStackAssets[STACK_MODS] = {
    "images/a1.png", "images/a2.png", "images/a3.png", "images/a4.png",
    "images/a5.png", "images/a6.png", "images/a7.png", "images/a8.png"};

/** Eight mods that each add one roster, arena, mode and asset. */
typedef struct Stack {
    MoTechEntry entries[STACK_MODS][STACK_KINDS];
    MoTechEntryTable tables[STACK_MODS];
} Stack;

static void stack_init(Stack *s) {
    for (size_t m = 0; m < STACK_MODS; m++) {
        const char *id = kStackIds[m];
        s->entries[m][0] = (MoTechEntry){MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, id, nullptr};
        s->entries[m][1] = (MoTechEntry){MOTECH_ENTRY_ARENA, MOTECH_ENTRY_ADD, id, nullptr};
        s->entries[m][2] = (MoTechEntry){MOTECH_ENTRY_MODE, MOTECH_ENTRY_ADD, id, nullptr};
        s->entries[m][3] =
            (MoTechEntry){MOTECH_ENTRY_ASSET, MOTECH_ENTRY_ADD, kStackAssets[m], nullptr};
        s->tables[m] = (MoTechEntryTable){s->entries[m], STACK_KINDS};
    }
}

static int merge_stack(const Stack *s, MoTechMergedEntry *out, size_t cap, size_t *count,
                       MoTechMergedEntry *bad) {
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechMergeInput in = {&decl, &kBaseTable, s->tables, STACK_MODS};
    return motech_catalog_merge(&in, out, cap, count, bad);
}

static void test_merge_stacks_eight_mods(void) {
    Stack s;
    stack_init(&s);
    MoTechMergedEntry out[STACK_CAP] = {};
    MoTechMergedEntry again[STACK_CAP] = {};
    size_t count = 0;
    size_t recount = 0;
    CHECK_EQ(merge_stack(&s, out, STACK_CAP - 1, &count, nullptr), MOTECH_ERR_FULL);
    CHECK_EQ(count, 0u);
    CHECK(out[0].entry.id == nullptr);
    CHECK_EQ(merge_stack(&s, out, STACK_CAP, &count, nullptr), MOTECH_OK);
    CHECK_EQ(merge_stack(&s, again, STACK_CAP, &recount, nullptr), MOTECH_OK);
    CHECK_EQ(count, STACK_CAP);
    CHECK_EQ(recount, STACK_CAP);
    for (size_t i = 0; i < STACK_BASE; i++) {
        CHECK(merged_is(&out[i], kBaseEntries[i].id, 0));
    }
    for (size_t i = STACK_BASE; i < STACK_CAP; i++) {
        size_t mod = (i - STACK_BASE) / STACK_KINDS;
        const MoTechEntry *want = &s.entries[mod][(i - STACK_BASE) % STACK_KINDS];
        CHECK(merged_is(&out[i], want->id, mod + 1));
        CHECK_EQ(out[i].entry.kind, want->kind);
        CHECK(merged_is(&again[i], want->id, mod + 1));
    }
}

/** Expects the stack to be refused at the fifth mod with every output slot left alone. */
static void stack_refused(const Stack *s, const char *id) {
    static const char kSentinel[] = "sentinel";
    MoTechMergedEntry out[STACK_CAP];
    for (size_t i = 0; i < STACK_CAP; i++) {
        MoTechEntry mark = {MOTECH_ENTRY_NONE, MOTECH_ENTRY_ADD, kSentinel, nullptr};
        out[i] = (MoTechMergedEntry){mark, UNTOUCHED};
    }
    size_t count = UNTOUCHED;
    MoTechMergedEntry at = {{}, UNTOUCHED};
    CHECK_EQ(merge_stack(s, out, STACK_CAP, &count, &at), MOTECH_ERR_EXISTS);
    CHECK_EQ(count, UNTOUCHED);
    CHECK_EQ(at.layer, 5u);
    CHECK_STR(at.entry.id, id);
    for (size_t i = 0; i < STACK_CAP; i++) {
        CHECK(out[i].entry.id == kSentinel && out[i].layer == UNTOUCHED);
    }
}

static void test_merge_collision_is_atomic(void) {
    Stack s;
    stack_init(&s);
    s.entries[4][2].id = kStackIds[1]; /* mod 2 added this mode */
    stack_refused(&s, kStackIds[1]);
    stack_init(&s);
    s.entries[4][0].id = kBaseEntries[0].id; /* base holds this roster */
    stack_refused(&s, kBaseEntries[0].id);
}

static void test_merge_override_of_a_mod_entry(void) {
    static const MoTechEntry add[] = {{MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, "rogue", "first"}};
    static const MoTechEntry over[] = {
        {MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_OVERRIDE, "rogue", "second"}};
    MoTechEntryTable in_order[] = {{add, 1}, {over, 1}};
    MoTechEntryTable reversed[] = {{over, 1}, {add, 1}};
    MoTechMergedEntry out[MERGE_CAP] = {};
    size_t count = 0;
    uint32_t both = MOTECH_MOD_ADDITIVE | MOTECH_MOD_OVERRIDE;
    CHECK_EQ(merge(both, in_order, 2, out, &count, nullptr), MOTECH_OK);
    CHECK_EQ(count, 5u);
    CHECK(merged_is(&out[4], "rogue", 2));
    CHECK_STR((const char *)out[4].entry.data, "second");
    refused(both, reversed, 2, MOTECH_ERR_NOT_FOUND, 1, 0);
    refused(MOTECH_MOD_OVERRIDE, in_order, 2, MOTECH_ERR_UNSUPPORTED, 1, 0);

    char longest[MOTECH_ENTRY_ID_MAX];
    memset(longest, 'a', sizeof(longest));
    longest[MOTECH_ENTRY_ID_MAX - 1] = 0;
    MoTechEntry edge = {MOTECH_ENTRY_ROSTER, MOTECH_ENTRY_ADD, longest, nullptr};
    MoTechEntryTable edge_mods[] = {{&edge, 1}};
    CHECK_EQ(merge(MOTECH_MOD_ADDITIVE, edge_mods, 1, out, &count, nullptr), MOTECH_OK);
    CHECK(merged_is(&out[4], longest, 1));
}

constexpr size_t LONG_NAME = 130; /* two such folders pass the 255 byte limit */

/** A memory disk where the folder of one mod holds folders nested too deep, or fails to list. */
typedef struct BrokenFs {
    MoTechFs api;
    MemFs *mem;
    const char *folder; /* the mod folder that is broken */
    int status;         /* MOTECH_OK nests long folders, else the listing returns it */
    char name[LONG_NAME + 1];
} BrokenFs;

static MoTechFsKind broken_kind(void *self, const char *path) {
    BrokenFs *b = (BrokenFs *)self;
    return strstr(path, b->name) != nullptr ? MOTECH_FS_DIR : memfs_kind(b->mem, path);
}

static int broken_read(void *self, const char *path, size_t max, void **data, size_t *size) {
    return memfs_read(((BrokenFs *)self)->mem, path, max, data, size);
}

static int broken_list(void *self, const char *dir, MoTechFsNameFn fn, void *user) {
    BrokenFs *b = (BrokenFs *)self;
    if (strncmp(dir, b->folder, strlen(b->folder)) != 0) {
        return memfs_list(b->mem, dir, fn, user);
    }
    if (b->status != MOTECH_OK) {
        return b->status;
    }
    int rc = strstr(dir, b->name) == nullptr ? memfs_list(b->mem, dir, fn, user) : MOTECH_OK;
    return rc == MOTECH_OK ? fn(user, b->name) : rc;
}

static void broken_init(BrokenFs *b, MemFs *mem, const char *folder, int status) {
    *b = (BrokenFs){.mem = mem, .folder = folder, .status = status};
    b->api = (MoTechFs){.self = b, .kind = broken_kind, .read = broken_read, .list = broken_list};
    memset(b->name, 'z', LONG_NAME);
}

/* One mod that cannot be listed is dropped alone, whether or not mods may replace files. */
static void test_unlisted_mod_is_dropped_alone(void) {
    static const char *const mods[] = {"m1", "deep", "m2"};
    static const uint32_t caps[] = {MOTECH_MOD_ADDITIVE,
                                    MOTECH_MOD_ADDITIVE | MOTECH_MOD_ASSETS_OVERRIDE};
    static const int failures[] = {MOTECH_OK, MOTECH_ERR_IO};
    MemFs mem;
    memfs_init(&mem);
    put_base(&mem);
    put_png(&mem, "pack/mods/m1", "images/m1.png", SKIN_W, SKIN_H, 6);
    put_png(&mem, "pack/mods/deep", "images/deep.png", SKIN_W, SKIN_H, 6);
    put_png(&mem, "pack/mods/m2", "images/m2.png", SKIN_W, SKIN_H, 6);
    for (size_t i = 0; i < 4; i++) {
        BrokenFs fs;
        broken_init(&fs, &mem, "pack/mods/deep", failures[i / 2]);
        MoTechModpackDecl decl = decl_with(caps[i % 2]);
        MoTechBootConfig cfg = {&fs.api, ROOT, mods, 3, &decl};
        MoTechBootGate *gate = nullptr;
        CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_OK);
        CHECK_EQ(motech_boot_gate_step(gate, 100), 0u);
        CHECK_EQ(motech_boot_gate_issue_count(gate), 1u);
        CHECK(issue_is(gate, 0, "deep", "mods/deep", MOTECH_BOOT_CORRUPT));
        MoTechVfs *target = motech_vfs_create();
        motech_vfs_set_fs(target, &fs.api);
        CHECK_EQ(motech_boot_gate_continue(gate, target), MOTECH_OK);
        CHECK_EQ(motech_vfs_layer_count(target), 3u);
        MoTechDigest digest;
        CHECK_EQ(motech_vfs_manifest(target, &digest), MOTECH_OK);
        motech_vfs_destroy(target);
        motech_boot_gate_destroy(gate);
    }
    /* running out of memory is not the fault of the mod and leaves no gate */
    BrokenFs fs;
    broken_init(&fs, &mem, "pack/mods/deep", MOTECH_ERR_NOMEM);
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechBootConfig cfg = {&fs.api, ROOT, mods, 3, &decl};
    MoTechBootGate *gate = nullptr;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_ERR_NOMEM);
    CHECK(gate == nullptr);
    memfs_free(&mem);
}

/* A file no pack may hold drops its mod, and many such files still take one issue. */
static void test_non_canonical_files_drop_their_mod(void) {
    static const char *const mods[] = {"junk", "upper", "clean"};
    static const uint32_t caps[] = {MOTECH_MOD_ADDITIVE,
                                    MOTECH_MOD_ADDITIVE | MOTECH_MOD_ASSETS_OVERRIDE};
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    for (size_t i = 0; i < MOTECH_BOOT_ISSUES_MAX + 1; i++) {
        char file[32];
        test_format(file, sizeof(file), "images/A%02zu.png", i);
        put_png(&fs, "pack/mods/junk", file, SKIN_W, SKIN_H, 6);
    }
    put_png(&fs, "pack/mods/upper", "images/a\x1b.png", SKIN_W, SKIN_H, 6);
    put_png(&fs, "pack/mods/clean", "images/fine.png", SKIN_W, SKIN_H, 6);
    for (size_t i = 0; i < 2; i++) {
        MoTechModpackDecl decl = decl_with(caps[i]);
        decl.allowed_prefix_count = 0; /* every folder is open, so only the path is at fault */
        MoTechBootGate *gate = scan(&fs, &decl, mods, 3);
        CHECK_EQ(motech_boot_gate_issue_count(gate), 2u);
        CHECK(issue_is(gate, 0, "junk", "images/A00.png", MOTECH_BOOT_INVALID_OVERRIDE));
        CHECK(issue_is(gate, 1, "upper", "images/a?.png", MOTECH_BOOT_INVALID_OVERRIDE));
        static const char *const kept[] = {"base", "clean"};
        CHECK(continued_as(&fs, gate, kept, 2));
        motech_boot_gate_destroy(gate);
    }
    memfs_free(&fs);
}

/* Only one "edition" member of the top object names the edition. */
static void test_hostile_edition_manifest(void) {
    static const char *const bad[] = {
        "{\"edition\": \"us\", \"edition\": \"eu\"}",
        "{\"edition\": \"us\", \"edition\": \"us\"}",
        "{\"meta\": {\"edition\": \"us\"}}",
        "[{\"edition\": \"us\"}]",
        "{\"edition\": \"us\"",
        "{\"edition\": [\"us\"]}",
        "{\"edition\": \"us\\\"x\"}",
        "{\"edition\": \"\"}",
        "{\"edition\": \" us \"}",
        "   ",
    };
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    MoTechModpackDecl decl = decl_with(0);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memfs_text(&fs, BASE, kManifest, bad[i]);
        MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
        CHECK(motech_boot_gate_edition(gate) == nullptr);
        CHECK(!motech_boot_gate_action_enabled(gate, MOTECH_BOOT_ACTION_CONTINUE));
        motech_boot_gate_destroy(gate);
    }
    memfs_text(&fs, BASE, kManifest,
               "{\"a\": {\"edition\": \"eu\"}, \"n\": \"}\\\"{\", \"edition\": \"us\"}");
    MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
    CHECK_STR(motech_boot_gate_edition(gate), "us");
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);

    char id[MOTECH_BOOT_DETAIL_MAX + 1] = {};
    memset(id, 'a', MOTECH_BOOT_DETAIL_MAX);
    MoTechEditionCatalog ed = {id, "x", nullptr, kCommon, 1, nullptr, 0};
    MoTechModpackDecl longest = {0, nullptr, 0, &ed, 1, nullptr};
    CHECK_EQ(motech_modpack_decl_validate(&longest, false), MOTECH_ERR_CONTRACT);
    id[MOTECH_BOOT_DETAIL_MAX - 1] = 0;
    CHECK_EQ(motech_modpack_decl_validate(&longest, false), MOTECH_OK);
}

static void test_create_refuses_bad_input(void) {
    MemFs fs;
    memfs_init(&fs);
    MoTechBootGate *gate = nullptr;
    MoTechModpackDecl decl = decl_with(0);
    MoTechBootConfig cfg = {&fs.api, ROOT, nullptr, 0, &decl};
    CHECK_EQ(motech_boot_gate_create(nullptr, &gate), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_boot_gate_create(&cfg, nullptr), MOTECH_ERR_INVALID);
    cfg.decl = nullptr;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_ERR_CONTRACT);
    cfg.decl = &decl;
    cfg.mod_count = MOTECH_BOOT_MODS_MAX + 1;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_ERR_INVALID);
    CHECK(gate == nullptr);
    CHECK_EQ(motech_boot_gate_step(nullptr, 1), 0u);
    CHECK(!motech_boot_gate_action_enabled(nullptr, MOTECH_BOOT_ACTION_EXIT));
    motech_boot_gate_destroy(nullptr);
    memfs_free(&fs);
}

/* Override alone replaces what base holds or the catalog lists, and adds nothing else. */
static void test_override_alone_takes_no_new_files(void) {
    static const char *const mods[] = {"adds", "swaps"};
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, BASE, "images/unlisted.png", SKIN_W, SKIN_H, 6);
    CHECK_EQ(memfs_remove_all(&fs, "pack/base/audio/click.wav"), MOTECH_OK);
    put_png(&fs, "pack/mods/adds", "images/new.png", SKIN_W, SKIN_H, 6);
    put_png(&fs, "pack/mods/swaps", "images/unlisted.png", SKIN_W, SKIN_H, 6);
    memfs_wav(&fs, "pack/mods/swaps", kClick); /* listed, though base lost it */
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ASSETS_OVERRIDE);
    MoTechBootGate *gate = scan(&fs, &decl, mods, 2);
    CHECK_EQ(motech_boot_gate_issue_count(gate), 2u); /* the addition and the lost base sound */
    CHECK(issue_is(gate, 0, "adds", "images/new.png", MOTECH_BOOT_INVALID_OVERRIDE));
    static const char *const kept[] = {"base", "swaps"};
    CHECK(continued_as(&fs, gate, kept, 2));
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static void test_repeated_mod_name_refuses_the_gate(void) {
    static const char *const mods[] = {"hd", "other", "hd"};
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    put_png(&fs, MOD_HD, "images/new.png", SKIN_W, SKIN_H, 6);
    memfs_wav(&fs, "pack/mods/other", "audio/other.wav");
    MoTechModpackDecl decl = decl_with(MOTECH_MOD_ADDITIVE);
    MoTechBootConfig cfg = {&fs.api, ROOT, mods, 3, &decl};
    MoTechBootGate *gate = nullptr;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_ERR_INVALID);
    CHECK(gate == nullptr);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

static int nomem_read(void *, const char *, size_t, void **, size_t *) {
    return MOTECH_ERR_NOMEM;
}

/* Running out of memory is not an unknown edition. */
static void test_edition_read_out_of_memory_leaves_no_gate(void) {
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    fs.api.read = nomem_read;
    MoTechModpackDecl decl = decl_with(0);
    MoTechBootConfig cfg = {&fs.api, ROOT, nullptr, 0, &decl};
    MoTechBootGate *gate = nullptr;
    CHECK_EQ(motech_boot_gate_create(&cfg, &gate), MOTECH_ERR_NOMEM);
    CHECK(gate == nullptr);
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

/* The issue that disables Continue is stored even after the list filled up. */
static void test_full_issue_list_keeps_the_fatal_issue(void) {
    constexpr size_t files = MOTECH_BOOT_ISSUES_MAX + 2;
    char names[files][24];
    MoTechAssetExpect table[files];
    for (size_t i = 0; i < files; i++) {
        test_format(names[i], sizeof(names[i]), "images/n%02zu.png", i);
        table[i] = (MoTechAssetExpect){
            names[i], MOTECH_ASSET_IMAGE, MOTECH_FORMAT_ANY, {}, i == files - 1, false, nullptr};
    }
    MoTechEditionCatalog ed = {"us", "x", nullptr, table, files, nullptr, 0};
    MoTechModpackDecl decl = {0, nullptr, 0, &ed, 1, nullptr};
    MemFs fs;
    memfs_init(&fs);
    put_base(&fs);
    MoTechBootGate *gate = scan(&fs, &decl, nullptr, 0);
    CHECK_EQ(motech_boot_gate_issue_count(gate), files);
    MoTechBootIssue issue = {};
    CHECK(motech_boot_gate_issue(gate, MOTECH_BOOT_ISSUES_MAX - 2, &issue));
    CHECK_STR(issue.path, names[MOTECH_BOOT_ISSUES_MAX - 2]); /* the earlier ones keep order */
    CHECK(motech_boot_gate_issue(gate, MOTECH_BOOT_ISSUES_MAX - 1, &issue));
    CHECK(issue.fatal);
    CHECK_STR(issue.path, names[files - 1]);
    CHECK(!motech_boot_gate_issue(gate, MOTECH_BOOT_ISSUES_MAX, &issue));
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
}

int main(void) {
    test_begin();
    test_rule_accepts_every_scale();
    test_rule_scale_and_grid();
    test_rule_edges();
    test_decl_validation();
    test_hostile_declarations();
    test_clean_pack_passes();
    test_missing_and_corrupt_base_block_continue();
    test_wrong_format_and_digest();
    test_hd_override_is_accepted();
    test_bad_override_is_masked_to_base();
    test_override_needs_declared_capability();
    test_reextract_rescans_without_restart();
    test_edition_detection();
    test_merge_appends_in_load_order();
    test_merge_refuses_collisions();
    test_merge_override_is_opt_in();
    test_merge_refuses_hostile_entries();
    test_merge_refuses_hostile_arguments();
    test_additive_pack_files();
    test_additive_stack_drops_only_bad_mods();
    test_refused_mod_does_not_hide_a_bad_addition();
    test_masked_mod_uncovers_shadowed_overrides();
    test_addition_needs_an_open_folder();
    test_override_keeps_closed_folders_shut();
    test_merge_stacks_eight_mods();
    test_merge_collision_is_atomic();
    test_merge_override_of_a_mod_entry();
    test_unlisted_mod_is_dropped_alone();
    test_non_canonical_files_drop_their_mod();
    test_hostile_edition_manifest();
    test_create_refuses_bad_input();
    test_override_alone_takes_no_new_files();
    test_repeated_mod_name_refuses_the_gate();
    test_edition_read_out_of_memory_leaves_no_gate();
    test_full_issue_list_keeps_the_fatal_issue();
    return test_finish();
}
