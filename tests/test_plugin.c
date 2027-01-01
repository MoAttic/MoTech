#include <limits.h>

#include "check.h"
#include "motech/plugin.h"

/* Every status and every kind has its own printable name, and nothing else borrows one. */
static void test_every_name(void) {
    static const char *const status[] = {
        "ok",        "invalid",           "not found",        "exists",     "out of memory",
        "io error",  "unsupported",       "version mismatch", "bad format", "full",
        "read only", "contract violated", "console missing"};
    constexpr int statuses = (int)(sizeof(status) / sizeof(status[0]));
    for (int i = 0; i < statuses; i++) {
        CHECK_STR(motech_status_name(-i), status[i]);
    }
    CHECK_STR(motech_status_name(-statuses), "unknown");
    CHECK_STR(motech_status_name(1), "unknown");
    CHECK_STR(motech_status_name(INT_MIN), "unknown");
    CHECK_STR(motech_status_name(INT_MAX), "unknown");

    static const char *const kinds[] = {"unknown",   "pack",    "renderer", "ui",
                                        "input",     "audio",   "net",      "physics",
                                        "animation", "gamemod", "gpu"};
    static_assert(sizeof(kinds) / sizeof(kinds[0]) == MOTECH_PLUGIN_KIND_COUNT);
    for (uint32_t k = 0; k < MOTECH_PLUGIN_KIND_COUNT; k++) {
        CHECK_STR(motech_plugin_kind_name(k), kinds[k]);
    }
    CHECK_STR(motech_plugin_kind_name(MOTECH_PLUGIN_KIND_COUNT), "unknown");
    CHECK_STR(motech_plugin_kind_name(UINT32_MAX), "unknown");
}

/* The last tick of the clock range, at the slowest and at odd rates. */
static void test_end_of_clock(void) {
    static const struct {
        uint64_t hz;
        uint64_t last_tick;
    } ends[] = {{1, 18446744073ull}, {37, 682529530727ull}, {984, 18151596168530ull}};
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
        const MoTechTickRate rate = {ends[i].hz, MOTECH_NS_PER_SECOND};
        const uint64_t last = motech_tick_rate_tick_at(rate, UINT64_MAX);
        CHECK_EQ(last, ends[i].last_tick);
        const uint64_t start = motech_tick_rate_time_ns(rate, last);
        CHECK(start < UINT64_MAX);
        CHECK_EQ(motech_tick_rate_tick_at(rate, start), last);
        CHECK_EQ(motech_tick_rate_time_ns(rate, last + 1), UINT64_MAX);
    }
}

static MoTechPluginInfo info(uint32_t kind, uint32_t abi, const char *name, const void *api) {
    MoTechPluginInfo i = {.table = {(uint32_t)sizeof(MoTechPluginInfo), abi},
                          .kind = kind,
                          .api_size = sizeof(int),
                          .name = name,
                          .api = api};
    return i;
}

static void test_table_check(void) {
    MoTechTableHeader table = {32, MOTECH_ABI_VERSION};
    CHECK_EQ(motech_table_check(&table, 32), MOTECH_OK);
    CHECK_EQ(motech_table_check(&table, 16), MOTECH_OK);
    CHECK_EQ(motech_table_check(&table, 33), MOTECH_ERR_CONTRACT);
    CHECK_EQ(motech_table_check(nullptr, 8), MOTECH_ERR_INVALID);
    table.abi_version = MOTECH_ABI_VERSION + 1;
    CHECK_EQ(motech_table_check(&table, 8), MOTECH_ERR_VERSION);
    table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16;
    CHECK_EQ(motech_table_check(&table, 8), MOTECH_ERR_VERSION);
}

