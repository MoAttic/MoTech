#include "memfs.h"
#include "motech/catalog.h"
#include "motech/pack.h"

/* Sizes whose cross products pass 64 bits once scaled to parts per million. */
static void test_rule_overflow(void) {
    constexpr uint32_t design = 1u << 29;
    MoTechAssetRule rule = {MOTECH_RULE_IMAGE_RATIO, design, design, 1, 0, 0, false, 0, 0};
    CHECK_EQ(motech_asset_rule_check(&rule, 2 * design, design), MOTECH_VERDICT_BAD_ASPECT);
    CHECK_EQ(motech_asset_rule_check(&rule, 2 * design, 2 * design), MOTECH_VERDICT_OK);
    rule.aspect_tol_ppm = 1000000;
    CHECK_EQ(motech_asset_rule_check(&rule, 2 * design, design), MOTECH_VERDICT_OK);
    rule = (MoTechAssetRule){MOTECH_RULE_IMAGE_RATIO, 1, 1, 1, 0, UINT32_MAX, false, 0, 0};
    CHECK_EQ(motech_asset_rule_check(&rule, UINT32_MAX, UINT32_MAX), MOTECH_VERDICT_OK);
    CHECK_EQ(motech_asset_rule_check(&rule, 1, UINT32_MAX), MOTECH_VERDICT_OK);
    CHECK_EQ(motech_asset_rule_check(&rule, UINT32_MAX, 1), MOTECH_VERDICT_BAD_ASPECT);
}

/* A rule that no size can satisfy is a broken declaration. */
static void test_unreachable_rules(void) {
    MoTechAssetExpect expect = {"images/a.png",
                                MOTECH_ASSET_IMAGE,
                                MOTECH_FORMAT_ANY,
                                {MOTECH_RULE_IMAGE_RATIO, 8, 64, 1, 64, 0, false, 0, 0},
                                false,
                                false,
                                nullptr};
    MoTechEditionCatalog edition = {.edition_id = "e", .common = &expect, .common_count = 1};
    MoTechModpackDecl decl = {.editions = &edition, .edition_count = 1};
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_OK);
    expect.rule.max_dim = 32; /* below the design height */
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
    expect.rule.max_dim = 64;
    expect.rule.min_scale = 2; /* the smallest size is past the cap */
    CHECK_EQ(motech_modpack_decl_validate(&decl, false), MOTECH_ERR_CONTRACT);
}

/* The format chunk of a sound ends inside its file. */
static void test_truncated_wav(void) {
    unsigned char wav[36] = {'R', 'I', 'F', 'F', 28, 0, 0, 0, 'W', 'A', 'V', 'E',
                             'f', 'm', 't', ' ', 16, 0, 0, 0, 1,   0,   1,   0};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, 35), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, 28), MOTECH_ERR_FORMAT);
    wav[16] = 17; /* one byte past the end */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_ERR_FORMAT);
    memset(wav + 16, 0xff, 4);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_ERR_FORMAT);
    motech_vfs_pack_api(nullptr, nullptr);
}

static MoTechVfs *vfs_on(MemFs *fs) {
    MoTechVfs *vfs = motech_vfs_create();
    CHECK(vfs != nullptr);
    motech_vfs_set_fs(vfs, &fs->api);
    return vfs;
}

typedef struct Listing {
    char paths[32][64];
    size_t layers[32];
    size_t count;
} Listing;

static void on_list(void *user, const char *path, size_t layer) {
    Listing *l = (Listing *)user;
    if (l->count < 32) {
        test_format(l->paths[l->count], sizeof(l->paths[0]), "%s", path);
        l->layers[l->count] = layer;
        l->count++;
    }
}

typedef struct Report {
    char paths[16][64];
    int statuses[16];
    size_t count;
} Report;

static void on_report(void *user, const char *path, size_t layer, int status) {
    Report *r = (Report *)user;
    (void)layer;
    if (r->count < 16) {
        test_format(r->paths[r->count], sizeof(r->paths[0]), "%s", path);
        r->statuses[r->count] = status;
        r->count++;
    }
}

static int read_text(const MoTechVfs *vfs, const char *path, char *out, size_t cap) {
    void *data = nullptr;
    size_t size = 0;
    int rc = motech_vfs_read(vfs, path, &data, &size);
    if (rc == MOTECH_OK) {
        test_format(out, cap, "%s", (const char *)data);
        motech_vfs_free(data);
    }
    return rc;
}

