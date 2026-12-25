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

int main(void) {
    test_begin();
    test_rule_accepts_every_scale();
    test_rule_scale_and_grid();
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
    test_create_refuses_bad_input();
    return test_finish();
}