static void test_rate_range(void) {
    uint64_t ns = MOTECH_NS_PER_SECOND;
    CHECK(motech_tick_rate_valid((MoTechTickRate){60000, 1001 * ns}));
    CHECK(motech_tick_rate_valid((MoTechTickRate){1, ns}));
    CHECK(motech_tick_rate_valid((MoTechTickRate){1000, ns}));
    CHECK(!motech_tick_rate_valid((MoTechTickRate){0, ns}));
    CHECK(!motech_tick_rate_valid((MoTechTickRate){60, 0}));
    CHECK(!motech_tick_rate_valid((MoTechTickRate){1001, ns}));
    CHECK(!motech_tick_rate_valid((MoTechTickRate){1, ns + 1}));
    CHECK(!motech_tick_rate_valid((MoTechTickRate){MOTECH_TICK_RATE_MAX_TICKS + 1, 10000 * ns}));
    CHECK(!motech_tick_rate_valid((MoTechTickRate){60, MOTECH_TICK_RATE_MAX_PERIOD_NS + 1}));
    CHECK(motech_tick_rate_equal((MoTechTickRate){60, ns}, (MoTechTickRate){120, 2 * ns}));
    CHECK(!motech_tick_rate_equal((MoTechTickRate){60, ns}, (MoTechTickRate){60000, 1001 * ns}));
    CHECK(!motech_tick_rate_equal((MoTechTickRate){0, ns}, (MoTechTickRate){0, ns}));
}

/* A tick start rounds up, a lookup rounds down, and the two agree at every boundary. */
static void check_boundaries(MoTechTickRate rate) {
    static const uint64_t ticks[] = {1, 2, 3, 59, 60000, 60001, 1000000007ull};
    CHECK_EQ(motech_tick_rate_time_ns(rate, 0), 0u);
    CHECK_EQ(motech_tick_rate_tick_at(rate, 0), 0u);
    for (size_t i = 0; i < sizeof(ticks) / sizeof(ticks[0]); i++) {
        uint64_t start = motech_tick_rate_time_ns(rate, ticks[i]);
        CHECK_EQ(motech_tick_rate_tick_at(rate, start), ticks[i]);
        CHECK_EQ(motech_tick_rate_tick_at(rate, start - 1), ticks[i] - 1);
    }
}

static void test_rate_math(void) {
    uint64_t ns = MOTECH_NS_PER_SECOND;
    MoTechTickRate broadcast = {60000, 1001 * ns};
    CHECK_EQ(motech_tick_rate_time_ns(broadcast, 60000), 1001 * ns);
    CHECK_EQ(motech_tick_rate_time_ns(broadcast, 1), 16683334u);
    check_boundaries(broadcast);
    MoTechTickRate fifty = {50, ns};
    CHECK_EQ(motech_tick_rate_time_ns(fifty, 50), ns);
    check_boundaries(fifty);
    check_boundaries((MoTechTickRate){1000, ns});
    check_boundaries((MoTechTickRate){999999, 9999999999999ull});
    CHECK_NEAR(motech_tick_rate_hz(broadcast), 60000.0 / 1001.0, 1e-12);
}

static void test_registry(void) {
    static const int api_token = 1;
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
        CHECK_EQ(found->api_size, (uint32_t)sizeof(int));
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
    bad = info(MOTECH_PLUGIN_PACK, MOTECH_ABI_VERSION, "x", &api_token);
    bad.api_size = 0;
    CHECK_EQ(motech_plugin_register(reg, &bad), MOTECH_ERR_INVALID);
    bad.api_size = sizeof(int);
    bad.table.struct_size = sizeof(MoTechTableHeader);
    CHECK_EQ(motech_plugin_register(reg, &bad), MOTECH_ERR_CONTRACT);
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
}

static void test_version_gate(void) {
    static const int api_token = 1;
    MoTechPluginRegistry *reg = motech_plugin_registry_create();
    MoTechPluginInfo newer = info(MOTECH_PLUGIN_UI, MOTECH_ABI_VERSION + 1, "newer", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &newer), MOTECH_ERR_VERSION);
    MoTechPluginInfo major =
        info(MOTECH_PLUGIN_UI, (MOTECH_ABI_MAJOR + 1) << 16, "major", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &major), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_plugin_count(reg), 0u);
    motech_plugin_registry_destroy(reg);
}

