#include <array>
#include <csetjmp>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

/*
 * The bounds traps of a C++ library. motech_lint_trap_proof builds this program with the compile
 * flags of the library itself, so it shows what a bad index does in the code that ships. For each
 * kind of array the last element reads and the place behind it traps. The trap is a signal of this
 * process, which the program catches and jumps back from. The arguments name the kinds.
 */

namespace {

constexpr size_t ROOM = 4;
constexpr int LAST_VALUE = 13;

sigjmp_buf g_back;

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

/** Four elements with room for four more, so the place behind the last one is valid memory. */
std::vector<int> roomy() {
    std::vector<int> items = {10, 11, 12, LAST_VALUE};
    items.reserve(ROOM + ROOM);
    return items;
}

/** Reads one element of a vector. Only the check can stop it, since the memory is there. The vector
 * is static, so the jump out of a trap skips no destructor. */
int from_vector(size_t index) {
    static const std::vector<int> items = roomy();
    return items[index];
}

struct Kind {
    const char *name;
    int (*fetch)(size_t index);
};

constexpr Kind KINDS[] = {
    {"array", from_array}, {"std_array", from_std_array}, {"vector", from_vector}};

/** Reads one index and says whether the read trapped. */
bool traps(const Kind &kind, size_t index, int *value) {
    /* volatile, so that the compiler does not know the index where the array is read */
    volatile size_t hidden = index;
    if (sigsetjmp(g_back, 1) != 0) {
        return true;
    }
    *value = kind.fetch(hidden);
    return false;
}

/** Proves one kind by its name and says what failed. */
bool proves(const char *name) {
    for (const Kind &kind : KINDS) {
        if (std::strcmp(kind.name, name) != 0) {
            continue;
        }
        int value = 0;
        const bool reads = !traps(kind, ROOM - 1, &value) && value == LAST_VALUE;
        const bool stops = traps(kind, ROOM, &value);
        (void)std::printf("%s: the last element %s, the place behind it %s\n", name,
                          reads ? "reads" : "FAILS", stops ? "traps" : "DOES NOT TRAP");
        return reads && stops;
    }
    (void)std::printf("%s is no kind of array\n", name);
    return false;
}

} // namespace

extern "C" {
static void on_trap(int) {
    siglongjmp(g_back, 1);
}
}

int main(int argc, char **argv) {
    /* A compiler trap is one of the first two. The standard library aborts. A bad address is no
     * trap, so it still ends the program. */
    for (const int number : {SIGILL, SIGTRAP, SIGABRT}) {
        struct sigaction action = {};
        action.sa_handler = on_trap;
        if (sigaction(number, &action, nullptr) != 0) {
            return 1;
        }
    }
    bool proven = argc > 1;
    for (int i = 1; i < argc; i++) {
        proven = proves(argv[i]) && proven;
    }
    return proven ? 0 : 1;
}
