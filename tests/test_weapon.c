#include "motech/weapon.h"

#include <math.h>

#include "check.h"

/* A title with three pools and two mod packs. Together they hold a weapon without ammo, a thrown
 * one without ammo, one on a pool of the title and a pool of a mod with a fallback. */

static const MoTechAmmoPool TITLE_POOLS[] = {
    {.id = "light", .capacity = 50, .pickup = 50},
    {.id = "heavy", .capacity = 5, .pickup = 5},
    {.id = "solo", .kind = MOTECH_AMMO_POOL_POWER_PICKUP, .capacity = 1, .pickup = 1}};
static const MoTechWeapon TITLE_WEAPONS[] = {{.id = "pistol",
                                              .ammo_pool = "light",
                                              .archetype = MOTECH_WEAPON_HITSCAN,
                                              .ammo_cost = 1,
                                              .interval_us = 250000,
                                              .count = 1,
                                              .damage = 10.0f,
                                              .range = 100.0f},
                                             {.id = "launcher",
                                              .ammo_pool = "heavy",
                                              .archetype = MOTECH_WEAPON_PROJECTILE,
                                              .ammo_cost = 1,
                                              .interval_us = 900000,
                                              .count = 1,
                                              .damage = 60.0f,
                                              .range = 200.0f,
                                              .radius = 3.0f,
                                              .speed = 40.0f}};

/* The index of each weapon of the first mod. */
enum { BLADE, DISC, QUIET_PISTOL, STAFF, CANNON, MOD_WEAPONS };

static const MoTechAmmoPool MOD_POOLS[] = {{.id = "relics:star",
                                            .fallback_pool = "heavy",
                                            .capacity = 3,
                                            .pickup = 1,
                                            .fallback_units = 2}};
static const MoTechWeapon MOD_WEAPON_TABLE[MOD_WEAPONS] = {
    [BLADE] = {.id = "relics:blade",
               .ammo_pool = MOTECH_AMMO_NONE,
               .slot_group = "melee",
               .archetype = MOTECH_WEAPON_MELEE_SWING,
               .interval_us = 400000,
               .damage = 25.0f,
               .range = 2.0f,
               .radius = 1.0f},
    [DISC] = {.id = "relics:disc",
              .ammo_pool = MOTECH_AMMO_NONE,
              .slot_group = "thrown",
              .archetype = MOTECH_WEAPON_BOOMERANG,
              .interval_us = 700000,
              .damage = 30.0f,
              .range = 25.0f,
              .radius = 0.5f,
              .speed = 30.0f},
    [QUIET_PISTOL] = {.id = "relics:quiet_pistol",
                      .ammo_pool = "light",
                      .archetype = MOTECH_WEAPON_HITSCAN,
                      .ammo_cost = 1,
                      .interval_us = 300000,
                      .count = 1,
                      .damage = 12.0f,
                      .range = 90.0f,
                      .spread = 0.01f},
    [STAFF] = {.id = "relics:staff",
               .ammo_pool = "relics:star",
               .archetype = MOTECH_WEAPON_BEAM,
               .ammo_cost = 1,
               .interval_us = 100000,
               .damage = 80.0f,
               .range = 120.0f,
               .radius = 0.5f},
    [CANNON] = {.id = "relics:cannon",
                .ammo_pool = "relics:star",
                .archetype = MOTECH_WEAPON_PROJECTILE,
                .ammo_cost = 3,
                .interval_us = 1500000,
                .count = 1,
                .damage = 100.0f,
                .range = 300.0f,
                .radius = 8.0f,
                .speed = 25.0f}};

/* The packs with room to change one entry at a time. */
typedef struct Bench {
    MoTechAmmoPool pools[2];
    MoTechWeapon weapons[MOD_WEAPONS];
    MoTechWeaponPack packs[2];
    MoTechWeaponRoster roster;
} Bench;

static void bench_open(Bench *b) {
    *b = (Bench){.pools = {MOD_POOLS[0]}};
    memcpy(b->weapons, MOD_WEAPON_TABLE, sizeof(b->weapons));
    b->packs[0] = (MoTechWeaponPack){MOTECH_WEAPON_SCHEMA, TITLE_POOLS, 3, TITLE_WEAPONS, 2};
    b->packs[1] = (MoTechWeaponPack){MOTECH_WEAPON_SCHEMA, b->pools, 1, b->weapons, MOD_WEAPONS};
    b->roster = (MoTechWeaponRoster){b->packs, 2};
}

