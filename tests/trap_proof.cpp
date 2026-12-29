#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

/*
 * The bounds traps of a C++ library. motech_lint_trap_proof builds this program with the compile
 * flags of the library itself, so it shows what a bad index does in the code that ships. For each
 * kind of array a child process reads the last element and ends well, and another child reads the
 * place behind it and is stopped. The arguments name the kinds.
 */

namespace {

constexpr size_t ROOM = 4;
constexpr int LAST_VALUE = 13;

/** Reads one element of an array of the language. */
int from_array(size_t index) {
    static const int items[ROOM] = {10, 11, 12, LAST_VALUE};
    return items[index];
}

/** Reads one element of an array of the standard library. */
int from_std_array(size_t index) {
    static const std::array<int, ROOM> items = {10, 11, 12, LAST_VALUE};
    return items[index];
}

/** Reads one element of a vector. Its spare room is valid memory, so only the check can stop it. */
int from_vector(size_t index) {
    std::vector<int> items = {10, 11, 12, LAST_VALUE};
    items.reserve(ROOM + ROOM);
    return items[index];
}

struct Kind {
    const char *name;
    int (*fetch)(size_t index);
};

constexpr Kind KINDS[] = {
    {"array", from_array}, {"std_array", from_std_array}, {"vector", from_vector}};

/** Reads one index in a child process and returns how the child ended, as waitpid tells it. */
int end_of_read(const Kind &kind, size_t index) {
    /* volatile, so that the compiler does not know the index where the array is read */
    volatile size_t hidden = index;
    const pid_t child = fork();
    if (child == 0) {
        _exit(kind.fetch(hidden) == LAST_VALUE ? 0 : 1);
    }
    int status = -1;
    return child > 0 && waitpid(child, &status, 0) == child ? status : -1;
}

/** True when a trap ended the child. Any other signal, such as a bad address, is no trap. */
bool is_trap(int status) {
    if (!WIFSIGNALED(status)) {
        return false;
    }
    const int number = WTERMSIG(status);
    return number == SIGILL || number == SIGTRAP || number == SIGABRT;
}

/** Proves one kind by its name and says what failed. */
bool proves(const char *name) {
    for (const Kind &kind : KINDS) {
        if (std::strcmp(kind.name, name) != 0) {
            continue;
        }
        const int inside = end_of_read(kind, ROOM - 1);
        const int outside = end_of_read(kind, ROOM);
        const bool reads = WIFEXITED(inside) && WEXITSTATUS(inside) == 0;
        const bool traps = is_trap(outside);
        (void)std::printf("%s: the last element %s, the place behind it %s\n", name,
                          reads ? "reads" : "FAILS", traps ? "traps" : "DOES NOT TRAP");
        return reads && traps;
    }
    (void)std::printf("%s is no kind of array\n", name);
    return false;
}

} // namespace

int main(int argc, char **argv) {
    bool proven = argc > 1;
    for (int i = 1; i < argc; i++) {
        proven = proves(argv[i]) && proven;
    }
    return proven ? 0 : 1;
}
