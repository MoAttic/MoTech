#include <float.h>

#include "check.h"
#include "motech/cvar.h"

static void count_visit(void *user, const MoTechCvar *cv) {
    (void)cv;
    (*(int *)user)++;
}

constexpr size_t ORDER_CAP = 32;

static void order_visit(void *user, const MoTechCvar *cv) {
    test_append((char *)user, ORDER_CAP, cv->name);
}

typedef struct Limit {
    int max;
    int calls;
} Limit;

static bool under_limit(void *user, const char *value) {
    Limit *lim = (Limit *)user;
    lim->calls++;
    char *end = nullptr;
    int64_t n = strtoll(value, &end, 10);
    return end != value && *end == '\0' && n <= lim->max;
}

static bool refuse_all(void *user, [[maybe_unused]] const char *value) {
    (void)user;
    return false;
}

typedef struct Watch {
    int calls;
    char last_old[16];
    char last_new[16];
    char last_name[16];
    MoTechCvarRegistry *reg;
    const char *chain;     /* a cvar to set from inside the callback */
    const char *unobserve; /* an observer to drop from inside the callback */
} Watch;

static void on_change(void *user, const MoTechCvar *cv, const char *old_value) {
    Watch *w = (Watch *)user;
    w->calls++;
    test_format(w->last_old, sizeof(w->last_old), "%s", old_value);
    test_format(w->last_new, sizeof(w->last_new), "%s", cv->string);
    test_format(w->last_name, sizeof(w->last_name), "%s", cv->name);
    if (w->chain != nullptr) {
        const char *name = w->chain;
        w->chain = nullptr;
        CHECK_EQ(motech_cvar_set(w->reg, name, "chained"), MOTECH_OK);
    }
    if (w->unobserve != nullptr) {
        CHECK_EQ(motech_cvar_unobserve(w->reg, w->unobserve, on_change, w), MOTECH_OK);
        w->unobserve = nullptr;
    }
}

static void test_observers(void) {
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    motech_cvar_register(reg, "r_mode", "1", 0);
    motech_cvar_register(reg, "r_other", "a", 0);
    motech_cvar_register(reg, "r_ro", "7", MOTECH_CVAR_READONLY);
    Watch one = {.reg = reg};
    Watch all = {.reg = reg};

    CHECK_EQ(motech_cvar_observe(nullptr, "r_mode", on_change, &one), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_observe(reg, "r_mode", nullptr, &one), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_observe(reg, "r_unknown", on_change, &one), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_observe(reg, "R_MODE", on_change, &one), MOTECH_OK);
    CHECK_EQ(motech_cvar_observe(reg, "r_mode", on_change, &one), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_cvar_observe(reg, nullptr, on_change, &all), MOTECH_OK);

    /* a set calls the named observer and the global one, with the old and the new value */
    CHECK_EQ(motech_cvar_set(reg, "r_mode", "2"), MOTECH_OK);
    CHECK_EQ(one.calls, 1);
    CHECK_EQ(all.calls, 1);
    CHECK_STR(one.last_old, "1");
    CHECK_STR(one.last_new, "2");
    CHECK_STR(one.last_name, "r_mode");

    /* the same value, a refused read only set and a refused value notify nobody */
    CHECK_EQ(motech_cvar_set(reg, "r_mode", "2"), MOTECH_OK);
    CHECK_EQ(motech_cvar_set(reg, "r_ro", "8"), MOTECH_ERR_READONLY);
    CHECK_EQ(one.calls, 1);
    CHECK_EQ(all.calls, 1);

    /* forced set and reset notify too, and only the global observer sees another cvar */
    CHECK_EQ(motech_cvar_set_force(reg, "r_ro", "9"), MOTECH_OK);
    CHECK_EQ(all.calls, 2);
    CHECK_EQ(one.calls, 1);
    CHECK_EQ(motech_cvar_reset(reg, "r_mode"), MOTECH_OK);
    CHECK_EQ(one.calls, 2);
    CHECK_STR(one.last_old, "2");
    CHECK_STR(one.last_new, "1");

    /* a callback may set another cvar, which notifies the global observer in turn */
    one.chain = "r_other";
    int before = all.calls;
    CHECK_EQ(motech_cvar_set(reg, "r_mode", "3"), MOTECH_OK);
    CHECK_EQ(all.calls, before + 2);
    CHECK_STR(motech_cvar_find(reg, "r_other")->string, "chained");

    /* removal inside a callback is safe and takes effect at once */
    all.unobserve = nullptr;
    one.unobserve = "r_mode";
    CHECK_EQ(motech_cvar_set(reg, "r_mode", "4"), MOTECH_OK);
    int one_calls = one.calls;
    CHECK_EQ(motech_cvar_set(reg, "r_mode", "5"), MOTECH_OK);
    CHECK_EQ(one.calls, one_calls);
    CHECK_EQ(motech_cvar_unobserve(reg, "r_mode", on_change, &one), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_unobserve(reg, nullptr, on_change, &all), MOTECH_OK);
    int all_calls = all.calls;
    CHECK_EQ(motech_cvar_set(reg, "r_mode", "6"), MOTECH_OK);
    CHECK_EQ(all.calls, all_calls);
    CHECK_EQ(motech_cvar_unobserve(nullptr, nullptr, on_change, &all), MOTECH_ERR_INVALID);
    motech_cvar_registry_destroy(reg);
}