static int check_roster(const Bench *b, MoTechWeaponRefusal *refusal) {
    return motech_weapon_roster_check(&b->roster, refusal);
}

/* The check refuses the bench with this status, fault and name in the mod pack. */
static bool refused(const Bench *b, int status, uint32_t fault, const char *id) {
    MoTechWeaponRefusal got = {0};
    return check_roster(b, &got) == status && got.fault == fault && got.pack == 1 &&
           got.id != nullptr && id != nullptr && strcmp(got.id, id) == 0;
}

static void test_good_roster(void) {
    Bench b;
    bench_open(&b);
    MoTechWeaponRefusal refusal = {.fault = MOTECH_WEAPON_FAULT_ID, .pack = 7, .id = "old"};
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK);
    CHECK_EQ(refusal.fault, (uint32_t)MOTECH_WEAPON_FAULT_NONE);
    CHECK_EQ(refusal.id[0], 0);
    CHECK(motech_weapon_find(&b.roster, "pistol") == &TITLE_WEAPONS[0]);
    CHECK(motech_weapon_find(&b.roster, "relics:staff") == &b.weapons[STAFF]);
    CHECK(motech_weapon_find(&b.roster, "staff") == nullptr);
    CHECK(motech_weapon_find(nullptr, "pistol") == nullptr);
    CHECK(motech_weapon_find(&b.roster, nullptr) == nullptr);
    CHECK(motech_ammo_pool_find(&b.roster, "relics:star") == &b.pools[0]);
    CHECK(motech_ammo_pool_find(&b.roster, MOTECH_AMMO_NONE) == nullptr);
    CHECK(motech_ammo_pool_find(nullptr, "light") == nullptr);
    CHECK_EQ(motech_weapon_roster_check(nullptr, &refusal), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_weapon_roster_check(&b.roster, nullptr), MOTECH_ERR_INVALID);
    const MoTechWeaponRoster empty = {b.packs, 0};
    CHECK_EQ(motech_weapon_roster_check(&empty, &refusal), MOTECH_ERR_INVALID);
}

/* A group is the name that the weapon gives, else its pool. */
static void test_slot_groups(void) {
    CHECK(strcmp(motech_weapon_slot_group(&MOD_WEAPON_TABLE[BLADE]), "melee") == 0);
    CHECK(strcmp(motech_weapon_slot_group(&MOD_WEAPON_TABLE[DISC]), "thrown") == 0);
    CHECK(strcmp(motech_weapon_slot_group(&MOD_WEAPON_TABLE[QUIET_PISTOL]), "light") == 0);
    CHECK(strcmp(motech_weapon_slot_group(&TITLE_WEAPONS[0]), "light") == 0);
    CHECK(strcmp(motech_weapon_slot_group(&MOD_WEAPON_TABLE[STAFF]), "relics:star") == 0);
    MoTechWeapon bare = MOD_WEAPON_TABLE[BLADE];
    bare.slot_group = nullptr;
    CHECK(strcmp(motech_weapon_slot_group(&bare), MOTECH_AMMO_NONE) == 0);
    CHECK(strcmp(motech_weapon_slot_group(nullptr), MOTECH_AMMO_NONE) == 0);
}

/* The four kinds of a weapon in a match that offers every pool, and in one without the mod pool. */
static void test_supply(void) {
    static const char *const EVERY[] = {"light", "heavy", "relics:star"};
    static const char *const PLAIN[] = {"light", "heavy"};
    const MoTechAmmoOffer every = {EVERY, 3};
    const MoTechAmmoOffer plain = {PLAIN, 2};
    Bench b;
    bench_open(&b);
    MoTechAmmoSupply got = {.pool = &b.pools[0], .units = 9};
    for (size_t i = BLADE; i <= DISC; i++) {
        CHECK_EQ(motech_weapon_supply(&b.roster, &plain, &b.weapons[i], &got), MOTECH_OK);
        CHECK(got.pool == nullptr);
        CHECK_EQ(got.units, 0u);
    }
    CHECK_EQ(motech_weapon_supply(&b.roster, &plain, &b.weapons[QUIET_PISTOL], &got), MOTECH_OK);
    CHECK(got.pool == &TITLE_POOLS[0]);
    CHECK_EQ(got.units, 1u);
    CHECK_EQ(motech_weapon_supply(&b.roster, &every, &b.weapons[CANNON], &got), MOTECH_OK);
    CHECK(got.pool == &b.pools[0]);
    CHECK_EQ(got.units, 3u);
    CHECK_EQ(motech_weapon_supply(&b.roster, &plain, &b.weapons[CANNON], &got), MOTECH_OK);
    CHECK(got.pool == &TITLE_POOLS[1]);
    CHECK_EQ(got.units, 6u);
}

