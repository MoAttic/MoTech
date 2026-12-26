/*
 * Reads one element of an array that the lint profile bounds. safety_trap_proof.sh runs it for
 * the last element, which it prints, and for the place behind it, which must stop the program.
 *
 *   safety_trap <array|flexible|pointer|heap> <last|past>
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/safety.h"
#include "safety_trap.h"

typedef struct TrapView {
    const int *items MOTECH_COUNTED_BY(count);
    size_t count;
} TrapView;

typedef struct TrapList {
    size_t count;
    int items[] MOTECH_COUNTED_BY(count);
} TrapList;

static const int NUMBERS[] = {10, 11, 12, 13, 14, 15, 16, 17};

/* An array of a fixed size. */
static int read_array(size_t index) {
    int items[TRAP_ROOM];
    memcpy(items, NUMBERS, sizeof items);
    return items[index];
}

/* A pointer with its count beside it. The memory behind the count is valid, so only the mark can
 * stop the read. */
static int read_pointer(size_t index) {
    const TrapView view = {.items = NUMBERS, .count = TRAP_ROOM};
    return view.items[index];
}

/* An array at the end of a struct that holds its count. */
static int read_flexible(size_t index) {
    TrapList *list = malloc(sizeof(TrapList) + sizeof NUMBERS);
    if (list == nullptr) {
        return -1;
    }
    list->count = TRAP_ROOM;
    memcpy(list->items, NUMBERS, TRAP_ROOM * sizeof NUMBERS[0]);
    int value = list->items[index];
    free(list);
    return value;
}

/* A plain pointer to memory whose size the function itself chose. */
static int read_heap(size_t index) {
    int *items = malloc(TRAP_ROOM * sizeof *items);
    if (items == nullptr) {
        return -1;
    }
    memcpy(items, NUMBERS, TRAP_ROOM * sizeof *items);
    int value = items[index];
    free(items);
    return value;
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        int (*read)(size_t index);
    } kinds[] = {{"array", read_array},
                 {"flexible", read_flexible},
                 {"pointer", read_pointer},
                 {"heap", read_heap}};
    const bool past = argc == 3 && strcmp(argv[2], "past") == 0;
    const bool known = past || (argc == 3 && strcmp(argv[2], "last") == 0);
    for (size_t i = 0; known && i < sizeof kinds / sizeof kinds[0]; i++) {
        if (strcmp(argv[1], kinds[i].name) == 0) {
            (void)printf("%d\n", kinds[i].read(trap_index(past)));
            return 0;
        }
    }
    (void)fputs("usage: safety_trap <array|flexible|pointer|heap> <last|past>\n", stderr);
    return 2;
}
