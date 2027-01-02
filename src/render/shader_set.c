#include "motech/shader_set.h"

#include <string.h>

/* The numbers of the programs of a set and the lines before their text. */

/** True for the second program of a row, which keeps every pixel. */
static bool is_second(size_t program) {
    return program % MOTECH_SHADER_ROW_PROGRAMS != 0;
}

size_t motech_shader_program(const MoTechShaderSet *set, size_t row, bool keeps_all) {
    const bool second = keeps_all && set->rows[row].drops_pixels;
    return row * MOTECH_SHADER_ROW_PROGRAMS + (second ? 1 : 0);
}

bool motech_shader_exists(const MoTechShaderSet *set, size_t program) {
    const size_t row = program / MOTECH_SHADER_ROW_PROGRAMS;
    if (row >= set->row_count) {
        return false;
    }
    return !is_second(program) || set->rows[row].drops_pixels;
}

size_t motech_shader_count(const MoTechShaderSet *set) {
    size_t count = set->row_count;
    for (size_t row = 0; row < set->row_count; row++) {
        count += set->rows[row].drops_pixels ? 1 : 0;
    }
    return count;
}

int motech_shader_head(const MoTechShaderSet *set, size_t program, char *out, size_t cap) {
    if (cap > 0) {
        out[0] = 0;
    }
    if (!motech_shader_exists(set, program)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const char *const parts[] = {set->version,
                                 set->rows[program / MOTECH_SHADER_ROW_PROGRAMS].defines,
                                 is_second(program) ? set->keeps_all : ""};
    constexpr size_t count = sizeof parts / sizeof parts[0];
    size_t lengths[count];
    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
        lengths[i] = strlen(parts[i]);
        total += lengths[i];
    }
    if (total >= cap) {
        return MOTECH_ERR_FULL;
    }
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
        memcpy(out + used, parts[i], lengths[i]);
        used += lengths[i];
    }
    out[used] = 0;
    return MOTECH_OK;
}
