#include "motech/profiler.h"

#include <dirent.h>
#include <link.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Runs the game that motech_profiler_time times, as a developer does. With the seam the variable
 * MOTECH_PROFILE_DIR alone must give the call tree. Without it the symbol table of the game must
 * hold no name of the profiler, the seam or the hooks, and the variable must do nothing. The
 * arguments are the game and a folder to work in.
 */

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

/** Joins two parts of a path and ends the test when they do not fit. */
static void join(char *out, const char *folder, const char *name) {
    const size_t start = strlen(folder);
    const size_t length = strlen(name);
    if (start + length + 2 > PATH_ROOM) {
        exit(1);
    }
    memcpy(out, folder, start);
    out[start] = '/';
    memcpy(out + start + 1, name, length + 1);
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

/** Runs the game with the variable as its whole environment. */
static void run_game(const char *game, const char *folder) {
    char variable[PATH_ROOM + 32];
    const int need = snprintf(variable, sizeof variable, "MOTECH_PROFILE_DIR=%s", folder);
    CHECK(need > 0 && (size_t)need < sizeof variable);
    char *name = strdup(game);
    if (!name) {
        exit(1);
    }
    char *arguments[] = {name, nullptr};
    char *variables[] = {variable, nullptr};
    const pid_t child = fork();
    if (child == 0) {
        (void)execve(game, arguments, variables);
        _exit(127);
    }
    int status = -1;
    CHECK(child > 0 && waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    free(name);
}

/** True for a name that a release may not hold. */
static bool is_profiler_name(const char *name) {
    static const char *const STARTS[] = {"__cyg_profile", "__wrap_", "motech_profile", "mp_"};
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

/** Finds the folder of the one run. */
static void find_run(char *out, const char *folder) {
    DIR *list = opendir(folder);
    CHECK(list != nullptr);
    int runs = 0;
    for (const struct dirent *entry; list && (entry = readdir(list));) {
        if (strncmp(entry->d_name, "run-", strlen("run-")) == 0) {
            join(out, folder, entry->d_name);
            runs++;
        }
    }
    CHECK(list && closedir(list) == 0);
    CHECK(runs == 1);
}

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
    char run[PATH_ROOM] = "";
    char path[PATH_ROOM];
    size_t size = 0;
    find_run(run, folder);
    join(path, run, "calls.txt");
    char *calls = read_whole(path, &size);
    static const char TITLE[] = "calls  call\n";
    const char *line = strstr(calls, TITLE);
    line = line ? line + strlen(TITLE) : nullptr;
    for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
        line = check_row(line, ROWS[i]);
    }
    CHECK(!strstr(calls, "library_leaf")); /* EXCLUDE names its source */
    free(calls);
    join(path, run, "trace.json");
    char *trace = read_whole(path, &size);
    CHECK(size > 4 && trace[0] == '[' && strcmp(trace + size - 4, "}\n]\n") == 0);
    free(trace);
    join(path, run, "metrics.txt");
    CHECK(access(path, F_OK) == 0);
    join(path, run, "spans.jsonl");
    CHECK(access(path, F_OK) == 0);
}

#endif

int main(int argc, char **argv) {
    if (argc != 3) {
        (void)fprintf(stderr, "usage: %s game folder\n", argv[0]);
        return 2;
    }
    char folder[PATH_ROOM];
    char runs[PATH_ROOM];
    join(folder, argv[2], "game-XXXXXX");
    CHECK(mkdtemp(folder) != nullptr);
    join(runs, folder, "runs");
    run_game(argv[1], runs);
    const int names = count_profiler_names(argv[1]);
#if MOTECH_PROFILE
    CHECK(names > 0); /* so the names above do match what a release may not hold */
    check_run(runs);
#else
    CHECK(names == 0);
    CHECK(access(runs, F_OK) != 0);
#endif
    return g_failures != 0;
}