static void test_validator(void) {
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    const MoTechCvar *cv = motech_cvar_register(reg, "r_limit", "5", 0);
    CHECK(cv != nullptr);
    if (!cv) {
        return;
    }
    Limit lim = {10, 0};
    CHECK_EQ(motech_cvar_set_validator(reg, "r_limit", under_limit, &lim), MOTECH_OK);
    CHECK_EQ(lim.calls, 1); /* the current value was checked */

    CHECK_EQ(motech_cvar_set(reg, "r_limit", "8"), MOTECH_OK);
    CHECK_STR(cv->string, "8");
    CHECK_EQ(cv->integer, 8);
    CHECK_EQ(cv->modified, 1);
    motech_cvar_clear_modified(reg, "r_limit");

    /* a refused value leaves the cvar unchanged */
    CHECK_EQ(motech_cvar_set(reg, "r_limit", "99"), MOTECH_ERR_INVALID);
    CHECK_STR(cv->string, "8");
    CHECK_EQ(cv->integer, 8);
    CHECK_EQ(cv->modified, 0);
    CHECK_EQ(motech_cvar_set_force(reg, "r_limit", "99"), MOTECH_ERR_INVALID);
    CHECK_STR(cv->string, "8");

    /* a validator that refuses the current value is not installed */
    CHECK_EQ(motech_cvar_set_validator(reg, "r_limit", refuse_all, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_cvar_set(reg, "r_limit", "9"), MOTECH_OK);
    CHECK_STR(cv->string, "9");

    /* a default that the validator refuses is not restored */
    motech_cvar_register(reg, "r_limit", "50", 0);
    CHECK_EQ(motech_cvar_reset(reg, "r_limit"), MOTECH_ERR_INVALID);
    CHECK_STR(cv->string, "9");
    motech_cvar_register(reg, "r_limit", "5", 0);
    CHECK_EQ(motech_cvar_reset(reg, "r_limit"), MOTECH_OK);
    CHECK_STR(cv->string, "5");

    /* read only is reported before the validator runs */
    motech_cvar_register(reg, "r_limit", "5", MOTECH_CVAR_READONLY);
    int calls = lim.calls;
    CHECK_EQ(motech_cvar_set(reg, "r_limit", "99"), MOTECH_ERR_READONLY);
    CHECK_EQ(lim.calls, calls);

    /* a null function removes the validator */
    CHECK_EQ(motech_cvar_set_validator(reg, "r_limit", nullptr, nullptr), MOTECH_OK);
    CHECK_EQ(motech_cvar_set_force(reg, "r_limit", "99"), MOTECH_OK);
    CHECK_STR(cv->string, "99");

    CHECK_EQ(motech_cvar_set_validator(reg, "missing", under_limit, &lim), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_set_validator(nullptr, "r_limit", under_limit, &lim), MOTECH_ERR_INVALID);
    motech_cvar_registry_destroy(reg);
}

/* The float of a cvar is finite for any text. */
static void test_numbers_stay_finite(void) {
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    const MoTechCvar *cv = motech_cvar_register(reg, "r_value", "nan", 0);
    CHECK(cv != nullptr);
    if (!cv) {
        return;
    }
    CHECK_EQ(cv->value, 0.0f);
    static const struct {
        const char *text;
        float value;
        int32_t integer;
    } cases[] = {{"inf", FLT_MAX, 0},   {"-infinity", -FLT_MAX, 0},
                 {"1e999", FLT_MAX, 1}, {"-1e999", -FLT_MAX, -1},
                 {"-nan(1)", 0.0f, 0},  {"-99999999999999999999", -1e20f, INT32_MIN},
                 {"984", 984.0f, 984},  {"37", 37.0f, 37},
                 {"", 0.0f, 0}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK_EQ(motech_cvar_set(reg, "r_value", cases[i].text), MOTECH_OK);
        CHECK_EQ(cv->value, cases[i].value);
        CHECK_EQ(cv->integer, cases[i].integer);
    }
    motech_cvar_registry_destroy(reg);
}

/* Integers clamp to 32 bits and floats stay finite for extreme and malformed numbers. */
static void test_extreme_numbers(void) {
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    const MoTechCvar *cv = motech_cvar_register(reg, "r_edge", "9223372036854775807", 0);
    CHECK(cv != nullptr);
    if (!cv) {
        return;
    }
    CHECK_EQ(cv->integer, INT32_MAX);
    static const struct {
        const char *text;
        int32_t integer;
    } cases[] = {{"-9223372036854775808", INT32_MIN},
                 {"18446744073709551616", INT32_MAX},
                 {"2147483648", INT32_MAX},
                 {"-2147483649", INT32_MIN},
                 {"  12abc", 12},
                 {"0x7fffffffffffffff", 0},
                 {"+-1", 0},
                 {"NaN", 0},
                 {"Inf", 0}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK_EQ(motech_cvar_set(reg, "r_edge", cases[i].text), MOTECH_OK);
        CHECK_EQ(cv->integer, cases[i].integer);
        CHECK(cv->value >= -FLT_MAX && cv->value <= FLT_MAX);
    }
    motech_cvar_registry_destroy(reg);
}

/* Sets the same cvar once more from inside its own notification. */
static void set_again(void *user, const MoTechCvar *cv, const char *old_value) {
    Watch *w = (Watch *)user;
    w->calls++;
    if (w->chain != nullptr) {
        const char *next = w->chain;
        w->chain = nullptr;
        CHECK_EQ(motech_cvar_set(w->reg, cv->name, next), MOTECH_OK);
        CHECK_STR(old_value, "37"); /* the outer old value outlives the inner change */
    }
}

/* Values that alias the registry's own strings, and a change from inside its own change. */
static void test_aliases_and_reentry(void) {
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    const MoTechCvar *cv = motech_cvar_register(reg, "r_rate", "37", 0);
    CHECK(cv != nullptr);
    if (!cv) {
        return;
    }
    Watch watch = {.reg = reg, .chain = "0x1p200"};
    CHECK_EQ(motech_cvar_observe(reg, "r_rate", set_again, &watch), MOTECH_OK);
    CHECK_EQ(motech_cvar_set(reg, "r_rate", "984"), MOTECH_OK);
    CHECK_EQ(watch.calls, 2);
    CHECK_STR(cv->string, "0x1p200");
    CHECK_EQ(cv->value, FLT_MAX);

    CHECK_EQ(motech_cvar_set(reg, "r_rate", cv->string), MOTECH_OK);
    CHECK_EQ(watch.calls, 2);
    CHECK_EQ(motech_cvar_set(reg, "r_rate", cv->reset), MOTECH_OK);
    CHECK_STR(cv->string, "37");
    CHECK(motech_cvar_register(reg, "r_rate", cv->reset, 0) == cv);
    CHECK_STR(cv->reset, "37");
    CHECK(motech_cvar_register(reg, "r_rate", cv->string, 0) == cv);
    CHECK_STR(cv->reset, "37");
    motech_cvar_registry_destroy(reg);
}

/* What a deferral was asked and what it answers. */
typedef struct Deferral {
    int answer;
    int calls;
    char value[16];
} Deferral;

static int defer_change(void *user, const char *name, const char *value) {
    Deferral *d = (Deferral *)user;
    CHECK_STR(name, "g_sim");
    d->calls++;
    test_format(d->value, sizeof(d->value), "%s", value);
    return d->answer;
}

/* A simulation cvar changes only when the deferral says now. */
static void test_deferral(void) {
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    const MoTechCvar *sim = motech_cvar_register(reg, "g_sim", "1", MOTECH_CVAR_SIMULATION);
    const MoTechCvar *plain = motech_cvar_register(reg, "r_plain", "1", 0);
    CHECK(sim != nullptr && plain != nullptr);
    if (!sim || !plain) {
        motech_cvar_registry_destroy(reg);
        return;
    }
    Deferral d = {.answer = MOTECH_OK};
    motech_cvar_set_deferral(nullptr, defer_change, &d);
    motech_cvar_set_deferral(reg, defer_change, &d);
    CHECK_EQ(motech_cvar_set(reg, "G_SIM", "37"), MOTECH_OK);
    CHECK_STR(d.value, "37");
    CHECK_STR(sim->string, "1");
    CHECK_EQ(sim->modified, 0);
    d.answer = MOTECH_ERR_FULL;
    CHECK_EQ(motech_cvar_set_force(reg, "g_sim", "984"), MOTECH_ERR_FULL);
    CHECK_STR(sim->string, "1");
    d.answer = 1;
    CHECK_EQ(motech_cvar_set(reg, "g_sim", "984"), MOTECH_OK);
    CHECK_STR(sim->string, "984");
    CHECK_EQ(motech_cvar_reset(reg, "g_sim"), MOTECH_OK);
    CHECK_STR(sim->string, "1");
    CHECK_EQ(d.calls, 4);
    CHECK_EQ(motech_cvar_set(reg, "r_plain", "2"), MOTECH_OK);
    CHECK_EQ(motech_cvar_set_validator(reg, "g_sim", refuse_all, nullptr), MOTECH_ERR_INVALID);
    Limit lim = {10, 0};
    CHECK_EQ(motech_cvar_set_validator(reg, "g_sim", under_limit, &lim), MOTECH_OK);
    CHECK_EQ(motech_cvar_set(reg, "g_sim", "11"), MOTECH_ERR_INVALID);
    CHECK_EQ(d.calls, 4); /* neither a plain cvar nor a refused value is asked about */
    motech_cvar_set_deferral(reg, nullptr, nullptr);
    CHECK_EQ(motech_cvar_set(reg, "g_sim", "9"), MOTECH_OK);
    CHECK_STR(sim->string, "9");
    motech_cvar_registry_destroy(reg);
}

/* A null registry is safe in every call, and tiny and signed numbers keep their value. */
static void test_null_and_tiny(void) {
    CHECK_EQ(motech_cvar_set(nullptr, "a", "1"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_set_force(nullptr, "a", "1"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_reset(nullptr, "a"), MOTECH_ERR_NOT_FOUND);
    CHECK(motech_cvar_find(nullptr, "a") == nullptr);
    CHECK_EQ(motech_cvar_count(nullptr), 0u);
    int visited = 0;
    motech_cvar_each(nullptr, count_visit, &visited);
    motech_cvar_clear_modified(nullptr, "a");
    motech_cvar_registry_destroy(nullptr);
    CHECK(!motech_cvar_name_valid("caf\xc3\xa9"));

    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    const MoTechCvar *cv = motech_cvar_register(reg, "r_z", "-0", 0);
    CHECK(cv != nullptr);
    motech_cvar_each(reg, nullptr, nullptr);
    CHECK_EQ(visited, 0);
    if (cv) {
        CHECK(cv->value == 0.0f && signbit(cv->value));
        CHECK_EQ(cv->integer, 0);
        CHECK_EQ(motech_cvar_set(reg, "r_z", "1e-45"), MOTECH_OK);
        CHECK(cv->value >= 0.0f && cv->value < FLT_MIN);
    }
    motech_cvar_registry_destroy(reg);
}

static void tally(void *user, const MoTechCvar *cv, const char *old_value) {
    (void)cv;
    (void)old_value;
    (*(int *)user)++;
}

/* An observer that removes a later one and adds a new one, once. */
typedef struct Swap {
    MoTechCvarRegistry *reg;
    int *victim;
    int *added;
} Swap;

static void swap_observers(void *user, const MoTechCvar *cv, const char *old_value) {
    Swap *s = (Swap *)user;
    (void)old_value;
    if (s->victim) {
        CHECK_EQ(motech_cvar_unobserve(s->reg, cv->name, tally, s->victim), MOTECH_OK);
        CHECK_EQ(motech_cvar_observe(s->reg, cv->name, tally, s->added), MOTECH_OK);
        s->victim = nullptr;
    }
}

/* A later observer removed by an earlier one stays silent, and a new one waits its turn. */
static void test_many_observers(void) {
    enum { MANY = 37 };
    int calls[MANY] = {0};
    int added = 0;
    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    motech_cvar_register(reg, "r_many", "0", 0);
    Swap swap = {reg, &calls[MANY - 1], &added};
    CHECK_EQ(motech_cvar_observe(reg, "r_many", swap_observers, &swap), MOTECH_OK);
    for (int i = 0; i < MANY; i++) {
        CHECK_EQ(motech_cvar_observe(reg, "r_many", tally, &calls[i]), MOTECH_OK);
    }
    CHECK_EQ(motech_cvar_set(reg, "r_many", "1"), MOTECH_OK);
    CHECK_EQ(added, 0);
    CHECK_EQ(calls[MANY - 1], 0);
    CHECK_EQ(motech_cvar_set(reg, "r_many", "2"), MOTECH_OK);
    CHECK_EQ(added, 1);
    CHECK_EQ(calls[MANY - 1], 0);
    for (int i = 0; i < MANY - 1; i++) {
        CHECK_EQ(calls[i], 2);
    }
    motech_cvar_registry_destroy(reg);
}

int main(void) {
    test_begin();
    test_deferral();
    test_null_and_tiny();
    test_many_observers();
    test_aliases_and_reentry();
    test_extreme_numbers();
    test_validator();
    test_numbers_stay_finite();
    CHECK(motech_cvar_name_valid("r_mode"));
    CHECK(motech_cvar_name_valid("net.rate9"));
    CHECK(!motech_cvar_name_valid(""));
    CHECK(!motech_cvar_name_valid(nullptr));
    CHECK(!motech_cvar_name_valid("bad name"));
    CHECK(!motech_cvar_name_valid("semi;colon"));

    MoTechCvarRegistry *reg = motech_cvar_registry_create();
    CHECK(reg != nullptr);
    CHECK_EQ(motech_cvar_count(reg), 0u);

    const MoTechCvar *a = motech_cvar_register(reg, "alpha", "12", MOTECH_CVAR_ARCHIVE);
    CHECK(a != nullptr);
    if (!a) {
        return 1;
    }
    CHECK_STR(a->name, "alpha");
    CHECK_STR(a->string, "12");
    CHECK_STR(a->reset, "12");
    CHECK_EQ(a->integer, 12);
    CHECK_NEAR(a->value, 12.0, 1e-6);
    CHECK_EQ(a->flags, (uint32_t)MOTECH_CVAR_ARCHIVE);
    CHECK_EQ(a->modified, 0);

    /* numbers */
    motech_cvar_register(reg, "ratio", "0.25", 0);
    CHECK_NEAR(motech_cvar_find(reg, "ratio")->value, 0.25, 1e-6);
    CHECK_EQ(motech_cvar_find(reg, "ratio")->integer, 0);
    motech_cvar_register(reg, "text", "hello", 0);
    CHECK_EQ(motech_cvar_find(reg, "text")->integer, 0);
    motech_cvar_register(reg, "neg", "-7", 0);
    CHECK_EQ(motech_cvar_find(reg, "neg")->integer, -7);
    motech_cvar_register(reg, "huge", "99999999999999", 0);
    CHECK_EQ(motech_cvar_find(reg, "huge")->integer, INT32_MAX);

    /* set keeps the pointer stable and tracks modification */
    CHECK_EQ(motech_cvar_set(reg, "alpha", "20"), MOTECH_OK);
    CHECK(motech_cvar_find(reg, "alpha") == a);
    CHECK_STR(a->string, "20");
    CHECK_EQ(a->integer, 20);
    CHECK_EQ(a->modified, 1);
    CHECK_STR(a->reset, "12");
    motech_cvar_clear_modified(reg, "alpha");
    CHECK_EQ(a->modified, 0);
    CHECK_EQ(motech_cvar_set(reg, "alpha", "20"), MOTECH_OK);
    CHECK_EQ(a->modified, 0); /* same value is not a change */

    /* names ignore case */
    CHECK(motech_cvar_find(reg, "ALPHA") == a);
    CHECK_EQ(motech_cvar_set(reg, "AlPhA", "21"), MOTECH_OK);
    CHECK_EQ(a->integer, 21);

    /* reset */
    CHECK_EQ(motech_cvar_reset(reg, "alpha"), MOTECH_OK);
    CHECK_STR(a->string, "12");

    /* re register keeps value, merges flags, updates default */
    motech_cvar_set(reg, "alpha", "30");
    const MoTechCvar *again = motech_cvar_register(reg, "alpha", "5", MOTECH_CVAR_READONLY);
    CHECK(again == a);
    CHECK_STR(a->string, "30");
    CHECK_STR(a->reset, "5");
    CHECK_EQ(a->flags, (uint32_t)(MOTECH_CVAR_ARCHIVE | MOTECH_CVAR_READONLY));
    CHECK_EQ(motech_cvar_count(reg), 5u);

    /* read only refuses set and reset but not force */
    CHECK_EQ(motech_cvar_set(reg, "alpha", "1"), MOTECH_ERR_READONLY);
    CHECK_EQ(motech_cvar_reset(reg, "alpha"), MOTECH_ERR_READONLY);
    CHECK_STR(a->string, "30");
    CHECK_EQ(motech_cvar_set_force(reg, "alpha", "1"), MOTECH_OK);
    CHECK_STR(a->string, "1");

    /* errors */
    CHECK_EQ(motech_cvar_set(reg, "missing", "1"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_reset(reg, "missing"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_cvar_set(reg, "ratio", nullptr), MOTECH_ERR_INVALID);
    CHECK(motech_cvar_find(reg, "missing") == nullptr);
    CHECK(motech_cvar_find(reg, nullptr) == nullptr);
    CHECK(motech_cvar_register(reg, "bad name", "1", 0) == nullptr);
    CHECK(motech_cvar_register(reg, "ok", nullptr, 0) == nullptr);
    CHECK(motech_cvar_register(nullptr, "ok", "1", 0) == nullptr);

    /* pointers survive growth */
    for (int i = 0; i < 100; i++) {
        char n[16];
        test_format(n, sizeof(n), "grow%d", i);
        motech_cvar_register(reg, n, "0", 0);
    }
    CHECK(motech_cvar_find(reg, "alpha") == a);
    CHECK_STR(a->string, "1");
    CHECK_EQ(motech_cvar_count(reg), 105u);

    int visited = 0;
    motech_cvar_each(reg, count_visit, &visited);
    CHECK_EQ(visited, 105);
    motech_cvar_registry_destroy(reg);

    /* iteration follows registration order */
    reg = motech_cvar_registry_create();
    char order[ORDER_CAP] = "";
    motech_cvar_register(reg, "c", "0", 0);
    motech_cvar_register(reg, "a", "0", 0);
    motech_cvar_register(reg, "b", "0", 0);
    motech_cvar_each(reg, order_visit, order);
    CHECK_STR(order, "cab");
    motech_cvar_registry_destroy(reg);

    test_observers();

    return test_finish();
}
