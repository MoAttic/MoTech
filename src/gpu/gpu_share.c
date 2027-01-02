#include <stdlib.h>

#include "internal.h"

/**
 * @module What the draws of one list share. Many views draw one posed thing, so a skin MUST be
 * checked, uploaded and posed once for a list, however many views name it. Everything in a list is
 * borrowed unchanged for the call, so one address is one skin or one placement.
 */

constexpr size_t FIRST_ROOM = 64;

/** The first slot where a skin may stand. The low bits of an address are equal for all. */
static size_t slot_of(const MoTechGpuShared *shared, const MoTechGpuSkin *skin) {
    constexpr uint64_t SPREAD = 0x9e3779b97f4a7c15ull;
    constexpr uint32_t HIGH_HALF = 32;
    const uint64_t mixed = (uint64_t)(uintptr_t)skin * SPREAD;
    return (size_t)(mixed >> HIGH_HALF) & (shared->slot_count - 1);
}

/** The slot that holds a skin, or the free one where it goes. Half of the slots are free. */
static size_t find_slot(const MoTechGpuShared *shared, const MoTechGpuSkin *skin) {
    size_t at = slot_of(shared, skin);
    while (shared->slots[at] != 0 && shared->skins[shared->slots[at] - 1].skin != skin) {
        at = (at + 1) & (shared->slot_count - 1);
    }
    return at;
}

/** Doubles the room for skins and files those that are there again. False without memory. */
static bool grow_skins(MoTechGpuShared *shared) {
    const size_t room = shared->skin_room > 0 ? shared->skin_room * 2 : FIRST_ROOM;
    if (room > UINT32_MAX / 2 || room > SIZE_MAX / 2 / sizeof *shared->skins) {
        return false;
    }
    MoTechGpuSharedSkin *skins =
        (MoTechGpuSharedSkin *)realloc(shared->skins, room * sizeof *skins);
    if (!skins) {
        return false;
    }
    shared->skins = skins;
    uint32_t *slots = (uint32_t *)calloc(room * 2, sizeof *slots);
    if (!slots) {
        return false;
    }
    free(shared->slots);
    shared->slots = slots;
    shared->slot_count = room * 2;
    shared->skin_room = room;
    for (size_t i = 0; i < shared->skin_count; i++) {
        shared->slots[find_slot(shared, shared->skins[i].skin)] = (uint32_t)i + 1;
    }
    return true;
}

/** Files and checks a skin that the list did not name before. False without memory. */
static bool add_skin(MoTechGpuShared *shared, const MoTechGpuSkin *skin) {
    if (shared->skin_count == shared->skin_room && !grow_skins(shared)) {
        return false;
    }
    const size_t slot = find_slot(shared, skin);
    if (shared->slots[slot] == 0) {
        shared->skins[shared->skin_count++] =
            (MoTechGpuSharedSkin){.skin = skin, .valid = motech_gpu_skin_valid(skin)};
        shared->slots[slot] = (uint32_t)shared->skin_count;
    }
    return true;
}

/** Keeps a placement after the others. False without memory. */
static bool add_place(MoTechGpuShared *shared, const MoTechGpuPlacement *place) {
    if (shared->place_count == shared->place_room) {
        const size_t room = shared->place_room > 0 ? shared->place_room * 2 : FIRST_ROOM;
        if (room > SIZE_MAX / 2 / sizeof(void *)) {
            return false;
        }
        const MoTechGpuPlacement **places =
            (const MoTechGpuPlacement **)realloc((void *)shared->places, room * sizeof *places);
        if (!places) {
            return false;
        }
        shared->places = places;
        shared->place_room = room;
    }
    shared->places[shared->place_count++] = place;
    return true;
}

/** Empties the tables and keeps their room. */
static void empty(MoTechGpuShared *shared) {
    for (size_t i = 0; shared->skin_count > 0 && i < shared->slot_count; i++) {
        shared->slots[i] = 0;
    }
    shared->skin_count = 0;
    shared->place_count = 0;
}

/** Gathers what the draws of one pass name. `last` is the placement of the placed draw before. */
static bool gather_pass(MoTechGpuShared *shared, const MoTechGpuPassCommand *pass,
                        const MoTechGpuPlacement **last) {
    for (size_t i = 0; i < pass->draw_count; i++) {
        const MoTechGpuPlacement *place = pass->draws[i].pipeline.placement;
        if (!place || place == *last) {
            continue;
        }
        *last = place;
        const bool skinned = !place->skin || add_skin(shared, place->skin);
        if (!skinned || !add_place(shared, place)) {
            return false;
        }
    }
    return true;
}

bool motech_gpu_share(MoTechGpuShared *shared, const MoTechGpuList *list) {
    const MoTechGpuPlacement *last = nullptr;
    empty(shared);
    for (size_t i = 0; i < list->command_count; i++) {
        const MoTechGpuCommand *c = &list->commands[i];
        /* a pass without its draws is refused later and ends the list */
        if (c->kind == MOTECH_GPU_PASS && c->as.pass.draws &&
            !gather_pass(shared, &c->as.pass, &last)) {
            return false;
        }
    }
    return true;
}

void motech_gpu_share_clear(MoTechGpuShared *shared) {
    free(shared->skins);
    free(shared->slots);
    free((void *)shared->places);
    *shared = (MoTechGpuShared){.skins = nullptr};
}

size_t motech_gpu_skin_row(const MoTechGpuShared *shared, const MoTechGpuSkin *skin) {
    return shared->slots[find_slot(shared, skin)] - 1;
}
