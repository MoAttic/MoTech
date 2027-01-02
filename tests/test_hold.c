#include "check.h"
#include "motech/hold.h"

/* A registry that counts the registrations of a few thousand ids, as a texture registry does. */
static constexpr uint32_t IDS = 4096;

typedef struct Registry {
    uint32_t uses[4096];
    uint32_t released;
    uint32_t last;
} Registry;

static void give_back(void *user, uint32_t id) {
    Registry *registry = user;
    CHECK(id < IDS && registry->uses[id] > 0);
    registry->uses[id]--;
    registry->released++;
    registry->last = id;
}

static uint32_t registered(Registry *registry, uint32_t id) {
    registry->uses[id]++;
    return id;
}

static size_t live(const Registry *registry) {
    size_t count = 0;
    for (uint32_t i = 0; i < IDS; i++) {
        count += registry->uses[i];
    }
    return count;
}

static void name_of(char out[static 24], uint32_t id) {
    test_format(out, 24, "file/%u", (unsigned)id);
}

static void keys_keep_one_registration(void) {
    static Registry registry;
    const MoTechHoldHost host = {.release = give_back, .user = &registry};
    MoTechHoldKeys *keys = nullptr;
    CHECK_EQ(motech_hold_keys_create(&host, &keys), MOTECH_OK);
    uint32_t id = 99;
    CHECK_EQ(motech_hold_keys_use(keys, "a", &id), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_hold_keys_add(keys, "a", registered(&registry, 1), &id), MOTECH_OK);
    CHECK_EQ(motech_hold_keys_add(keys, "a", registered(&registry, 1), &id), MOTECH_OK);
    CHECK_EQ(motech_hold_keys_use(keys, "a", &id), MOTECH_OK);
    CHECK(id == 1 && registry.uses[1] == 1);
    motech_hold_keys_done(keys, 1);
    motech_hold_keys_done(keys, 1);
    CHECK_EQ(registry.uses[1], 1u);
    motech_hold_keys_done(keys, 1);
    CHECK(registry.uses[1] == 0 && motech_hold_keys_stats(keys).places == 0);
    motech_hold_keys_done(keys, 1);

    /* Two keys of one id, one of them forgotten. */
    CHECK_EQ(motech_hold_keys_add(keys, "b", registered(&registry, 2), &id), MOTECH_OK);
    motech_hold_keys_forget(keys);
    CHECK_EQ(motech_hold_keys_use(keys, "b", &id), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_hold_keys_add(keys, "b", registered(&registry, 2), &id), MOTECH_OK);
    CHECK_EQ(registry.uses[2], 2u);
    motech_hold_keys_done(keys, 2);
    CHECK_EQ(registry.uses[2], 1u);
    motech_hold_keys_done(keys, 2);
    CHECK_EQ(live(&registry), 0u);

    CHECK_EQ(motech_hold_keys_add(keys, "c", registered(&registry, 3), &id), MOTECH_OK);
    motech_hold_keys_forfeit(keys);
    CHECK(registry.uses[3] == 1 && motech_hold_keys_stats(keys).entries == 0);
    motech_hold_keys_destroy(keys);
}

static void keys_grow_and_shrink(void) {
    static Registry registry;
    const MoTechHoldHost host = {.release = give_back, .user = &registry};
    MoTechHoldKeys *keys = nullptr;
    CHECK_EQ(motech_hold_keys_create(&host, &keys), MOTECH_OK);
    char name[24];
    uint32_t id = 0;
    for (uint32_t i = 0; i < IDS; i++) {
        name_of(name, i);
        CHECK_EQ(motech_hold_keys_add(keys, name, registered(&registry, i), &id), MOTECH_OK);
    }
    const size_t wide = motech_hold_keys_stats(keys).places;
    for (uint32_t i = 0; i < IDS; i += 97) {
        name_of(name, i);
        CHECK(motech_hold_keys_use(keys, name, &id) == MOTECH_OK && id == i);
        motech_hold_keys_done(keys, i);
    }
    for (uint32_t i = 0; i < IDS - 4; i++) {
        motech_hold_keys_done(keys, i);
    }
    CHECK(live(&registry) == 4 && motech_hold_keys_stats(keys).entries == 4);
    CHECK(motech_hold_keys_stats(keys).places <= wide / 64);
    motech_hold_keys_destroy(keys);
    CHECK_EQ(live(&registry), 0u);
}

