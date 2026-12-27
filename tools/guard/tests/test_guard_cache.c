#include "gd_fixture.h"

/* The build cache rules of a game port. Every tree is in memory. */

#define THINLTO "cache.thinlto"
#define NO_LTO "cache.third-party-lto"
#define PCH "cache.pch"
#define REVISION "cache.revision"
#define OFFLINE "cache.offline"

static const char *const CFG = FX_CFG_CORE "checks = cache\n";

#define LINK "add_link_options(-Wl,--thinlto-cache-dir=c -Wl,--thinlto-cache-policy="
#define CAPPED LINK "cache_size_bytes=2g -Wl,--thinlto-jobs=2)\n"
#define FETCH "FetchContent_MakeAvailable(sdl)\n"
#define PCH_OFF "set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON)\n"
#define PCH_BACK "unset(CMAKE_DISABLE_PRECOMPILE_HEADERS)\n"

/* Builds a tree with one CMake file, runs the cache rules and counts one of them. */
static int count_in(const char *path, const char *text, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, text);
    GdVec found = fx_run(CFG, &tree);
    int hits = fx_count(&found, rule);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return hits;
}

/* Counts one rule in a root build file. */
static int count(const char *text, const char *rule) {
    return count_in("CMakeLists.txt", text, rule);
}

static void test_a_capped_thinlto_cache_passes(void) {
    CHECK_EQ(count(CAPPED, THINLTO), 0);
}

static void test_a_module_file_counts(void) {
    CHECK_EQ(count_in("cmake/lto.cmake", CAPPED, THINLTO), 0);
}

static void test_a_larger_policy_is_found(void) {
    CHECK_EQ(count(LINK "cache_size_bytes=9g -Wl,--thinlto-jobs=2)\n", THINLTO), 1);
}

static void test_no_thinlto_settings_are_all_found(void) {
    CHECK_EQ(count("project(x)\n", THINLTO), 3);
}

static void test_no_lto_for_third_party_passes(void) {
    CHECK_EQ(count("target_compile_options(sdl PRIVATE -fno-lto)\n", NO_LTO), 0);
}

static void test_third_party_lto_is_found(void) {
    CHECK_EQ(count("project(x)\n", NO_LTO), 1);
}

static void test_a_fetch_with_headers_off_passes(void) {
    CHECK_EQ(count(PCH_OFF FETCH PCH_BACK, PCH), 0);
}

static void test_a_bare_fetch_is_found(void) {
    CHECK_EQ(count(FETCH, PCH), 1);
}

static void test_a_fetch_that_never_turns_headers_back_on_is_found(void) {
    CHECK_EQ(count(PCH_OFF FETCH, PCH), 1);
}

static void test_a_release_tag_revision_passes(void) {
    CHECK_EQ(count("set(SDL_REVISION release-3)\n", REVISION), 0);
}

static void test_a_described_revision_is_found(void) {
    CHECK_EQ(count("execute_process(COMMAND git describe --tags)\n", REVISION), 1);
}

static void test_a_described_sdl_revision_is_found(void) {
    CHECK_EQ(count("set(SDL_REVISION \"$(git describe)\")\n", REVISION), 1);
}

static void test_a_disconnected_fetch_passes(void) {
    CHECK_EQ(count("set(FETCHCONTENT_FULLY_DISCONNECTED ON CACHE BOOL \"\")\n", OFFLINE), 0);
}

static void test_a_connected_fetch_is_found(void) {
    CHECK_EQ(count("set(FETCHCONTENT_FULLY_DISCONNECTED OFF)\n", OFFLINE), 1);
}

int main(void) {
    test_begin();
    test_a_capped_thinlto_cache_passes();
    test_a_module_file_counts();
    test_a_larger_policy_is_found();
    test_no_thinlto_settings_are_all_found();
    test_no_lto_for_third_party_passes();
    test_third_party_lto_is_found();
    test_a_fetch_with_headers_off_passes();
    test_a_bare_fetch_is_found();
    test_a_fetch_that_never_turns_headers_back_on_is_found();
    test_a_release_tag_revision_passes();
    test_a_described_revision_is_found();
    test_a_described_sdl_revision_is_found();
    test_a_disconnected_fetch_passes();
    test_a_connected_fetch_is_found();
    return test_finish();
}