static void test_names_and_paths(void) {
    CHECK(motech_pack_name_valid("my-mod_2"));
    CHECK(!motech_pack_name_valid("My"));
    CHECK(!motech_pack_name_valid(""));
    CHECK(!motech_pack_name_valid("a/b"));
    CHECK(!motech_pack_name_valid(".."));
    CHECK(!motech_pack_name_valid(nullptr));

    CHECK(motech_pack_path_valid("images/a.png"));
    CHECK(motech_pack_path_valid("data/sub/dir/x.v2.json"));
    CHECK(!motech_pack_path_valid(""));
    CHECK(!motech_pack_path_valid(nullptr));
    CHECK(!motech_pack_path_valid("/abs.png"));
    CHECK(!motech_pack_path_valid("images//a.png"));
    CHECK(!motech_pack_path_valid("images/"));
    CHECK(!motech_pack_path_valid("../a.png"));
    CHECK(!motech_pack_path_valid("images/../a.png"));
    CHECK(!motech_pack_path_valid("images/./a.png"));
    CHECK(!motech_pack_path_valid("images/.hidden.png"));
    CHECK(!motech_pack_path_valid("images\\a.png"));
    CHECK(!motech_pack_path_valid("images/A.png"));
    CHECK(!motech_pack_path_valid("images/a b.png"));
    /* Windows drops a trailing dot, so such a name would shadow another file there */
    CHECK(!motech_pack_path_valid("images./a.png"));
    CHECK(!motech_pack_path_valid("images/sub./a.png"));
    CHECK(!motech_pack_path_valid("images/a.png."));
    CHECK(motech_pack_path_valid("images/a..png"));
    CHECK(!motech_pack_path_valid("images/a\n.png"));
    CHECK(!motech_pack_path_valid("images/a\x7f.png"));

    CHECK_EQ(motech_pack_classify("images/a.png"), MOTECH_ASSET_IMAGE);
    CHECK_EQ(motech_pack_classify("images/world/index.txt"), MOTECH_ASSET_TEXT);
    CHECK_EQ(motech_pack_classify("audio/x/y.wav"), MOTECH_ASSET_SOUND);
    CHECK_EQ(motech_pack_classify("music/t.mid"), MOTECH_ASSET_MUSIC);
    CHECK_EQ(motech_pack_classify("audio/music/0050.mid"), MOTECH_ASSET_MUSIC);
    CHECK_EQ(motech_pack_classify("music/level/t.ogg"), MOTECH_ASSET_MUSIC);
    CHECK_EQ(motech_pack_classify("music/t.wav"), MOTECH_ASSET_MUSIC);
    CHECK_EQ(motech_pack_classify("audio/t.ogg"), MOTECH_ASSET_MUSIC);
    CHECK_EQ(motech_pack_classify("music/t.mp3"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("images/t.ogg"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_max_bytes(MOTECH_ASSET_MUSIC), motech_pack_max_bytes(MOTECH_ASSET_SOUND));
    CHECK_EQ(motech_pack_classify("data/c.json"), MOTECH_ASSET_DATA);
    CHECK_EQ(motech_pack_classify("levels/0000/level.json"), MOTECH_ASSET_DATA);
    CHECK_EQ(motech_pack_classify("data/index.txt"), MOTECH_ASSET_TEXT);
    CHECK_EQ(motech_pack_classify("data/world/levels_index.bin"), MOTECH_ASSET_BINARY);
    CHECK_EQ(motech_pack_classify("levels/0000/collision.bin"), MOTECH_ASSET_BINARY);
    CHECK_EQ(motech_pack_classify("levels/0000/level.glb"), MOTECH_ASSET_MODEL);
    CHECK_EQ(motech_pack_classify("images/a.wav"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("sounds/a.wav"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("images/.png"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("readme.txt"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("images"), MOTECH_ASSET_UNKNOWN);
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_IMAGE), "images");
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_SOUND), "audio");
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_MUSIC), "music");
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_DATA), "data");
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_TEXT), "images");
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_BINARY), "data");
    CHECK(motech_pack_asset_dir(MOTECH_ASSET_UNKNOWN) == nullptr);
    CHECK_EQ(motech_pack_validate_path("images/a.png"), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_path("levels/0000/level.json"), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_path("levels/0000/collision.bin"), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_path("misc/a.bin"), MOTECH_ERR_FORMAT);
}

static int json_ok(const char *text) {
    return motech_pack_validate_data(MOTECH_ASSET_DATA, text, strlen(text)) == MOTECH_OK;
}

/* A song is known by its tag. Each cut and each wrong byte of a header is refused. */
static void test_song_headers(void) {
    unsigned char ogg[29] = {'O', 'g', 'g', 'S', 0, 2};
    ogg[26] = 1; /* one segment of one byte */
    ogg[27] = 1;
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, ogg, sizeof(ogg)), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, ogg, sizeof(ogg)), MOTECH_ERR_FORMAT);
    for (size_t size = 0; size < 28; size++) {
        CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, ogg, size), MOTECH_ERR_FORMAT);
    }
    static const size_t places[] = {0, 3, 4, 5, 26};
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        unsigned char bad[29];
        memcpy(bad, ogg, sizeof(bad));
        bad[places[i]] ^= 0x42;
        CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, bad, sizeof(bad)),
                 MOTECH_ERR_FORMAT);
    }

    /* A music program may write a chunk of its own before the format */
    unsigned char wav[36] = {'R', 'I', 'F', 'F', 28,  0,   0,   0, 'W',
                             'A', 'V', 'E', 'J', 'U', 'N', 'K', 16};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, wav, sizeof(wav)), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, wav, 35), MOTECH_ERR_FORMAT);
    wav[8] = 'X';
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, wav, sizeof(wav)), MOTECH_ERR_FORMAT);
}

static void test_content(void) {
    CHECK(json_ok("{}"));
    CHECK(json_ok("  [1, 2.5, -3e+2, true, false, null, \"s\\n\\u00e9\", {\"k\": [ ]}]\n"));
    CHECK(json_ok("0"));
    CHECK(json_ok("\"x\""));
    CHECK(!json_ok(""));
    CHECK(!json_ok("{"));
    CHECK(!json_ok("{\"a\":}"));
    CHECK(!json_ok("{\"a\" 1}"));
    CHECK(!json_ok("{a:1}"));
    CHECK(!json_ok("[1,]"));
    CHECK(!json_ok("[1 2]"));
    CHECK(!json_ok("{} extra"));
    CHECK(!json_ok("01"));
    CHECK(!json_ok("1."));
    CHECK(!json_ok("\"bad \\q\""));
    CHECK(!json_ok("\"bad \\u12\""));
    CHECK(!json_ok("\"unterminated"));
    CHECK(!json_ok("\"tab\there\""));
    CHECK(!json_ok("tru"));
    static const char nul_escape[] = {'"', '\\', 0, '"'};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_DATA, nul_escape, sizeof(nul_escape)),
             MOTECH_ERR_FORMAT);
    char nest[160];
    memset(nest, '[', 70);
    memset(nest + 70, ']', 70);
    nest[140] = 0;
    CHECK(!json_ok(nest)); /* deeper than the limit */
    memset(nest, '[', 20);
    memset(nest + 20, ']', 20);
    nest[40] = 0;
    CHECK(json_ok(nest));

    unsigned char png[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                             13,   'I', 'H', 'D', 'R',  0,    0,    0,    1, 0, 0,
                             0,    1,   8,   6,   0,    0,    0,    0,    0, 0, 0};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_IMAGE, png, sizeof(png)), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_IMAGE, png, 20), MOTECH_ERR_FORMAT);
    png[1] = 'X';
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_IMAGE, png, sizeof(png)), MOTECH_ERR_FORMAT);
    png[1] = 'P';
    png[23] = 0; /* height 0 */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_IMAGE, png, sizeof(png)), MOTECH_ERR_FORMAT);

    unsigned char wav[36] = {'R',  'I',  'F', 'F', 28,   0,    0, 0, 'W', 'A', 'V', 'E',
                             'f',  'm',  't', ' ', 16,   0,    0, 0, 1,   0,   1,   0,
                             0x44, 0xac, 0,   0,   0x88, 0x58, 1, 0, 2,   0,   16,  0};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_OK);
    wav[8] = 'X';
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_ERR_FORMAT);
    wav[8] = 'W';
    wav[16] = 8; /* fmt chunk too small */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, sizeof(wav)), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_SOUND, wav, 10), MOTECH_ERR_FORMAT);

    unsigned char mid[14] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, mid, sizeof(mid)), MOTECH_OK);
    mid[7] = 7;
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, mid, sizeof(mid)), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MUSIC, mid, 4), MOTECH_ERR_FORMAT);
    test_song_headers();

    const char *txt = "0001 images/world/0001.png\n";
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_TEXT, txt, strlen(txt)), MOTECH_OK);
    const char nul_txt[4] = {'a', 0, 'b', '\n'};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_TEXT, nul_txt, sizeof(nul_txt)),
             MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_BINARY, nul_txt, sizeof(nul_txt)), MOTECH_OK);

    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_UNKNOWN, mid, sizeof(mid)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_DATA, nullptr, 0), MOTECH_ERR_INVALID);
}

