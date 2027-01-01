extern "C" {
#include "motech_profiler.h"
}
#include "timed_header.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

/*
 * A game in C++ that motech_profiler_time times. CTest sets MOTECH_PROFILE_DIR to the folder of the
 * argument. The tree must name methods and templates as the source does, hold no function of the
 * headers of the C++ library when GCC builds it, go on below the function that caught an exception
 * and show the wait for a std::mutex.
 */

namespace {

int g_failures;
volatile int g_sink;

} // namespace

namespace game {

/** The world of the game. */
class World {
  public:
    [[gnu::noinline]] void step(int count);
    [[gnu::noinline]] void fail();

  private:
    std::vector<int> bodies;
};

/* The containers and the sort are code of the headers of the library. */
void World::step(int count) {
    for (int i = 0; i < count; i++) {
        bodies.push_back(twice(count - i));
    }
    std::sort(bodies.begin(), bodies.end());
    g_sink = bodies.front();
}

void World::fail() {
    throw std::runtime_error("the world ends");
}

/** Catches the exception of the world and goes on. */
[[gnu::noinline]] static void survive(World &world) {
    try {
        world.fail();
    } catch (const std::runtime_error &) {
        g_sink = 0;
    }
    g_sink = twice(3);
}

} // namespace game

#if MOTECH_PROFILE

extern "C" uint32_t mp_lock_waiting(const void *at);

static void check(bool good, const char *what, int line) {
    if (!good) {
        (void)std::fprintf(stderr, "line %d: %s\n", line, what);
        g_failures++;
    }
}
#define CHECK(condition) check((condition), #condition, __LINE__)

static std::mutex g_gate;

/** Holds a std::mutex until another thread waits for it. */
static void contend() {
    std::unique_lock<std::mutex> held(g_gate);
    std::thread waiter([] { const std::lock_guard<std::mutex> late(g_gate); });
    while (mp_lock_waiting(g_gate.native_handle()) == 0) {
        std::this_thread::yield();
    }
    held.unlock();
    waiter.join();
}

/** Reads a file of the run that the switch started. */
static std::string read_run(const std::string &folder, const char *name) {
    const std::string path = folder + "/run-" + std::to_string(getpid()) + "-1/" + name;
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    check(!text.str().empty(), path.c_str(), __LINE__);
    return text.str();
}

/** True when a text holds another one. */
static bool holds(const std::string &text, const char *wanted) {
    return text.find(wanted) != std::string::npos;
}

/** The number of the first call of a function in the lines, or nothing. */
static std::string number_of(const std::string &lines, const std::string &function) {
    const std::string start = "\"Action\":\"" + function + "\",\"Call\":";
    const std::size_t at = lines.find(start);
    if (at == std::string::npos) {
        return "";
    }
    const std::size_t from = at + start.size();
    return lines.substr(from, lines.find(',', from) - from);
}

/** True when a function has a call right below another one. */
static bool is_below(const std::string &lines, const std::string &function,
                     const std::string &outer) {
    const std::string parent = ",\"ParentCall\":" + number_of(lines, outer) + ",";
    const std::string start = "\"Action\":\"" + function + "\",\"Call\":";
    for (std::size_t at = lines.find(start); at != std::string::npos;
         at = lines.find(start, at + 1)) {
        if (lines.compare(lines.find(',', at + start.size()), parent.size(), parent) == 0) {
            return true;
        }
    }
    return false;
}

/** Checks the files of the run. */
static void check_run(const std::string &folder) {
    const std::string lines = read_run(folder, "spans.jsonl");
    CHECK(holds(lines, "\"Kind\":\"Function\",\"Product\":\"test_timed_cpp\",\"Source\":"
                       "\"Function\",\"Action\":\"game::World::step(int)\""));
    CHECK(holds(lines, "\"Action\":\"game::World::fail()\""));
    CHECK(holds(lines, "\"Action\":\"int game::twice<int>(int)\""));
    CHECK(!holds(lines, "\"Action\":\"_Z")); /* no name stays as the linker writes it */
#if !defined(__clang__)
    CHECK(!holds(lines, "std::"));
    CHECK(!holds(lines, "__gthread"));
    CHECK(!holds(lines, "__gnu_cxx"));
#endif
    const std::string calls = read_run(folder, "calls.txt");
    CHECK(is_below(lines, "int game::twice<int>(int)", "game::World::step(int)"));
    CHECK(is_below(lines, "game::World::fail()", "game::survive(game::World&)"));
    CHECK(is_below(lines, "int game::twice<int>(int)", "game::survive(game::World&)"));
    CHECK(holds(calls, "  Mutex Wait g_gate\n"));
    if (g_failures != 0) {
        (void)std::fputs(calls.c_str(), stderr);
    }
}

#endif

int main(int argc, char **argv) {
    if (argc != 2) {
        (void)std::fprintf(stderr, "usage: MOTECH_PROFILE_DIR=folder %s folder\n", argv[0]);
        return 2;
    }
    game::World world;
    world.step(100);
    game::survive(world);
#if MOTECH_PROFILE
    contend();
    CHECK(motech_profiler_stop() == MOTECH_OK);
    check_run(argv[1]);
#endif
    return g_failures != 0;
}