static void cache_lets_the_oldest_go(void) {
    static Registry registry;
    const MoTechHoldHost host = {.release = give_back, .user = &registry};
    MoTechHoldCache *cache = nullptr;
    CHECK_EQ(motech_hold_cache_create(&host, &cache), MOTECH_OK);
    for (uint32_t i = 0; i < 4; i++) {
        CHECK_EQ(motech_hold_cache_draw(cache, registered(&registry, i), 10), MOTECH_OK);
    }
    CHECK_EQ(motech_hold_cache_draw(cache, registered(&registry, 0), 10), MOTECH_OK);
    CHECK(registry.uses[0] == 1 && motech_hold_cache_stats(cache).drawn == 40);
    motech_hold_cache_next(cache, 0);
    CHECK_EQ(motech_hold_cache_stats(cache).entries, 4u);
    CHECK_EQ(motech_hold_cache_draw(cache, registered(&registry, 2), 10), MOTECH_OK);
    motech_hold_cache_next(cache, 20);
    /* 1 was drawn longest ago: 0 came to the front when it was drawn again. */
    CHECK(registry.uses[1] == 0 && registry.last == 1);
    CHECK(registry.uses[0] == 1 && registry.uses[2] == 1 && registry.uses[3] == 1);
    motech_hold_cache_next(cache, 10);
    CHECK(motech_hold_cache_stats(cache).bytes == 10 && registry.uses[2] == 1);
    motech_hold_cache_forfeit(cache);
    CHECK(registry.uses[2] == 1 && motech_hold_cache_stats(cache).bytes == 0);
    CHECK_EQ(motech_hold_cache_draw(cache, 7, 0), MOTECH_ERR_INVALID);
    motech_hold_cache_destroy(cache);
}

static void cache_notes_last_a_frame(void) {
    static Registry registry;
    const MoTechHoldHost host = {.release = give_back, .user = &registry};
    MoTechHoldCache *cache = nullptr;
    CHECK_EQ(motech_hold_cache_create(&host, &cache), MOTECH_OK);
    static const char sources[200];
    uint32_t id = 0;
    for (uint32_t i = 0; i < 200; i++) {
        CHECK_EQ(motech_hold_cache_draw(cache, registered(&registry, i), 1), MOTECH_OK);
        CHECK_EQ(motech_hold_cache_note(cache, &sources[i], 5, i), MOTECH_OK);
    }
    for (uint32_t i = 0; i < 200; i++) {
        CHECK(motech_hold_cache_find(cache, &sources[i], 5, &id) == MOTECH_OK && id == i);
        CHECK_EQ(motech_hold_cache_find(cache, &sources[i], 6, &id), MOTECH_ERR_NOT_FOUND);
    }
    motech_hold_cache_next(cache, SIZE_MAX);
    CHECK_EQ(motech_hold_cache_find(cache, &sources[3], 5, &id), MOTECH_ERR_NOT_FOUND);
    motech_hold_cache_destroy(cache);
    CHECK_EQ(live(&registry), 0u);
}

/* Thousands of ids drawn in a walk: what is held never passes the budget and two frames. */
static void cache_stays_bounded(void) {
    static Registry registry;
    const MoTechHoldHost host = {.release = give_back, .user = &registry};
    MoTechHoldCache *cache = nullptr;
    CHECK_EQ(motech_hold_cache_create(&host, &cache), MOTECH_OK);
    constexpr size_t BUDGET = 300;
    constexpr uint32_t FRAME = 16;
    size_t worst = 0;
    for (uint32_t step = 0; step < 2000; step++) {
        motech_hold_cache_next(cache, BUDGET);
        for (uint32_t i = 0; i < FRAME; i++) {
            const uint32_t id = (step * 7U + i) % IDS;
            CHECK_EQ(motech_hold_cache_draw(cache, registered(&registry, id), 1), MOTECH_OK);
        }
        const size_t bytes = motech_hold_cache_stats(cache).bytes;
        worst = bytes > worst ? bytes : worst;
    }
    /* After next the cache holds the budget and the closed frame, and the open one adds its own. */
    CHECK(worst <= BUDGET + 2U * FRAME);
    CHECK_EQ(motech_hold_cache_stats(cache).entries, motech_hold_cache_stats(cache).bytes);
    motech_hold_cache_destroy(cache);
    CHECK_EQ(live(&registry), 0u);
}

int main(int argc, char **argv) {
    const TestPart parts[] = {{"keys", keys_keep_one_registration},
                              {"churn", keys_grow_and_shrink},
                              {"cache", cache_lets_the_oldest_go},
                              {"notes", cache_notes_last_a_frame},
                              {"walk", cache_stays_bounded}};
    test_begin();
    test_run_part(argc, argv, parts, sizeof parts / sizeof parts[0]);
    return test_finish();
}