static void test_vfs(void) {
    const char *root = "/mem/vfs";
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, root, "base/data/config.json", "{\"from\":\"base\"}");
    memfs_text(&fs, root, "base/data/only_base.json", "{}");
    memfs_png(&fs, root, "base/images/logo.png");
    memfs_wav(&fs, root, "base/audio/hit.wav");
    memfs_mid(&fs, root, "base/music/theme.mid");
    memfs_text(&fs, root, "mods/alpha/data/config.json", "{\"from\":\"alpha\"}");
    memfs_text(&fs, root, "mods/alpha/data/only_alpha.json", "{}");
    memfs_text(&fs, root, "mods/beta/data/config.json", "{\"from\":\"beta\"}");
    memfs_png(&fs, root, "mods/beta/images/logo.png");
    memfs_text(&fs, root, "base/data/.hidden.json", "ignored");

    MoTechVfs *vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_layer_count(vfs), 0u);
    CHECK_EQ(motech_vfs_exists(vfs, "data/config.json"), 0);

    /* mount failure leaves nothing behind */
    const char *missing[] = {"alpha", "nope"};
    CHECK_EQ(motech_vfs_mount(vfs, root, missing, 2), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_layer_count(vfs), 0u);
    const char *badname[] = {"../alpha"};
    CHECK_EQ(motech_vfs_mount(vfs, root, badname, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_layer_count(vfs), 0u);

    /* base then alpha then beta: the last mod wins */
    const char *mods[] = {"alpha", "beta"};
    CHECK_EQ(motech_vfs_mount(vfs, root, mods, 2), MOTECH_OK);
    CHECK_EQ(motech_vfs_layer_count(vfs), 3u);
    CHECK_STR(motech_vfs_layer_name(vfs, 0), "base");
    CHECK_STR(motech_vfs_layer_name(vfs, 2), "beta");
    CHECK(motech_vfs_layer_name(vfs, 3) == nullptr);

    char text[64];
    CHECK_EQ(read_text(vfs, "data/config.json", text, sizeof(text)), MOTECH_OK);
    CHECK_STR(text, "{\"from\":\"beta\"}");
    size_t layer = 99;
    char full[512];
    CHECK_EQ(motech_vfs_resolve(vfs, "data/config.json", full, sizeof(full), &layer), MOTECH_OK);
    CHECK_EQ(layer, 2u);
    CHECK(strstr(full, "mods/beta/data/config.json") != nullptr);
    CHECK_EQ(motech_vfs_resolve(vfs, "data/only_alpha.json", nullptr, 0, &layer), MOTECH_OK);
    CHECK_EQ(layer, 1u);
    CHECK_EQ(motech_vfs_resolve(vfs, "data/only_base.json", nullptr, 0, &layer), MOTECH_OK);
    CHECK_EQ(layer, 0u);
    CHECK_EQ(motech_vfs_resolve(vfs, "data/config.json", full, 4, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_resolve(vfs, "data/none.json", nullptr, 0, nullptr), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_resolve(vfs, "../x.json", nullptr, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_exists(vfs, "data/only_alpha.json"), 1);
    CHECK_EQ(motech_vfs_exists(vfs, "data"), 0); /* a directory is not a file */
    CHECK_EQ(motech_vfs_exists(vfs, "data/.hidden.json"), 0);

    /* binary read is exact and NUL terminated */
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(motech_vfs_read(vfs, "music/theme.mid", &data, &size), MOTECH_OK);
    CHECK_EQ(size, 14u);
    CHECK_EQ(((unsigned char *)data)[14], 0);
    motech_vfs_free(data);
    CHECK_EQ(motech_vfs_read(vfs, "music/none.mid", &data, &size), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_read(vfs, "music/theme.mid", nullptr, &size), MOTECH_ERR_INVALID);

    /* one layer alone, also under a layer that has the file too */
    const char *config = "data/config.json";
    CHECK_EQ(motech_vfs_read_layer(vfs, 0, config, &data, &size), MOTECH_OK);
    CHECK_STR((const char *)data, "{\"from\":\"base\"}");
    motech_vfs_free(data);
    CHECK_EQ(motech_vfs_read_layer(vfs, 1, config, &data, &size), MOTECH_OK);
    CHECK_STR((const char *)data, "{\"from\":\"alpha\"}");
    motech_vfs_free(data);
    CHECK_EQ(motech_vfs_read_layer(vfs, 1, "data/only_base.json", &data, &size),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_read_layer(vfs, 9, config, &data, &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_read_layer(nullptr, 0, config, &data, &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_read_layer(vfs, 0, "../x.json", &data, &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_read_layer(vfs, 0, config, nullptr, &size), MOTECH_ERR_INVALID);

    /* a file bigger than the first read buffer */
    char *big = (char *)malloc(10001);
    CHECK(big != nullptr);
    if (big != nullptr) {
        memset(big, ' ', 10000);
        big[0] = '[';
        big[9999] = ']';
        big[10000] = 0;
        memfs_text(&fs, root, "mods/alpha/data/big.json", big);
    }
    free(big);
    CHECK_EQ(motech_vfs_read(vfs, "data/big.json", &data, &size), MOTECH_OK);
    CHECK_EQ(size, 10000u);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_DATA, data, size), MOTECH_OK);
    motech_vfs_free(data);

    /* merged, sorted listing with winning layers */
    Listing list;
    memset(&list, 0, sizeof(list));
    CHECK_EQ(motech_vfs_list(vfs, nullptr, on_list, &list), MOTECH_OK);
    CHECK_EQ(list.count, 7u);
    for (size_t i = 1; i < list.count; i++) {
        CHECK(strcmp(list.paths[i - 1], list.paths[i]) < 0);
    }
    CHECK_STR(list.paths[0], "audio/hit.wav");
    CHECK_STR(list.paths[2], "data/config.json");
    CHECK_EQ(list.layers[2], 2u);
    CHECK_STR(list.paths[4], "data/only_base.json");
    CHECK_EQ(list.layers[4], 0u);
    memset(&list, 0, sizeof(list));
    CHECK_EQ(motech_vfs_list(vfs, "images/", on_list, &list), MOTECH_OK);
    CHECK_EQ(list.count, 1u);
    CHECK_EQ(list.layers[0], 2u); /* beta replaced the base logo */

    /* the mount order decides, not the names */
    MoTechVfs *swapped = vfs_on(&fs);
    const char *rev[] = {"beta", "alpha"};
    CHECK_EQ(motech_vfs_mount(swapped, root, rev, 2), MOTECH_OK);
    CHECK_EQ(read_text(swapped, "data/config.json", text, sizeof(text)), MOTECH_OK);
    CHECK_STR(text, "{\"from\":\"alpha\"}");
    motech_vfs_destroy(swapped);

    /* base only */
    MoTechVfs *only = vfs_on(&fs);
    CHECK_EQ(motech_vfs_mount(only, root, nullptr, 0), MOTECH_OK);
    CHECK_EQ(read_text(only, "data/config.json", text, sizeof(text)), MOTECH_OK);
    CHECK_STR(text, "{\"from\":\"base\"}");
    motech_vfs_destroy(only);

    /* pack plugin table */
    MoTechPackApi api;
    motech_vfs_pack_api(vfs, &api);
    CHECK_EQ(api.exists(api.self, "data/config.json"), 1);
    CHECK_EQ(api.exists(api.self, "data/none.json"), 0);
    CHECK_EQ(api.read(api.self, "data/config.json", &data, &size), MOTECH_OK);
    CHECK_STR((const char *)data, "{\"from\":\"beta\"}");
    api.release(api.self, data);

    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

static void test_validate(void) {
    const char *root = "/mem/validate";
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, root, "base/data/ok.json", "{}");
    memfs_png(&fs, root, "base/images/ok.png");
    memfs_text(&fs, root, "base/data/broken.json", "{oops");
    memfs_text(&fs, root, "base/images/fake.png", "not a png");
    memfs_text(&fs, root, "base/notes.txt", "stray file");
    memfs_text(&fs, root, "base/data/Upper.json", "{}");
    memfs_text(&fs, root, "mods/fix/data/broken.json", "{}");

    MoTechVfs *vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_mount(vfs, root, nullptr, 0), MOTECH_OK);
    Report rep;
    memset(&rep, 0, sizeof(rep));
    size_t problems = 99;
    CHECK_EQ(motech_vfs_validate(vfs, on_report, &rep, &problems), MOTECH_OK);
    CHECK_EQ(problems, 4u);
    CHECK_EQ(rep.count, 4u);
    /* sorted by path */
    CHECK_STR(rep.paths[0], "data/Upper.json");
    CHECK_EQ(rep.statuses[0], MOTECH_ERR_FORMAT);
    CHECK_STR(rep.paths[1], "data/broken.json");
    CHECK_STR(rep.paths[2], "images/fake.png");
    CHECK_STR(rep.paths[3], "notes.txt");
    motech_vfs_destroy(vfs);

    /* a mod that replaces the broken file clears that problem */
    vfs = vfs_on(&fs);
    const char *mods[] = {"fix"};
    CHECK_EQ(motech_vfs_mount(vfs, root, mods, 1), MOTECH_OK);
    CHECK_EQ(motech_vfs_validate(vfs, nullptr, nullptr, &problems), MOTECH_OK);
    CHECK_EQ(problems, 3u);
    motech_vfs_destroy(vfs);

    /* a clean pack reports nothing */
    memfs_free(&fs);
    memfs_init(&fs);
    memfs_text(&fs, root, "base/data/ok.json", "[]");
    vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_mount(vfs, root, nullptr, 0), MOTECH_OK);
    CHECK_EQ(motech_vfs_validate(vfs, on_report, &rep, &problems), MOTECH_OK);
    CHECK_EQ(problems, 0u);
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

static void test_textures_fonts(void) {
    CHECK_EQ(motech_pack_classify("textures/wall.png"), MOTECH_ASSET_IMAGE);
    CHECK_EQ(motech_pack_classify("textures/sky/top.png"), MOTECH_ASSET_IMAGE);
    CHECK_EQ(motech_pack_classify("textures/index.txt"), MOTECH_ASSET_TEXT);
    CHECK_EQ(motech_pack_classify("fonts/metro.png"), MOTECH_ASSET_IMAGE);
    CHECK_EQ(motech_pack_classify("fonts/metro.txt"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("textures/wall.wav"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("textures/.png"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("texture/wall.png"), MOTECH_ASSET_UNKNOWN);
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_IMAGE), "images");
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_TEXT), "images");
    CHECK_EQ(motech_pack_validate_path("textures/wall.png"), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_path("fonts/metro.png"), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_path("fonts/metro.bin"), MOTECH_ERR_FORMAT);
}

static void test_prefixes(void) {
    static const char *const good[] = {"images/", "textures/", "fonts/",  "audio/",
                                       "music/",  "data/",     "levels/", "models/"};
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        CHECK(motech_pack_prefix_valid(good[i]));
    }
    static const char *const bad[] = {"",        "/",        "images",    "image/", "imagesx/",
                                      "Images/", "images//", "images/x/", "other/"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!motech_pack_prefix_valid(bad[i]));
    }
    CHECK(!motech_pack_prefix_valid(nullptr));
}

