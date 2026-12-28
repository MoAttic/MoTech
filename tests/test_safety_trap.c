#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "check.h"
#include "motech/safety.h"

/*
 * The bounds traps of the lint profile. For each way of bounding an array the last element reads
 * and the place behind it traps. The trap is a signal of this process, which the test catches and
 * jumps back from. The arguments name the kinds that this compiler and build type can trap.
 */

enum { ROOM = 4, SOURCE_COUNT = 8 };

typedef struct SafetyView {
    const int *items MOTECH_COUNTED_BY(count);
    size_t count;
} SafetyView;

typedef struct SafetyList {
    size_t count;
    int items[] MOTECH_COUNTED_BY(count);
} SafetyList;

static const int SOURCE[SOURCE_COUNT] = {10, 11, 12, 13, 14, 15, 16, 17};
static sigjmp_buf g_back;
static void *g_owned; /* the memory of a read that trapped before it could free it */

static void on_trap([[maybe_unused]] int number) {
    siglongjmp(g_back, 1);
}

static int from_array(size_t index) {
    int items[ROOM];
    memcpy(items, SOURCE, sizeof items);
    return items[index];
}

/* The memory behind the count is valid, so only the count mark can stop the read. */
static int from_pointer(size_t index) {
    const SafetyView view = {.items = SOURCE, .count = ROOM};
    return view.items[index];
}

static int from_flexible(size_t index) {
    SafetyList *list = malloc(sizeof(SafetyList) + sizeof SOURCE);
    if (list == nullptr) {
        return -1;
    }
    g_owned = list;
    list->count = ROOM;
    memcpy(list->items, SOURCE, ROOM * sizeof SOURCE[0]);
    return list->items[index];
}

static int from_heap(size_t index) {
    int *items = malloc(ROOM * sizeof *items);
    if (items == nullptr) {
        return -1;
    }
    g_owned = items;
    memcpy(items, SOURCE, ROOM * sizeof *items);
    return items[index];
}

/* Reads one index and says whether the read trapped. */
static bool traps(int (*fetch)(size_t index), size_t index, int *value) {
    /* volatile, so that the compiler does not know the index where the array is read */
    volatile size_t hidden = index;
    bool trapped = true;
    if (sigsetjmp(g_back, 1) == 0) {
        *value = fetch(hidden);
        trapped = false;
    }
    free(g_owned);
    g_owned = nullptr;
    return trapped;
}

/* The place behind the last element, read back from text, so that no build or analyzer knows it. */
static size_t end_index(void) {
    char text[8];
    const int length = snprintf(text, sizeof text, "%d", ROOM);
    CHECK(length > 0 && (size_t)length < sizeof text);
    return (size_t)strtoul(text, nullptr, 10);
}

int main(int argc, char **argv) {
    static const struct {
        const char *name;
        int (*fetch)(size_t index);
    } kinds[] = {{"array", from_array},
                 {"flexible", from_flexible},
                 {"pointer", from_pointer},
                 {"heap", from_heap}};
    test_begin();
    struct sigaction action = {0};
    action.sa_handler = on_trap;
    CHECK_EQ(sigaction(SIGILL, &action, nullptr), 0);
    CHECK_EQ(sigaction(SIGTRAP, &action, nullptr), 0);
    CHECK(argc > 1);
    const size_t end = end_index();
    for (int arg = 1; arg < argc; arg++) {
        size_t ran = 0;
        for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
            if (strcmp(argv[arg], kinds[i].name) == 0) {
                int value = 0;
                CHECK(!traps(kinds[i].fetch, end - 1, &value));
                CHECK_EQ(value, 13);
                CHECK(traps(kinds[i].fetch, end, &value));
                ran++;
            }
        }
        CHECK_EQ(ran, 1u);
    }
    return test_finish();
}