/* A pool falls back over two steps. What cannot be fed is refused and writes nothing. */
static void test_supply_chain(void) {
    static const char *const HEAVY[] = {"heavy"};
    static const char *const LIGHT[] = {"light"};
    const MoTechAmmoOffer heavy = {HEAVY, 1};
    const MoTechAmmoOffer light = {LIGHT, 1};
    const MoTechAmmoOffer nothing = {nullptr, 0};
    Bench b;
    bench_open(&b);
    b.pools[1] = (MoTechAmmoPool){.id = "relics:dust",
                                  .fallback_pool = "relics:star",
                                  .kind = MOTECH_AMMO_POOL_POWER_PICKUP,
                                  .capacity = 9,
                                  .pickup = 9,
                                  .fallback_units = 5};
    b.packs[1].ammo_pool_count = 2;
    b.weapons[QUIET_PISTOL].ammo_pool = "relics:dust";
    MoTechWeaponRefusal refusal;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK);
    MoTechAmmoSupply got = {0};
    CHECK_EQ(motech_weapon_supply(&b.roster, &heavy, &b.weapons[QUIET_PISTOL], &got), MOTECH_OK);
    CHECK(got.pool == &TITLE_POOLS[1]);
    CHECK_EQ(got.units, 10u);
    const MoTechWeapon *cannon = &b.weapons[CANNON];
    CHECK_EQ(motech_weapon_supply(&b.roster, &light, cannon, &got), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(motech_weapon_supply(&b.roster, &nothing, cannon, &got), MOTECH_ERR_UNSUPPORTED);
    MoTechWeapon stray = *cannon;
    stray.ammo_pool = "missing";
    CHECK_EQ(motech_weapon_supply(&b.roster, &heavy, &stray, &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_weapon_supply(nullptr, &heavy, cannon, &got), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_weapon_supply(&b.roster, nullptr, cannon, &got), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_weapon_supply(&b.roster, &heavy, nullptr, &got), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_weapon_supply(&b.roster, &heavy, cannon, nullptr), MOTECH_ERR_INVALID);
    CHECK(got.pool == &TITLE_POOLS[1]);
    CHECK_EQ(got.units, 10u);
}

/* A new shared pool needs two weapons, from any pack. One weapon needs a power pickup. */
static void test_pool_users(void) {
    Bench b;
    bench_open(&b);
    b.weapons[CANNON].ammo_pool = "heavy";
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_FEW_USERS, "relics:star"));
    b.pools[0].kind = MOTECH_AMMO_POOL_POWER_PICKUP;
    MoTechWeaponRefusal refusal;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK);
    b.pools[0].kind = MOTECH_AMMO_POOL_SHARED;
    MoTechWeapon title[2] = {TITLE_WEAPONS[0], TITLE_WEAPONS[1]};
    title[1].ammo_pool = "relics:star";
    b.packs[0].weapons = title;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK); /* one user in each pack */
    b.weapons[STAFF].ammo_pool = "heavy";
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_FEW_USERS, "relics:star"));
    /* the title itself may hold a shared pool for one weapon or for none */
    b.roster.pack_count = 1;
    b.packs[0].weapons = TITLE_WEAPONS;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK);
}

static void test_bad_pools(void) {
    static const struct {
        MoTechAmmoPool pool;
        int status;
        uint32_t fault;
    } BAD[] = {
        {{"relics:star", nullptr, 2, 3, 1, 0}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_POOL},
        {{"relics:star", nullptr, 0, 0, 1, 0}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_POOL},
        {{"relics:star", nullptr, 0, 3, 0, 0}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_POOL},
        {{"relics:star", nullptr, 0, 1000001, 1, 0}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_POOL},
        {{"relics:star", nullptr, 0, 3, 1, 1}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_POOL},
        {{"relics:star", "heavy", 0, 3, 1, 0}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_POOL},
        {{"relics:star", "lost", 0, 3, 1, 1},
         MOTECH_ERR_NOT_FOUND,
         MOTECH_WEAPON_FAULT_UNKNOWN_FALLBACK},
        {{"relics:star", "relics:star", 0, 3, 1, 1},
         MOTECH_ERR_CONTRACT,
         MOTECH_WEAPON_FAULT_FALLBACK_CHAIN},
        {{"relics:star", "none", 0, 3, 1, 1},
         MOTECH_ERR_NOT_FOUND,
         MOTECH_WEAPON_FAULT_UNKNOWN_FALLBACK},
        {{"relics:star", "a b", 0, 3, 1, 1}, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_ID},
    };
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        Bench b;
        bench_open(&b);
        b.pools[0] = BAD[i].pool;
        CHECK(refused(&b, BAD[i].status, BAD[i].fault, "relics:star"));
    }
    Bench b;
    bench_open(&b);
    b.pools[1] = b.pools[0];
    b.packs[1].ammo_pool_count = 2;
    CHECK(refused(&b, MOTECH_ERR_EXISTS, MOTECH_WEAPON_FAULT_TAKEN, "relics:star"));
    b.pools[1].id = "light"; /* a mod never replaces a pool of the title */
    CHECK(refused(&b, MOTECH_ERR_EXISTS, MOTECH_WEAPON_FAULT_TAKEN, "light"));
}