/* A layer folder whose files no longer fit a path is an error, never a missing file. */
static MoTechFsKind long_kind(void *, const char *path) {
    return strstr(path, ".json") != nullptr ? MOTECH_FS_FILE : MOTECH_FS_DIR;
}

static int long_list(void *, const char *, MoTechFsNameFn fn, void *user) {
    return fn(user, "a.json");
}

static void test_long_paths(void) {
    static char dir[4094];
    memset(dir, 'd', sizeof(dir) - 1);
    MoTechFs fs = {.kind = long_kind, .list = long_list};
    MoTechVfs *vfs = motech_vfs_create();
    motech_vfs_set_fs(vfs, &fs);
    CHECK_EQ(motech_vfs_add_layer(vfs, "low", "short"), MOTECH_OK);
    CHECK_EQ(motech_vfs_resolve(vfs, "data/a.json", nullptr, 0, nullptr), MOTECH_OK);
    CHECK_EQ(motech_vfs_add_layer(vfs, "deep", dir), MOTECH_OK);
    CHECK_EQ(motech_vfs_resolve(vfs, "data/a.json", nullptr, 0, nullptr), MOTECH_ERR_INVALID);
    size_t problems = 0;
    CHECK_EQ(motech_vfs_validate(vfs, nullptr, nullptr, &problems), MOTECH_ERR_INVALID);
    motech_vfs_destroy(vfs);
}

