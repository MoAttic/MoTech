#include "motech/light_lists.h"

#include <stdlib.h>
#include <string.h>

/* The lists of a picture, and a table that finds one by its content. */

/** The floats of a row, a vec4 of the shader. */
static constexpr size_t ROW_FLOATS = 4;
/** The most rows. A float counts to here one by one, and a shader gets the row of a list as one. */
static constexpr size_t MOST_ROWS = (size_t)1 << 24U;
/** The smallest table and the smallest count of rows that memory is taken for. */
static constexpr size_t SMALLEST = 64;
/** The start and the multiplier of the 64 bit FNV-1a hash, and the shift that brings its high bits
 * down to those that pick a place. */
static constexpr uint64_t HASH_START = UINT64_C(0xcbf29ce484222325);
static constexpr uint64_t HASH_MULTIPLIER = UINT64_C(0x100000001b3);
static constexpr unsigned HASH_SHIFT_BITS = 32;

/** One list: its content as a number, where it lies and the picture it is of. */
typedef struct ListPlace {
    uint64_t hash;
    uint64_t picture; /* an older one marks a free place */
    size_t count;
    uint32_t row;
} ListPlace;

/** The rows of the picture and the table of its lists. Both keep their memory between pictures. */
struct MoTechLightLists {
    float *rows;
    size_t row_count, row_capacity;
    ListPlace *places; /* a power of two of them, at most half taken */
    size_t place_count, place_capacity;
    uint64_t picture; /* counts from 1, so zeroed places are free */
};

int motech_light_lists_create(MoTechLightLists **out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechLightLists *lists = calloc(1, sizeof *lists);
    if (lists == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    lists->picture = 1;
    *out = lists;
    return MOTECH_OK;
}

void motech_light_lists_destroy(MoTechLightLists *lists) {
    if (lists == nullptr) {
        return;
    }
    free(lists->rows);
    free(lists->places);
    free(lists);
}

void motech_light_lists_begin(MoTechLightLists *lists) {
    lists->picture++;
    lists->row_count = 0;
    lists->place_count = 0;
}

/** Mixes the bits of every float of a list. */
static uint64_t hash_of(const float *values, size_t count) {
    uint64_t hash = HASH_START;
    for (size_t i = 0; i < count; i++) {
        uint32_t bits = 0;
        memcpy(&bits, &values[i], sizeof bits);
        hash = (hash ^ bits) * HASH_MULTIPLIER;
    }
    return hash ^ (hash >> HASH_SHIFT_BITS);
}

/** True when a place holds the list of these floats. */
static bool holds(const MoTechLightLists *lists, const ListPlace *place, const float *values,
                  size_t count) {
    return place->count == count &&
           memcmp((const void *)&lists->rows[place->row * ROW_FLOATS], (const void *)values,
                  count * sizeof *values) == 0;
}

/** Finds the place of a list, or the free one it goes to. The table has a free place. */
static ListPlace *place_of(const MoTechLightLists *lists, uint64_t hash, const float *values,
                           size_t count) {
    size_t at = (size_t)hash & (lists->place_capacity - 1U);
    while (lists->places[at].picture == lists->picture) {
        ListPlace *place = &lists->places[at];
        if (place->hash == hash && holds(lists, place, values, count)) {
            return place;
        }
        at = (at + 1U) & (lists->place_capacity - 1U);
    }
    return &lists->places[at];
}

/** Keeps half of the table free, so a search ends soon. False without memory, with the table as it
 * was. */
static bool reserve_place(MoTechLightLists *lists) {
    if ((lists->place_count + 1U) * 2U <= lists->place_capacity) {
        return true;
    }
    const size_t capacity = lists->place_capacity == 0 ? SMALLEST : lists->place_capacity * 2U;
    ListPlace *places = calloc(capacity, sizeof *places);
    if (places == nullptr) {
        return false;
    }
    for (size_t i = 0; i < lists->place_capacity; i++) {
        const ListPlace *from = &lists->places[i];
        if (from->picture != lists->picture) {
            continue;
        }
        size_t at = (size_t)from->hash & (capacity - 1U);
        while (places[at].picture == lists->picture) {
            at = (at + 1U) & (capacity - 1U);
        }
        places[at] = *from;
    }
    free(lists->places);
    lists->places = places;
    lists->place_capacity = capacity;
    return true;
}

/** Makes room for more rows behind those there are. Refuses past MOST_ROWS. */
static int reserve_rows(MoTechLightLists *lists, size_t more) {
    if (more > MOST_ROWS - lists->row_count) {
        return MOTECH_ERR_FULL;
    }
    const size_t wanted = lists->row_count + more;
    if (wanted <= lists->row_capacity) {
        return MOTECH_OK;
    }
    size_t capacity = lists->row_capacity == 0 ? SMALLEST : lists->row_capacity;
    while (capacity < wanted) {
        capacity *= 2U;
    }
    float *rows = realloc(lists->rows, capacity * ROW_FLOATS * sizeof *rows);
    if (rows == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    lists->rows = rows;
    lists->row_capacity = capacity;
    return MOTECH_OK;
}

int motech_light_lists_add(MoTechLightLists *lists, const float *values, size_t count,
                           uint32_t *row) {
    if (lists == nullptr || values == nullptr || row == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (count == 0) {
        *row = 0;
        return MOTECH_OK;
    }
    const size_t rows = count / ROW_FLOATS + (count % ROW_FLOATS != 0 ? 1U : 0U);
    if (rows > MOST_ROWS) {
        return MOTECH_ERR_FULL;
    }
    if (!reserve_place(lists)) {
        return MOTECH_ERR_NOMEM;
    }
    const uint64_t hash = hash_of(values, count);
    ListPlace *place = place_of(lists, hash, values, count);
    if (place->picture == lists->picture) {
        *row = place->row;
        return MOTECH_OK;
    }
    const int status = reserve_rows(lists, rows);
    if (status != MOTECH_OK) {
        return status;
    }
    float *to = &lists->rows[lists->row_count * ROW_FLOATS];
    memcpy(to, values, count * sizeof *values);
    for (size_t i = count; i < rows * ROW_FLOATS; i++) {
        to[i] = 0.0f;
    }
    *place = (ListPlace){.hash = hash,
                         .picture = lists->picture,
                         .count = count,
                         .row = (uint32_t)lists->row_count};
    *row = place->row;
    lists->place_count++;
    lists->row_count += rows;
    return MOTECH_OK;
}

const float *motech_light_lists_rows(const MoTechLightLists *lists, size_t *count) {
    *count = lists->row_count;
    return lists->row_count == 0 ? nullptr : lists->rows;
}