/* Two pools that name each other end the walk, and so does a chain with too many units. */
static void test_bad_chains(void) {
    Bench b;
    bench_open(&b);
    b.pools[0].fallback_pool = "relics:dust";
    b.pools[1] = (MoTechAmmoPool){.id = "relics:dust",
                                  .fallback_pool = "relics:star",
                                  .kind = MOTECH_AMMO_POOL_POWER_PICKUP,
                                  .capacity = 1,
                                  .pickup = 1,
                                  .fallback_units = 1};
    b.packs[1].ammo_pool_count = 2;
    b.pools[0].fallback_units = 1;
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_FALLBACK_CHAIN, "relics:star"));
    b.pools[0].fallback_units = MOTECH_AMMO_UNITS_MAX;
    b.pools[1].fallback_pool = "heavy";
    b.pools[1].fallback_units = 2;
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_FALLBACK_CHAIN, "relics:star"));
    /* the pool alone is in the limit, but not with the cost of the cannon */
    b.pools[1].fallback_units = 1;
    b.weapons[STAFF].ammo_cost = 1;
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_FALLBACK_CHAIN, "relics:cannon"));
    b.weapons[CANNON].ammo_cost = 1;
    MoTechWeaponRefusal refusal;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK);
}

/* One changed member of one weapon must be refused as bad numbers. */
#define REFUSE_NUMBER(index, member, value)                                                        \
    do {                                                                                           \
        Bench b;                                                                                   \
        bench_open(&b);                                                                            \
        b.weapons[index].member = (value);                                                         \
        CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_WEAPON, b.weapons[index].id));  \
    } while (false)

static void test_bad_numbers(void) {
    REFUSE_NUMBER(BLADE, archetype, 0u);
    REFUSE_NUMBER(BLADE, archetype, 6u);
    REFUSE_NUMBER(BLADE, interval_us, 0u);
    REFUSE_NUMBER(BLADE, ammo_cost, 1u); /* no pool to take it from */
    REFUSE_NUMBER(BLADE, radius, 0.0f);
    REFUSE_NUMBER(BLADE, speed, 1.0f);
    REFUSE_NUMBER(DISC, speed, 0.0f);
    REFUSE_NUMBER(DISC, count, 1u);
    REFUSE_NUMBER(QUIET_PISTOL, ammo_cost, 0u);
    REFUSE_NUMBER(QUIET_PISTOL, ammo_cost, MOTECH_AMMO_UNITS_MAX + 1u);
    REFUSE_NUMBER(QUIET_PISTOL, count, 0u);
    REFUSE_NUMBER(QUIET_PISTOL, speed, 1.0f);
    REFUSE_NUMBER(QUIET_PISTOL, spread, 3.2f);
    REFUSE_NUMBER(QUIET_PISTOL, spread, -0.1f);
    REFUSE_NUMBER(QUIET_PISTOL, damage, NAN);
    REFUSE_NUMBER(QUIET_PISTOL, range, INFINITY);
    REFUSE_NUMBER(CANNON, speed, 0.0f);
    REFUSE_NUMBER(STAFF, range, 0.0f);
    REFUSE_NUMBER(STAFF, spread, 0.1f);
}