/* A folder tree with no bottom, such as a hostile pack could nest. */
static MoTechFsKind nest_kind(void *self, const char *path) {
    (void)self;
    (void)path;
    return MOTECH_FS_DIR;
}

static int nest_list(void *self, const char *dir, MoTechFsNameFn fn, void *user) {
    (void)dir;
    (*(int *)self)++;
    return fn(user, "d");
}

/* The walk stops at the longest pack path, and an empty root is not the disk root. */
static void test_hostile_mounts(void) {
    int lists = 0;
    MoTechFs fs = {.self = &lists, .kind = nest_kind, .list = nest_list};
    MoTechVfs *vfs = motech_vfs_create();
    motech_vfs_set_fs(vfs, &fs);
    CHECK_EQ(motech_vfs_mount(vfs, "", nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_remount(vfs, "", nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_layer_count(vfs), 0u);
    CHECK_EQ(motech_vfs_add_layer(vfs, "nest", "nest"), MOTECH_OK);
    size_t problems = 0;
    CHECK_EQ(motech_vfs_validate(vfs, nullptr, nullptr, &problems), MOTECH_ERR_INVALID);
    CHECK(lists <= 129); /* one for the root and one for each folder of a 255 byte path */
    motech_vfs_destroy(vfs);
}

/* Notes each path asked about, with a bar after it, in a buffer of 256 bytes. */
static MoTechFsKind slash_kind(void *self, const char *path) {
    test_append((char *)self, 256, path);
    test_append((char *)self, 256, "|");
    return strstr(path, ".json") != nullptr ? MOTECH_FS_FILE : MOTECH_FS_DIR;
}

/* A root that ends in a slash gets no second one, which Windows reads as a server name. */
static void test_slash_roots(void) {
    static const struct {
        const char *root;
        const char *mounted;
    } cases[] = {{"/", "/base|/mods/m|"}, {"r/", "r/base|r/mods/m|"}, {"r", "r/base|r/mods/m|"}};
    char asked[256] = "";
    MoTechFs fs = {.self = asked, .kind = slash_kind, .list = long_list};
    MoTechVfs *vfs = motech_vfs_create();
    motech_vfs_set_fs(vfs, &fs);
    const char *const mods[] = {"m"};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        asked[0] = 0;
        CHECK_EQ(motech_vfs_remount(vfs, cases[i].root, mods, 1), MOTECH_OK);
        CHECK_STR(asked, cases[i].mounted);
    }
    /* "\" and a name would be read as a server */
    CHECK_EQ(motech_vfs_mount(vfs, "\\", nullptr, 0), MOTECH_ERR_INVALID);

    motech_vfs_clear(vfs);
    CHECK_EQ(motech_vfs_add_layer(vfs, "top", "/"), MOTECH_OK);
    char full[32] = "";
    CHECK_EQ(motech_vfs_resolve(vfs, "data/a.json", full, sizeof(full), nullptr), MOTECH_OK);
    CHECK_STR(full, "/data/a.json");
    asked[0] = 0;
    CHECK_EQ(motech_vfs_list(vfs, nullptr, on_list, &(Listing){0}), MOTECH_OK);
    CHECK_STR(asked, "/a.json|/a.json|");
    motech_vfs_destroy(vfs);
}

static void test_models(void) {
    CHECK_EQ(motech_pack_classify("models/ship.glb"), MOTECH_ASSET_MODEL);
    CHECK_EQ(motech_pack_classify("models/props/crate.glb"), MOTECH_ASSET_MODEL);
    CHECK_EQ(motech_pack_classify("models/ship.gltf"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("models/.glb"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("images/ship.glb"), MOTECH_ASSET_UNKNOWN);
    CHECK_EQ(motech_pack_classify("mesh/ship.glb"), MOTECH_ASSET_UNKNOWN);
    CHECK_STR(motech_pack_asset_dir(MOTECH_ASSET_MODEL), "models");
    CHECK_EQ(motech_pack_validate_path("models/ship.glb"), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_path("models/ship.obj"), MOTECH_ERR_FORMAT);

    unsigned char glb[24] = {'g', 'l', 'T', 'F', 2,   0,   0,   0,   24,  0,   0,   0,
                             4,   0,   0,   0,   'J', 'S', 'O', 'N', '{', '}', ' ', ' '};
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, sizeof(glb)), MOTECH_OK);
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, 19), MOTECH_ERR_FORMAT);
    glb[0] = 'X';
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, sizeof(glb)), MOTECH_ERR_FORMAT);
    glb[0] = 'g';
    glb[4] = 1; /* glTF 1 is refused */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, sizeof(glb)), MOTECH_ERR_FORMAT);
    glb[4] = 2;
    glb[8] = 30; /* header length differs from the size */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, sizeof(glb)), MOTECH_ERR_FORMAT);
    glb[8] = 24;
    glb[12] = 5; /* chunk runs past the end */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, sizeof(glb)), MOTECH_ERR_FORMAT);
    glb[12] = 4;
    glb[16] = 'B'; /* first chunk is not JSON */
    CHECK_EQ(motech_pack_validate_data(MOTECH_ASSET_MODEL, glb, sizeof(glb)), MOTECH_ERR_FORMAT);
    glb[16] = 'J';

    const char *root = "/mem/models";
    MemFs fs;
    memfs_init(&fs);
    memfs_bytes(&fs, root, "base/models/ship.glb", glb, sizeof(glb));
    memfs_text(&fs, root, "base/models/bad.glb", "not a glb file at all");
    MoTechVfs *vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_mount(vfs, root, nullptr, 0), MOTECH_OK);
    Report rep;
    memset(&rep, 0, sizeof(rep));
    size_t problems = 99;
    CHECK_EQ(motech_vfs_validate(vfs, on_report, &rep, &problems), MOTECH_OK);
    CHECK_EQ(problems, 1u);
    CHECK_EQ(rep.count, 1u);
    CHECK_STR(rep.paths[0], "models/bad.glb");
    CHECK_EQ(rep.statuses[0], MOTECH_ERR_FORMAT);
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

