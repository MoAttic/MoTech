#include "motech_profiler.h"
#include "timed_library.h"

#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * A game that motech_profiler_time times, built with and without the seam. CTest sets
 * MOTECH_PROFILE_DIR to the folder of the argument, and no line of the game starts a run. With the
 * seam the call tree must be there. Without it the symbol table of this program must hold no name
 * of the profiler, the seam or the hooks, and the variable must do nothing.
 */

/** What the game plays. */
enum { FRAMES = 20, NUMBERS = 1000, SUM = 499500 };

static int g_failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            (void)fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                  \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/** The bytes of a path in this test. */
enum { PATH_ROOM = 4096 };

/** Writes the path of a file in the folder that the switch makes for the run of this process. */
static void run_path(char *out, const char *folder, const char *name) {
    const int need = snprintf(out, PATH_ROOM, "%.*s/run-%jd-1/%s", PATH_ROOM / 2, folder,
                              (intmax_t)getpid(), name);
    CHECK(need > 0 && need < PATH_ROOM);
}

/** Reads a whole file with a zero byte after it, and ends the test when it cannot. */
static char *read_whole(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file || fseeko(file, 0, SEEK_END) != 0) {
        (void)fprintf(stderr, "no %s\n", path);
        exit(1);
    }
    *size = (size_t)ftello(file);
    char *bytes = (char *)calloc(*size + 1, 1);
    if (!bytes || fseeko(file, 0, SEEK_SET) != 0 || fread(bytes, 1, *size, file) != *size) {
        (void)fprintf(stderr, "cannot read %s\n", path);
        exit(1);
    }
    CHECK(fclose(file) == 0);
    return bytes;
}

/* Clang leaves a function that it puts into its caller out of the tree, so these stay apart. */

/** Works inside a zone of its own, as the physics of a game does. */
[[gnu::noinline]] static int step_world(void) {
    MOTECH_PROFILE_BEGIN(zone, "World Step", MOTECH_PROFILE_TAG_PHYSICS, MOTECH_PROFILE_WALL);
    const int sum = library_sum(NUMBERS);
    MOTECH_PROFILE_END(zone);
    return sum;
}

/** Plays one frame. */
[[gnu::noinline]] static int play_frame(void) {
    const int sum = step_world();
    MOTECH_PROFILE_FRAME_END();
    return sum;
}

/** True for a name that a release may not hold. */
static bool is_profiler_name(const char *name) {
    static const char *const STARTS[] = {"__cyg_profile", "__wrap_", "motech_profile",
                                         "motech_vulkan_", "mp_"};
    for (size_t i = 0; i < sizeof STARTS / sizeof STARTS[0]; i++) {
        if (strncmp(name, STARTS[i], strlen(STARTS[i])) == 0) {
            return true;
        }
    }
    return false;
}

/** Counts the names of the profiler in the symbol table of a program, which must name main. */
static int count_profiler_names(const char *program) {
    size_t size = 0;
    char *bytes = read_whole(program, &size);
    ElfW(Ehdr) head;
    memcpy(&head, bytes, sizeof head);
    int found = 0;
    bool has_main = false;
    for (size_t i = 0; i < head.e_shnum; i++) {
        ElfW(Shdr) table;
        memcpy(&table, bytes + head.e_shoff + i * sizeof table, sizeof table);
        if (table.sh_type != SHT_SYMTAB) {
            continue;
        }
        ElfW(Shdr) texts;
        memcpy(&texts, bytes + head.e_shoff + table.sh_link * sizeof texts, sizeof texts);
        for (size_t at = 0; at < table.sh_size; at += sizeof(ElfW(Sym))) {
            ElfW(Sym) symbol;
            memcpy(&symbol, bytes + table.sh_offset + at, sizeof symbol);
            const char *name = bytes + texts.sh_offset + symbol.st_name;
            has_main = has_main || strcmp(name, "main") == 0;
            if (is_profiler_name(name)) {
                found++;
#if !MOTECH_PROFILE
                (void)fprintf(stderr, "a release holds %s\n", name);
#endif
            }
        }
    }
    CHECK(has_main); /* a program without symbols would prove nothing */
    free(bytes);
    return found;
}

#if MOTECH_PROFILE

/** Fails when a line does not end in the calls and the name of a row, at its level of the tree. */
static const char *check_row(const char *line, const char *row) {
    const char *end = line ? strchr(line, '\n') : nullptr;
    const size_t length = strlen(row);
    if (!end || (size_t)(end - line) < length || memcmp(end - length, row, length) != 0) {
        (void)fprintf(stderr, "no row \"%s\" at: %s\n", row, line ? line : "the end");
        g_failures++;
        return nullptr;
    }
    return end + 1;
}

/** Checks what the run wrote. */
static void check_run(const char *folder) {
    static const char *const ROWS[] = {" 1  main", " 20    play_frame", " 20      step_world",
                                       " 20        World Step [physics]",
                                       " 20          library_sum"};
    char path[PATH_ROOM];
    size_t size = 0;
    run_path(path, folder, "calls.txt");
    char *calls = read_whole(path, &size);
    static const char TITLE[] = "calls  call\n";
    const char *line = strstr(calls, TITLE);
    line = line ? line + strlen(TITLE) : nullptr;
    for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
        line = check_row(line, ROWS[i]);
    }
    CHECK(!strstr(calls, "library_leaf")); /* EXCLUDE names its source */
    free(calls);
    run_path(path, folder, "trace.json");
    char *trace = read_whole(path, &size);
    CHECK(size > 4 && trace[0] == '[' && strcmp(trace + size - 4, "}\n]\n") == 0);
    free(trace);
    run_path(path, folder, "metrics.txt");
    CHECK(access(path, F_OK) == 0);
    run_path(path, folder, "spans.jsonl");
    CHECK(access(path, F_OK) == 0);
}

#endif

int main(int argc, char **argv) {
    int (*volatile frame)(void) = play_frame; /* a call that no optimizer folds */
    for (int i = 0; i < FRAMES; i++) {
        CHECK(frame() == SUM);
    }
    if (argc != 2) {
        (void)fprintf(stderr, "usage: MOTECH_PROFILE_DIR=folder %s folder\n", argv[0]);
        return 2;
    }
#if MOTECH_PROFILE
    CHECK(motech_profiler_stop() == MOTECH_OK); /* only to read the files before the exit does it */
    check_run(argv[1]);
    CHECK(count_profiler_names("/proc/self/exe") >
          0); /* the names do match what may not be there */
#else
    char path[PATH_ROOM];
    run_path(path, argv[1], "calls.txt");
    CHECK(access(path, F_OK) != 0);
    CHECK(count_profiler_names("/proc/self/exe") == 0);
#endif
    return g_failures != 0;
}
