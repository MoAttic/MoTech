#include "motech/pack_switch.h"

#include "check.h"
#include "memfs.h"
#include "motech/config.h"

static const char SCRATCH[] = "/mem/switch";
static const char ARCHIVE[] = "/mem/packs/dino-park/dino-park.modpak";
/* The longest id a pack may have, 64 bytes. */
static const char LONGEST[] = "abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz01";

/* One start of a program over a disk that outlives it. */
typedef struct Rig {
    MoTechCvarRegistry *cvars;
    MoTechConsole *con;
    MoTechConfig *cfg;
} Rig;

static void rig_open(Rig *r, MemFs *disk) {
    r->cvars = motech_cvar_registry_create();
    r->con = motech_console_create(r->cvars);
    r->cfg = motech_config_create(r->con, r->cvars, SCRATCH);
    CHECK(r->cfg != nullptr);
    motech_config_set_fs(r->cfg, &disk->api);
}

static void rig_close(Rig *r) {
    motech_config_destroy(r->cfg);
    motech_console_destroy(r->con);
    motech_cvar_registry_destroy(r->cvars);
}

static void test_names(void) {
    char name[MOTECH_PACK_SWITCH_NAME_MAX] = "";
    CHECK_EQ(motech_pack_switch_name("dino-park_2", name, sizeof name), MOTECH_OK);
    CHECK_STR(name, "pack.dino.park_2");
    CHECK_EQ(motech_pack_switch_name(LONGEST, name, sizeof name), MOTECH_OK);
    CHECK_EQ(strlen(name), sizeof name - 1);
    CHECK(motech_cvar_name_valid(name));
    char small[8] = "kept";
    CHECK_EQ(motech_pack_switch_name("abc", small, sizeof small), MOTECH_ERR_FULL);
    CHECK_STR(small, "kept");
    static const char *const wrong[] = {nullptr, "", "Dino", "a.b", "../up", "a b"};
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK_EQ(motech_pack_switch_name(wrong[i], name, sizeof name), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_pack_switch_name("abc", nullptr, 0), MOTECH_ERR_INVALID);
}

static void test_turns_alone(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    CHECK(motech_pack_switch_on(cvars, "a-b"));
    CHECK_EQ(motech_pack_switch_set(cvars, "a-b", false), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_pack_switch_register(cvars, "a-b"), MOTECH_OK);
    CHECK_EQ(motech_pack_switch_register(cvars, "a_b"), MOTECH_OK);
    CHECK_EQ(motech_pack_switch_set(cvars, "a-b", false), MOTECH_OK);
    CHECK(!motech_pack_switch_on(cvars, "a-b"));
    CHECK(motech_pack_switch_on(cvars, "a_b"));
    const MoTechCvar *cvar = motech_cvar_find(cvars, "pack.a.b");
    CHECK(cvar && cvar->modified && (cvar->flags & MOTECH_CVAR_ARCHIVE) != 0);
    CHECK_EQ(motech_pack_switch_register(cvars, "a-b"), MOTECH_OK);
    CHECK(!motech_pack_switch_on(cvars, "a-b"));
    CHECK_EQ(motech_cvar_set(cvars, "pack.a.b", "2"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_switch_set(cvars, "a-b", true), MOTECH_OK);
    CHECK(motech_pack_switch_on(cvars, "a-b"));
    CHECK_EQ(motech_pack_switch_set(cvars, "A", true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_switch_register(cvars, "A"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_switch_register(nullptr, "a"), MOTECH_ERR_INVALID);
    CHECK(motech_pack_switch_on(nullptr, "a"));
    motech_cvar_registry_destroy(cvars);
}

/* The choice outlives the program in the config, and the archive of the pack stays as it is. */
static void test_config_keeps_choice(void) {
    MemFs disk;
    memfs_init(&disk);
    CHECK_EQ(motech_fs_mkdirs(&disk.api, SCRATCH), MOTECH_OK);
    CHECK_EQ(motech_fs_mkdirs(&disk.api, "/mem/packs/dino-park"), MOTECH_OK);
    CHECK_EQ(disk.api.write(disk.api.self, ARCHIVE, "bytes", 5), MOTECH_OK);

    Rig first;
    rig_open(&first, &disk);
    CHECK_EQ(motech_pack_switch_register(first.cvars, "dino-park"), MOTECH_OK);
    CHECK_EQ(motech_pack_switch_register(first.cvars, LONGEST), MOTECH_OK);
    CHECK_EQ(motech_pack_switch_set(first.cvars, "dino-park", false), MOTECH_OK);
    CHECK_EQ(motech_config_save(first.cfg, "config.cfg"), MOTECH_OK);
    rig_close(&first);

    Rig second;
    char *text = nullptr;
    rig_open(&second, &disk);
    CHECK_EQ(motech_config_read_file(second.cfg, "config.cfg", &text), MOTECH_OK);
    CHECK_EQ(motech_config_load_text(second.cfg, text), MOTECH_OK);
    free(text);
    CHECK(!motech_pack_switch_on(second.cvars, "dino-park"));
    CHECK_EQ(motech_pack_switch_register(second.cvars, "dino-park"), MOTECH_OK);
    CHECK(!motech_pack_switch_on(second.cvars, "dino-park"));
    CHECK(motech_pack_switch_on(second.cvars, LONGEST));

    void *bytes = nullptr;
    size_t size = 0;
    CHECK_EQ(disk.api.read(disk.api.self, ARCHIVE, 16, &bytes, &size), MOTECH_OK);
    CHECK(size == 5 && memcmp(bytes, "bytes", 5) == 0);
    free(bytes);
    rig_close(&second);
    memfs_free(&disk);
}

static void test_repairs_saved_value(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    CHECK(motech_cvar_register(cvars, "pack.dino", "", MOTECH_CVAR_ARCHIVE) != nullptr);
    CHECK_EQ(motech_cvar_set(cvars, "pack.dino", "maybe"), MOTECH_OK);
    CHECK_EQ(motech_pack_switch_register(cvars, "dino"), MOTECH_ERR_FORMAT);
    CHECK(motech_pack_switch_on(cvars, "dino"));
    const MoTechCvar *repaired = motech_cvar_find(cvars, "pack.dino");
    CHECK_STR(repaired ? repaired->string : "", "1");
    CHECK_EQ(motech_cvar_set(cvars, "pack.dino", "maybe"), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pack_switch_register(cvars, "dino"), MOTECH_OK);
    motech_cvar_registry_destroy(cvars);
}

int main(void) {
    test_begin();
    test_names();
    test_turns_alone();
    test_config_keeps_choice();
    test_repairs_saved_value();
    return test_finish();
}