static void test_sandboxed_reads(void) {
    MemFs fs;
    memfs_init(&fs);
    memfs_png(&fs, "/mem/s", "base/images/ok.png");
    memfs_text(&fs, "/mem/s", "base/images/bad.png", "this is not a png");
    memfs_text(&fs, "/mem/s", "base/data/bad.json", "{\"open\": ");
    memfs_text(&fs, "/mem/s", "base/notes/readme.md", "outside the canonical layout");
    memfs_text(&fs, "/mem/s", "base/data/ok.json", "{}");
    MoTechVfs *vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_mount(vfs, "/mem/s", nullptr, 0), MOTECH_OK);

    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(motech_vfs_read(vfs, "images/ok.png", &data, &size), MOTECH_OK);
    CHECK_EQ(size, 33u);
    motech_vfs_free(data);

    /* a file with a wrong header or syntax is never handed out */
    data = nullptr;
    CHECK_EQ(motech_vfs_read(vfs, "images/bad.png", &data, &size), MOTECH_ERR_FORMAT);
    CHECK(data == nullptr);
    CHECK_EQ(motech_vfs_read(vfs, "data/bad.json", &data, &size), MOTECH_ERR_FORMAT);
    CHECK(data == nullptr);
    /* a path outside the canonical layout is refused although the file exists */
    CHECK(motech_vfs_exists(vfs, "notes/readme.md"));
    CHECK_EQ(motech_vfs_read(vfs, "notes/readme.md", &data, &size), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_vfs_read(vfs, "../escape.png", &data, &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_read(vfs, "images/missing.png", &data, &size), MOTECH_ERR_NOT_FOUND);

    /* every kind has a cap, an unknown kind has none */
    CHECK_EQ(motech_pack_max_bytes(MOTECH_ASSET_UNKNOWN), 0u);
    for (int k = MOTECH_ASSET_IMAGE; k <= MOTECH_ASSET_BINARY; k++) {
        size_t cap = motech_pack_max_bytes((MoTechAssetKind)k);
        CHECK(cap > 0u && cap <= ((size_t)64 << 20));
    }

    /* a text file is capped at 1 MiB: the limit passes, one byte more is refused */
    size_t limit = motech_pack_max_bytes(MOTECH_ASSET_TEXT);
    unsigned char *big = (unsigned char *)malloc(limit + 1);
    CHECK(big != nullptr);
    if (big != nullptr) {
        memset(big, 'a', limit + 1);
        memfs_bytes(&fs, "/mem/s", "base/data/at.txt", big, limit);
        memfs_bytes(&fs, "/mem/s", "base/data/over.txt", big, limit + 1);
        CHECK_EQ(motech_vfs_read(vfs, "data/at.txt", &data, &size), MOTECH_OK);
        CHECK_EQ(size, limit);
        motech_vfs_free(data);
        data = nullptr;
        CHECK_EQ(motech_vfs_read(vfs, "data/over.txt", &data, &size), MOTECH_ERR_FORMAT);
        CHECK(data == nullptr);
        free(big);
    }
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

typedef struct Reloads {
    int calls;
    size_t layers;
    uint64_t generation;
} Reloads;

static void on_reload(void *user, const MoTechVfs *vfs) {
    Reloads *r = (Reloads *)user;
    r->calls++;
    r->layers = motech_vfs_layer_count(vfs);
    r->generation = motech_vfs_generation(vfs);
}

static void test_live_remount(void) {
    MemFs fs;
    memfs_init(&fs);
    memfs_png(&fs, "/mem/one", "base/images/a.png");
    memfs_png(&fs, "/mem/two", "base/images/b.png");
    memfs_png(&fs, "/mem/two", "mods/extra/images/c.png");
    MoTechVfs *vfs = vfs_on(&fs);
    Reloads rel = {0, 0, 0};
    motech_vfs_set_reload(vfs, on_reload, &rel);
    CHECK_EQ(motech_vfs_generation(vfs), 0u);
    CHECK_EQ(motech_vfs_mount(vfs, "/mem/one", nullptr, 0), MOTECH_OK);
    CHECK(motech_vfs_exists(vfs, "images/a.png"));
    CHECK_EQ(rel.calls, 0); /* a plain mount is not a swap */

    /* the packs swap while the vfs stays alive */
    const char *const mods[] = {"extra"};
    CHECK_EQ(motech_vfs_remount(vfs, "/mem/two", mods, 1), MOTECH_OK);
    CHECK_EQ(rel.calls, 1);
    CHECK_EQ(rel.layers, 2u);
    CHECK_EQ(rel.generation, 1u);
    CHECK(!motech_vfs_exists(vfs, "images/a.png"));
    CHECK(motech_vfs_exists(vfs, "images/b.png"));
    CHECK(motech_vfs_exists(vfs, "images/c.png"));
    CHECK_STR(motech_vfs_layer_name(vfs, 1), "extra");

    /* a refused remount keeps the old layers, the generation and the callback count */
    CHECK_EQ(motech_vfs_remount(vfs, "/mem/missing", nullptr, 0), MOTECH_ERR_NOT_FOUND);
    const char *const bad[] = {"Bad Name"};
    CHECK_EQ(motech_vfs_remount(vfs, "/mem/one", bad, 1), MOTECH_ERR_INVALID);
    const char *const absent[] = {"nomod"};
    CHECK_EQ(motech_vfs_remount(vfs, "/mem/one", absent, 1), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_remount(nullptr, "/mem/one", nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_generation(vfs), 1u);
    CHECK_EQ(rel.calls, 1);
    CHECK_EQ(motech_vfs_layer_count(vfs), 2u);
    CHECK(motech_vfs_exists(vfs, "images/c.png"));

    /* clear empties the view, mounting again works */
    motech_vfs_clear(vfs);
    CHECK_EQ(motech_vfs_layer_count(vfs), 0u);
    CHECK_EQ(rel.calls, 2);
    CHECK_EQ(rel.layers, 0u);
    CHECK_EQ(motech_vfs_generation(vfs), 2u);
    CHECK(!motech_vfs_exists(vfs, "images/b.png"));
    CHECK_EQ(motech_vfs_remount(vfs, "/mem/one", nullptr, 0), MOTECH_OK);
    CHECK(motech_vfs_exists(vfs, "images/a.png"));
    CHECK_EQ(motech_vfs_generation(vfs), 3u);

    /* without a callback a swap still counts */
    motech_vfs_set_reload(vfs, nullptr, nullptr);
    motech_vfs_clear(vfs);
    CHECK_EQ(rel.calls, 3);
    CHECK_EQ(motech_vfs_generation(vfs), 4u);
    motech_vfs_clear(nullptr);
    CHECK_EQ(motech_vfs_generation(nullptr), 0u);
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

/* Base and eight mods: the last holder wins, and one missing mod keeps the whole old stack. */
static void test_deep_mod_stack(void) {
    static const char *const mods[] = {"m1", "m2", "m3", "m4", "m5", "m6", "m7", "m8"};
    constexpr size_t count = sizeof(mods) / sizeof(mods[0]);
    const char *root = "/mem/deep";
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, root, "base/data/shared.json", "{}");
    char path[64];
    for (size_t i = 0; i < count; i++) {
        test_format(path, sizeof(path), "mods/%s/data/shared.json", mods[i]);
        memfs_text(&fs, root, path, "{}");
        test_format(path, sizeof(path), "mods/%s/data/%s.json", mods[i], mods[i]);
        memfs_text(&fs, root, path, "{}");
    }
    MoTechVfs *vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_mount(vfs, root, mods, count), MOTECH_OK);
    CHECK_EQ(motech_vfs_layer_count(vfs), count + 1);
    Listing list = {};
    CHECK_EQ(motech_vfs_list(vfs, nullptr, on_list, &list), MOTECH_OK);
    CHECK_EQ(list.count, count + 1);
    for (size_t i = 0; i < count; i++) {
        test_format(path, sizeof(path), "data/%s.json", mods[i]);
        CHECK_STR(list.paths[i], path);
        CHECK_EQ(list.layers[i], i + 1);
    }
    CHECK_STR(list.paths[count], "data/shared.json");
    CHECK_EQ(list.layers[count], count);

    static const char *const broken[] = {"m1", "m2", "m3", "m4", "gone", "m6", "m7", "m8"};
    CHECK_EQ(motech_vfs_remount(vfs, root, broken, count), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_layer_count(vfs), count + 1);
    CHECK_STR(motech_vfs_layer_name(vfs, 5), "m5");
    CHECK_EQ(motech_vfs_generation(vfs), 0u);
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

/* One edition with one data file that a mod may replace. */
static const MoTechAssetExpect kGateFiles[] = {
    {.path = "data/x.json", .kind = MOTECH_ASSET_DATA, .allow_mod_override = true}};

/* A root that ends in a slash mounts its mods, with no second slash in their folders. */
static void test_gate_slash_root(void) {
    static const MoTechEditionCatalog edition = {
        .edition_id = "one", .common = kGateFiles, .common_count = 1};
    static const MoTechModpackDecl decls[] = {
        {.capabilities = MOTECH_MOD_ASSETS_OVERRIDE, .editions = &edition, .edition_count = 1},
        {.capabilities = MOTECH_MOD_ADDITIVE, .editions = &edition, .edition_count = 1}};
    static const char *const roots[] = {"/mem/g", "/mem/g/"};
    static const char *const mods[] = {"m"};
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, "/mem/g", "base/data/x.json", "{}");
    memfs_text(&fs, "/mem/g", "mods/m/data/y.json", "{}");
    for (size_t d = 0; d < 2; d++) {
        for (size_t i = 0; i < 2; i++) {
            MoTechBootConfig config = {
                .fs = &fs.api, .root = roots[i], .mods = mods, .mod_count = 1, .decl = &decls[d]};
            MoTechBootGate *gate = nullptr;
            CHECK_EQ(motech_boot_gate_create(&config, &gate), MOTECH_OK);
            if (gate == nullptr) {
                continue;
            }
            CHECK_EQ(motech_boot_gate_step(gate, 8), 0u);
            /* without the additive flag the new file of the mod is refused */
            CHECK_EQ(motech_boot_gate_issue_count(gate), d == 0 ? 1u : 0u);
            motech_boot_gate_destroy(gate);
        }
    }
    memfs_free(&fs);
}

/* Tells whether the manifest text makes the gate detect the edition of the id. */
static bool edition_detected(const char *id, const char *manifest) {
    MemFs fs;
    memfs_init(&fs);
    memfs_text(&fs, "/mem/e", "base/data/x.json", "{}");
    memfs_text(&fs, "/mem/e", "base/data/manifest.json", manifest);
    MoTechEditionCatalog edition = {.edition_id = id,
                                    .manifest_path = "data/manifest.json",
                                    .common = kGateFiles,
                                    .common_count = 1};
    MoTechModpackDecl decl = {.editions = &edition, .edition_count = 1};
    MoTechBootConfig config = {.fs = &fs.api, .root = "/mem/e", .decl = &decl};
    MoTechBootGate *gate = nullptr;
    CHECK_EQ(motech_boot_gate_create(&config, &gate), MOTECH_OK);
    bool found = motech_boot_gate_edition(gate) != nullptr;
    motech_boot_gate_destroy(gate);
    memfs_free(&fs);
    return found;
}

/* The edition member compares as a JSON string, so any legal spelling of it counts. */
static void test_manifest_escapes(void) {
    CHECK(edition_detected("us/1", "{\"edition\":\"us/1\"}"));
    CHECK(edition_detected("us/1", "{\"edition\":\"us\\/1\"}"));
    CHECK(edition_detected("us/1", "{\"edition\":\"\\u0075s\\u002F1\"}"));
    CHECK(edition_detected("us/1", "{\"edi\\u0074ion\":\"us/1\"}"));
    CHECK(edition_detected("a\"\\\n\t", "{\"edition\":\"a\\\"\\\\\\n\\t\"}"));
    /* two, three and four bytes of UTF-8 */
    CHECK(edition_detected("\xc3\xa9\xe2\x82\xac\xf0\x9f\x8e\xae",
                           "{\"edition\":\"\\u00e9\\u20ac\\ud83c\\udfae\"}"));
    /* a repeated member counts however it is spelled */
    CHECK(!edition_detected("us", "{\"edition\":\"us\",\"edi\\u0074ion\":\"eu\"}"));
    /* a NUL, a lone surrogate, a shorter and a longer value are never the id */
    CHECK(!edition_detected("us", "{\"edition\":\"us\\u0000x\"}"));
    CHECK(!edition_detected("us", "{\"edition\":\"us\\ud800\"}"));
    CHECK(!edition_detected("us", "{\"edition\":\"u\"}"));
    CHECK(!edition_detected("us", "{\"edition\":\"uss\"}"));
    CHECK(!edition_detected("us", "{\"edition\":\"us\\\\\"}"));
}

static void check_sha(const char *text, const char *hex) {
    MoTechDigest d;
    char out[65];
    motech_pack_sha256(text, strlen(text), &d);
    motech_pack_digest_hex(&d, out);
    CHECK_STR(out, hex);
    CHECK_EQ(strlen(out), 64u);
}

static void manifest_hex(const MoTechVfs *vfs, char out[65]) {
    MoTechDigest d;
    CHECK_EQ(motech_vfs_manifest(vfs, &d), MOTECH_OK);
    motech_pack_digest_hex(&d, out);
}

/* Pieces of any size give the digest of the whole. */
static void test_digest_in_pieces(void) {
    unsigned char bytes[300];
    for (size_t i = 0; i < sizeof(bytes); i++) {
        bytes[i] = (unsigned char)(i * 7);
    }
    MoTechDigest whole;
    motech_pack_sha256(bytes, sizeof(bytes), &whole);
    static const size_t sizes[] = {1, 63, 64, 65, 299, 300};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        MoTechDigestStream stream;
        MoTechDigest pieces;
        motech_pack_digest_start(&stream);
        for (size_t at = 0; at < sizeof(bytes); at += sizes[i]) {
            size_t left = sizeof(bytes) - at;
            motech_pack_digest_add(&stream, bytes + at, left < sizes[i] ? left : sizes[i]);
        }
        motech_pack_digest_end(&stream, &pieces);
        CHECK(motech_pack_digest_equal(&whole, &pieces));
    }
}