/* The odd rates a title may pick: each tick starts at a boundary and a second holds them all. */
static void test_dynamic_rates(void) {
    uint64_t ns = MOTECH_NS_PER_SECOND;
    static const uint64_t rates[] = {37, 984};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        MoTechTickRate rate = {rates[i], ns};
        CHECK(motech_tick_rate_valid(rate));
        CHECK(motech_tick_rate_equal(rate, (MoTechTickRate){rates[i] * 7, 7 * ns}));
        check_boundaries(rate);
        CHECK_EQ(motech_tick_rate_time_ns(rate, rates[i]), ns);
        CHECK_EQ(motech_tick_rate_tick_at(rate, ns), rates[i]);
        CHECK_NEAR(motech_tick_rate_hz(rate), (double)rates[i], 1e-12);
        CHECK_EQ(motech_tick_rate_time_ns(rate, UINT64_MAX), UINT64_MAX);
    }
}

/* The stored copy never claims members that the registry did not copy. */
static void test_name_and_prefix(void) {
    static const int api_token = 1;
    MoTechPluginRegistry *reg = motech_plugin_registry_create();
    MoTechPluginInfo p = info(MOTECH_PLUGIN_NET, MOTECH_ABI_VERSION, "", &api_token);
    CHECK_EQ(motech_plugin_register(reg, &p), MOTECH_ERR_INVALID);
    char longest[49];
    memset(longest, 'n', sizeof(longest));
    longest[48] = 0;
    p.name = longest;
    CHECK_EQ(motech_plugin_register(reg, &p), MOTECH_ERR_INVALID);
    longest[47] = 0;
    p.table.struct_size = (uint32_t)sizeof(MoTechPluginInfo) + 64;
    CHECK_EQ(motech_plugin_register(reg, &p), MOTECH_OK);
    const MoTechPluginInfo *found = motech_plugin_find(reg, MOTECH_PLUGIN_NET);
    CHECK(found != nullptr);
    if (found) {
        CHECK_STR(found->name, longest);
        CHECK_EQ(found->table.struct_size, (uint32_t)sizeof(MoTechPluginInfo));
    }
    motech_plugin_registry_destroy(reg);
}

static void test_null_registry(void) {
    CHECK(motech_plugin_find(nullptr, MOTECH_PLUGIN_NET) == nullptr);
    CHECK_EQ(motech_plugin_count(nullptr), 0u);
    CHECK_EQ(motech_plugin_unregister(nullptr, MOTECH_PLUGIN_NET), MOTECH_ERR_INVALID);
    motech_plugin_registry_destroy(nullptr);
    MoTechPluginRegistry *reg = motech_plugin_registry_create();
    CHECK_EQ(motech_plugin_unregister(reg, MOTECH_PLUGIN_KIND_COUNT), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_plugin_unregister(reg, UINT32_MAX), MOTECH_ERR_INVALID);
    CHECK(motech_plugin_find(reg, UINT32_MAX) == nullptr);
    motech_plugin_registry_destroy(reg);
}

int main(void) {
    test_begin();
    test_every_name();
    test_end_of_clock();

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
    CHECK_EQ(MOTECH_ABI_VERSION, (1u << 16) + 1u);              /* 1.1 adds the motion sensors */
    CHECK(motech_abi_compatible(MOTECH_ABI_VERSION, 1u << 16)); /* a plugin of 1.0 still runs */
    CHECK_EQ(MOTECH_ABI_VERSION_MAJOR(MOTECH_ABI_VERSION), MOTECH_ABI_MAJOR);
    CHECK_EQ(MOTECH_ABI_VERSION_MINOR(MOTECH_ABI_VERSION), MOTECH_ABI_MINOR);

    test_table_check();
    test_rate_range();
    test_rate_math();
    test_registry();
    test_version_gate();
    test_dynamic_rates();
    test_name_and_prefix();
    test_null_registry();
    return test_finish();
}