static void test_bad_weapons(void) {
    Bench b;
    bench_open(&b);
    b.weapons[STAFF].ammo_pool = "missing";
    b.pools[0].kind = MOTECH_AMMO_POOL_POWER_PICKUP;
    CHECK(refused(&b, MOTECH_ERR_NOT_FOUND, MOTECH_WEAPON_FAULT_UNKNOWN_POOL, "relics:staff"));
    bench_open(&b);
    b.weapons[STAFF].id = "pistol";
    CHECK(refused(&b, MOTECH_ERR_EXISTS, MOTECH_WEAPON_FAULT_TAKEN, "pistol"));
    bench_open(&b);
    b.weapons[STAFF].slot_group = "";
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_ID, "relics:staff"));
    bench_open(&b);
    b.weapons[STAFF].ammo_pool = nullptr;
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_ID, "relics:staff"));
}

static void test_names(void) {
    static const char longest[] = "a23456789012345678901234567890123456789012345678901234567890123";
    static const char over[] = "a234567890123456789012345678901234567890123456789012345678901234";
    static const char *const BAD[] = {"", ":a", "a:", "a:b:c", "A", "a b", "a.b", "a/b", over};
    static_assert(sizeof(longest) == MOTECH_WEAPON_ID_BYTES, "the longest name fills its bytes");
    static_assert(sizeof(over) == MOTECH_WEAPON_ID_BYTES + 1, "one character too many");
    Bench b;
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        bench_open(&b);
        b.weapons[BLADE].id = BAD[i];
        CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_ID, BAD[i]));
    }
    bench_open(&b);
    b.weapons[BLADE].id = nullptr;
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_ID, ""));
    bench_open(&b);
    b.pools[0].id = MOTECH_AMMO_NONE;
    CHECK(refused(&b, MOTECH_ERR_CONTRACT, MOTECH_WEAPON_FAULT_ID, MOTECH_AMMO_NONE));
    bench_open(&b);
    b.weapons[BLADE].id = longest;
    MoTechWeaponRefusal refusal;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK);
}

static void test_shape(void) {
    static MoTechWeapon many[MOTECH_WEAPONS_MAX + 1u];
    Bench b;
    bench_open(&b);
    b.packs[1].schema = "motech.weapon/2";
    CHECK(refused(&b, MOTECH_ERR_VERSION, MOTECH_WEAPON_FAULT_SCHEMA, ""));
    b.packs[1].schema = nullptr;
    CHECK(refused(&b, MOTECH_ERR_VERSION, MOTECH_WEAPON_FAULT_SCHEMA, ""));
    bench_open(&b);
    b.packs[1] = (MoTechWeaponPack){MOTECH_WEAPON_SCHEMA, nullptr, 0, many, MOTECH_WEAPONS_MAX - 1};
    CHECK(refused(&b, MOTECH_ERR_FULL, MOTECH_WEAPON_FAULT_LIMIT, ""));
    b.packs[1] = (MoTechWeaponPack){MOTECH_WEAPON_SCHEMA, nullptr, 0, nullptr, 0};
    MoTechWeaponRefusal refusal;
    CHECK_EQ(check_roster(&b, &refusal), MOTECH_OK); /* a pack may be empty */
}

static void test_schema_words(void) {
    static const char *const ARCHETYPES[] = {"melee_swing", "boomerang", "hitscan", "projectile",
                                             "beam"};
    uint32_t got = 0;
    for (uint32_t i = 0; i < 5; i++) {
        CHECK_EQ(motech_weapon_archetype_read(ARCHETYPES[i], &got), MOTECH_OK);
        CHECK_EQ(got, MOTECH_WEAPON_MELEE_SWING + i);
    }
    CHECK_EQ(motech_ammo_pool_kind_read("power_pickup", &got), MOTECH_OK);
    CHECK_EQ(got, (uint32_t)MOTECH_AMMO_POOL_POWER_PICKUP);
    CHECK_EQ(motech_ammo_pool_kind_read("shared", &got), MOTECH_OK);
    CHECK_EQ(got, (uint32_t)MOTECH_AMMO_POOL_SHARED);
    got = 77;
    CHECK_EQ(motech_weapon_archetype_read("laser", &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_weapon_archetype_read("", &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_weapon_archetype_read(nullptr, &got), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_weapon_archetype_read("beam", nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ammo_pool_kind_read("Shared", &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_ammo_pool_kind_read(nullptr, &got), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_ammo_pool_kind_read("shared", nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(got, 77u);
}

int main(void) {
    test_begin();
    test_good_roster();
    test_slot_groups();
    test_supply();
    test_supply_chain();
    test_pool_users();
    test_bad_pools();
    test_bad_chains();
    test_bad_numbers();
    test_bad_weapons();
    test_names();
    test_shape();
    test_schema_words();
    return test_finish();
}