static void test_manifest(void) {
    check_sha("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_sha("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
              "248d6a61d20638b8e5c026930c3e6039a33ce459"
              "64ff2167f6ecedd419db06c1");
    MoTechDigest a;
    MoTechDigest b;
    motech_pack_sha256("x", 1, &a);
    motech_pack_sha256("x", 1, &b);
    CHECK(motech_pack_digest_equal(&a, &b));
    b.bytes[31] ^= 1u;
    CHECK(!motech_pack_digest_equal(&a, &b));
    CHECK(!motech_pack_digest_equal(&a, nullptr));

    /* game one: a base with a mod that overrides a data file */
    MemFs fs;
    memfs_init(&fs);
    memfs_png(&fs, "/mem/m1", "base/images/a.png");
    memfs_text(&fs, "/mem/m1", "base/data/x.json", "{\"v\":1}");
    memfs_text(&fs, "/mem/m1", "mods/m/data/x.json", "{\"v\":2}");
    /* game two holds the merged result as a single layer */
    memfs_png(&fs, "/mem/m2", "base/images/a.png");
    memfs_text(&fs, "/mem/m2", "base/data/x.json", "{\"v\":2}");
    MoTechVfs *vfs = vfs_on(&fs);
    const char *const mods[] = {"m"};
    CHECK_EQ(motech_vfs_mount(vfs, "/mem/m1", mods, 1), MOTECH_OK);
    char layered[65];
    char flat[65];
    char base_only[65];
    manifest_hex(vfs, layered);
    char again[65];
    manifest_hex(vfs, again);
    CHECK_STR(layered, again); /* deterministic */

    CHECK_EQ(motech_vfs_remount(vfs, "/mem/m2", nullptr, 0), MOTECH_OK);
    manifest_hex(vfs, flat);
    CHECK_STR(layered, flat); /* the same visible content gives the same checksum */

    CHECK_EQ(motech_vfs_remount(vfs, "/mem/m1", nullptr, 0), MOTECH_OK);
    manifest_hex(vfs, base_only);
    CHECK(strcmp(layered, base_only) != 0); /* different content gives a different checksum */

    /* one changed byte changes the checksum */
    memfs_text(&fs, "/mem/m2", "base/data/x.json", "{\"v\":3}");
    CHECK_EQ(motech_vfs_remount(vfs, "/mem/m2", nullptr, 0), MOTECH_OK);
    char edited[65];
    manifest_hex(vfs, edited);
    CHECK(strcmp(edited, flat) != 0);

    /* an invalid file refuses the manifest, and bad arguments are refused */
    memfs_text(&fs, "/mem/m2", "base/images/bad.png", "nope");
    MoTechDigest d;
    CHECK_EQ(motech_vfs_manifest(vfs, &d), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_vfs_manifest(nullptr, &d), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_manifest(vfs, nullptr), MOTECH_ERR_INVALID);
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
}

int main(void) {
    test_begin();
    test_gate_slash_root();
    test_manifest_escapes();
    test_rule_overflow();
    test_unreachable_rules();
    test_truncated_wav();
    test_sandboxed_reads();
    test_live_remount();
    test_deep_mod_stack();
    test_manifest();
    test_digest_in_pieces();
    test_models();
    test_textures_fonts();
    test_prefixes();
    test_long_paths();
    test_hostile_mounts();
    test_slash_roots();
    test_names_and_paths();
    test_content();
    test_vfs();
    test_validate();

    MemFs fs;
    memfs_init(&fs);
    MoTechVfs *vfs = vfs_on(&fs);
    CHECK_EQ(motech_vfs_add_layer(vfs, "x", "/definitely/not/here"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_vfs_add_layer(vfs, "", "."), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_vfs_add_layer(nullptr, "x", "."), MOTECH_ERR_INVALID);
    motech_vfs_destroy(vfs);
    memfs_free(&fs);
    return test_finish();
}
