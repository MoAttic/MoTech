#include "check.h"
#include "motech/plugin.h"

static MoTechPluginInfo info(uint32_t kind, uint32_t abi, const char *name, const void *api) {
    MoTechPluginInfo i = {kind, abi, name, api};
    return i;
}

int main(void) {
    test_begin();
    static const int api_token = 1;

    CHECK_STR(motech_status_name(MOTECH_OK), "ok");
    CHECK_STR(motech_status_name(MOTECH_ERR_VERSION), "version mismatch");
    CHECK_STR(motech_status_name(-12345), "unknown");
    CHECK_STR(motech_plugin_kind_name(MOTECH_PLUGIN_PHYSICS), "physics");
    CHECK_STR(motech_plugin_kind_name(MOTECH_PLUGIN_GAMEMOD), "gamemod");
    CHECK_STR(motech_plugin_kind_name(999), "unknown");

    /* version rules: same major, plugin minor not above host minor */
    uint32_t host = (1u << 16) | 2u;
    CHECK(motech_abi_compatible(host, (1u << 16) | 0u));
    CHECK(motech_abi_compatible(host, (1u << 16) | 2u));
    CHECK(!motech_abi_compatible(host, (1u << 16) | 3u));
    CHECK(!motech_abi_compatible(host, (2u << 16) | 0u));
    CHECK(!motech_abi_compatible(host, 0u));
    CHECK_EQ(MOTECH_ABI_VERSION_MAJOR(MOTECH_ABI_VERSION), MOTECH_ABI_MAJOR);
    CHECK_EQ(MOTECH_ABI_VERSION_MINOR(MOTECH_ABI_VERSION), MOTECH_ABI_MINOR);

    MoTechPluginRegistry *reg = motech_plugin_registry_create();
    CHECK(reg != nullptr);
    CHECK_EQ(motech_plugin_count(reg), 0u);
    CHECK(motech_plugin_find(reg, MOTECH_PLUGIN_PACK) == nullptr);

    /* the registry keeps its own copy of the name */
    char name[16] = "first";
    MoTechPluginInfo a = info(MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, name, &api_token);
    CHECK_EQ(motech_plugin_register(reg, &a), MOTECH_OK);
    memcpy(name, "changed", sizeof("changed"));
    const MoTechPluginInfo *found = motech_plugin_find(reg, MOTECH_PLUGIN_PACK);
    CHECK(found != nullptr);
    if (found) {
        CHECK_STR(found->name, "first");
        CHECK(found->api == &api_token);
        CHECK_EQ(found->kind, (uint32_t)MOTECH_PLUGIN_PACK);
    }
    CHECK_EQ(motech_plugin_count(reg), 1u);

    /* one plugin per kind */
    CHECK_EQ(motech_plugin_register(reg, &a), MOTECH_ERR_EXISTS);

    /* every defined kind registers */
    for (uint32_t k = MOTECH_PLUGIN_RENDERER; k < MOTECH_PLUGIN_KIND_COUNT; k++) {
        MoTechPluginInfo p = info(k, MOTECH_ABI_VERSION, "p", &api_token);
        CHECK_EQ(motech_plugin_register(reg, &p), MOTECH_OK);
    }
    CHECK_EQ(motech_plugin_count(reg), (size_t)(MOTECH_PLUGIN_KIND_COUNT - 1));

    /* invalid input */
    MoTechPluginInfo bad = info(MOTECH_PLUGIN_NONE, MOTECH_ABI_VERSION, "x", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &bad), MOTECH_ERR_INVALID);
    bad = info(MOTECH_PLUGIN_KIND_COUNT, MOTECH_ABI_VERSION, "x", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &bad), MOTECH_ERR_INVALID);
    bad = info(MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, nullptr, &api_token);
    CHECK_EQ(motech_plugin_register(reg, &bad), MOTECH_ERR_INVALID);
    bad = info(MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, "x", nullptr);
    CHECK_EQ(motech_plugin_register(reg, &bad), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_plugin_register(reg, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_plugin_register(nullptr, &a), MOTECH_ERR_INVALID);

    /* unregister then replace */
    CHECK_EQ(motech_plugin_unregister(reg, MOTECH_PLUGIN_PACK), MOTECH_OK);
    CHECK_EQ(motech_plugin_unregister(reg, MOTECH_PLUGIN_PACK), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_plugin_unregister(reg, MOTECH_PLUGIN_NONE), MOTECH_ERR_INVALID);
    CHECK(motech_plugin_find(reg, MOTECH_PLUGIN_PACK) == nullptr);
    MoTechPluginInfo b = info(MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, "second", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &b), MOTECH_OK);
    CHECK_STR(motech_plugin_find(reg, MOTECH_PLUGIN_PACK)->name, "second");

    motech_plugin_registry_destroy(reg);

    /* version gate */
    reg = motech_plugin_registry_create();
    MoTechPluginInfo newer = info(MOTECH_PLUGIN_UI, MOTECH_ABI_VERSION + 1, "newer", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &newer), MOTECH_ERR_VERSION);
    MoTechPluginInfo major =
        info(MOTECH_PLUGIN_UI, (MOTECH_ABI_MAJOR + 1) << 16, "major", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &major), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_plugin_count(reg), 0u);
    motech_plugin_registry_destroy(reg);

    return test_finish();
}
