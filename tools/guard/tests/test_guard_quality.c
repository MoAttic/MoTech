#include "gd_fixture.h"

/* The build and test quality rules of a native tree. Every tree is in memory. */

#define WARNINGS "quality.warnings"
#define TIDY "quality.clang-tidy"
#define SANITIZERS "quality.sanitizers"
#define IO "quality.mocked-io"
#define HEADER "quality.c23-header"
#define STRAY "quality.stray-language"

static const char *const CFG = FX_CFG_CORE "checks = quality\n";

/* The one file of a case, which is added to an empty tree and judged by one rule. */
typedef struct Case {
    const char *path;
    const char *text;
} Case;

/* Builds the tree of one file, runs the quality rules and counts one of them. */
static int count(Case given, const char *rule) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, given.path, given.text);
    GdVec found = fx_run(CFG, &tree);
    int hits = fx_count(&found, rule);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return hits;
}

static void test_all_gcc_flags_pass(void) {
    Case given = {"CMakeLists.txt", "add_compile_options(-Wall -Wextra -Wpedantic -Werror)\n"};
    CHECK_EQ(count(given, WARNINGS), 0);
}

static void test_msvc_flags_pass(void) {
    CHECK_EQ(count((Case){"cmake/a.cmake", "add_compile_options(/W4 /WX)\n"}, WARNINGS), 0);
}

static void test_a_missing_flag_is_found(void) {
    Case given = {"CMakeLists.txt", "add_compile_options(-Wall -Wextra -Werror)\n"};
    CHECK_EQ(count(given, WARNINGS), 1);
}

static void test_a_flag_in_a_comment_does_not_count(void) {
    Case given = {"CMakeLists.txt", "# -Wall -Wextra -Wpedantic -Werror\n"};
    CHECK_EQ(count(given, WARNINGS), 1);
}

static void test_no_cmake_file_is_found(void) {
    CHECK_EQ(count((Case){"a.c", "int a;\n"}, WARNINGS), 1);
}

static void test_a_full_tidy_config_passes(void) {
    Case given = {".clang-tidy", "Checks: >\n  bugprone-*\nWarningsAsErrors: '*'\n"};
    CHECK_EQ(count(given, TIDY), 0);
}

static void test_a_missing_tidy_config_is_found(void) {
    CHECK_EQ(count((Case){"a.c", "int a;\n"}, TIDY), 1);
}

static void test_tidy_without_checks_is_found(void) {
    CHECK_EQ(count((Case){".clang-tidy", "WarningsAsErrors: '*'\n"}, TIDY), 1);
}

static void test_tidy_that_keeps_warnings_is_found(void) {
    Case given = {".clang-tidy", "Checks: bugprone-*\nWarningsAsErrors: ''\n"};
    CHECK_EQ(count(given, TIDY), 1);
}

/* Runs the sanitizer rule over a preset text and a workflow text. */
static int sanitizer_hits(const char *presets, const char *flow) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "CMakePresets.json", presets);
    fx_add(&tree, ".github/workflows/ci.yml", flow);
    GdVec found = fx_run(CFG, &tree);
    int hits = fx_count(&found, SANITIZERS);
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return hits;
}

#define BOTH "{\"F\": \"-fsanitize=address,undefined\"}"
#define RUNS "run: cmake --preset sanitize\n"

static void test_both_sanitizers_run_in_ci_pass(void) {
    CHECK_EQ(sanitizer_hits(BOTH, RUNS), 0);
}

static void test_a_preset_named_ubsan_passes(void) {
    CHECK_EQ(sanitizer_hits(BOTH, "run: cmake --preset linux-ubsan\n"), 0);
}

static void test_no_undefined_preset_is_found(void) {
    CHECK_EQ(sanitizer_hits("{\"F\": \"-fsanitize=address\"}", RUNS), 1);
}

static void test_no_address_preset_is_found(void) {
    CHECK_EQ(sanitizer_hits("{\"F\": \"-fsanitize=undefined\"}", RUNS), 1);
}

static void test_no_ci_run_is_found(void) {
    CHECK_EQ(sanitizer_hits(BOTH, "run: cmake --preset release\n"), 1);
}

/* A workflow job with a matrix, and the step that hands its preset to a script. */
#define MATRIX "jobs:\n  test:\n    strategy:\n      matrix:\n"
#define GATE "    steps:\n      - run: ci/ci.sh \"${{ matrix.preset }}\"\n"
#define PLAIN "        preset: [default, tidy]\n"
#define LISTED "        preset: [default, headless, sanitize, tidy]\n"

/* Counts the findings of a workflow beside both sanitizer presets. */
static int matrix_hits(const char *flow) {
    return sanitizer_hits(BOTH, flow);
}

static void test_a_listed_matrix_preset_passes(void) {
    CHECK_EQ(matrix_hits(MATRIX LISTED GATE), 0);
}

static void test_a_block_list_matrix_preset_passes(void) {
    CHECK_EQ(matrix_hits(MATRIX "        preset:\n        - default\n        - 'ubsan'\n" GATE), 0);
}

static void test_an_included_matrix_preset_passes(void) {
    const char *flow =
        MATRIX "        include:\n          - os: a\n            preset: asan\n" GATE;
    CHECK_EQ(matrix_hits(flow), 0);
}

static void test_a_matrix_without_the_preset_is_found(void) {
    CHECK_EQ(matrix_hits(MATRIX PLAIN GATE), 1);
}

static void test_an_excluded_matrix_preset_is_found(void) {
    CHECK_EQ(matrix_hits(MATRIX PLAIN "        exclude:\n          - preset: sanitize\n" GATE), 1);
}

static void test_a_commented_matrix_preset_is_found(void) {
    CHECK_EQ(matrix_hits(MATRIX "        preset: [default] # sanitize\n" GATE), 1);
}

static void test_a_preset_outside_the_matrix_is_found(void) {
    CHECK_EQ(matrix_hits(MATRIX PLAIN "    env:\n      preset: sanitize\n" GATE), 1);
}

static void test_a_matrix_preset_that_no_step_reads_is_found(void) {
    CHECK_EQ(matrix_hits(MATRIX LISTED "    steps:\n      - run: ctest\n"), 1);
}

static void test_a_matrix_preset_read_by_another_job_is_found(void) {
    CHECK_EQ(matrix_hits(MATRIX LISTED "  other:\n" GATE), 1);
}

static void test_a_test_that_opens_a_file_is_found(void) {
    Case given = {"tests/test_io.c", "void t(void) {\n    FILE *f = fopen(\"a\", \"r\");\n}\n"};
    CHECK_EQ(count(given, IO), 1);
}

static void test_a_colocated_test_is_judged(void) {
    CHECK_EQ(count((Case){"src/a_test.c", "void t(void) { sleep(1); }\n"}, IO), 1);
}

static void test_a_file_stream_include_is_found(void) {
    CHECK_EQ(count((Case){"test/a_test.cpp", "#include <fstream>\n"}, IO), 1);
}

static void test_a_standard_clock_is_found(void) {
    Case given = {"tests/test_t.cpp", "auto t = std::chrono::steady_clock::now();\n"};
    CHECK_EQ(count(given, IO), 1);
}

static void test_a_member_call_passes(void) {
    CHECK_EQ(count((Case){"tests/test_m.c", "void t(void) { fs.open(1); fs->read(2); }\n"}, IO), 0);
}

static void test_a_call_in_a_text_passes(void) {
    CHECK_EQ(count((Case){"tests/test_s.c", "const char *s = \"fopen(\"; /* read( */\n"}, IO), 0);
}

static void test_a_host_seam_is_no_unit_test(void) {
    CHECK_EQ(count((Case){"tests/host.c", "void t(void) { sleep(1); }\n"}, IO), 0);
}

/* Counts the mocked I/O findings of one C++ unit test. */
static int io_hits(const char *text) {
    return count((Case){"tests/test_a.cpp", text}, IO);
}

#define FS "#include <filesystem>\nnamespace fs = std::filesystem;\n"

static void test_pure_path_values_pass(void) {
    CHECK_EQ(io_hits(FS "std::map<std::filesystem::path, int> m;\n"
                        "void t(const fs::path &p) { auto q = fs::path(\"/a\") / p.filename(); }\n"
                        "void u() { throw std::filesystem::filesystem_error(\"x\", {}); }\n"),
             0);
}

static void test_a_variable_with_an_operation_name_passes(void) {
    CHECK_EQ(io_hits(FS "void t(int x) { Status status(x); std::string absolute(x); }\n"), 0);
}

static void test_a_local_helper_named_read_passes(void) {
    CHECK_EQ(io_hits("static int read(const Fs &t, std::string &out) {\n    return 0;\n}\n"
                     "void t(void) { assert(read(table, out) == 0); }\n"),
             0);
}

static void test_a_local_lambda_named_read_passes(void) {
    CHECK_EQ(io_hits("void t() { const auto read = [&] { return 1; };\n auto a = read(); }\n"), 0);
}

static void test_a_local_member_named_open_passes(void) {
    CHECK_EQ(io_hits("struct S {\n    void open(int a) const {}\n    void t() { open(1); }\n};\n"),
             0);
}

static void test_a_namespaced_open_passes(void) {
    CHECK_EQ(io_hits("void t() { bodies::open(kRate); }\n"), 0);
}

static void test_a_local_helper_with_an_operation_name_passes(void) {
    CHECK_EQ(io_hits(FS "bool exists(int a) { return a; }\nvoid t() { CHECK(exists(1)); }\n"), 0);
}

static void test_an_aliased_disk_operation_is_found(void) {
    CHECK_EQ(io_hits(FS "void t() { fs::remove_all(\"/a\"); }\n"), 1);
}

static void test_a_qualified_disk_operation_is_found(void) {
    CHECK_EQ(io_hits("bool b = std::filesystem::exists(p);\n"
                     "void t() { std::filesystem::remove(p); }\n"),
             2);
}

static void test_a_directory_walk_is_found(void) {
    CHECK_EQ(io_hits(FS "void t() { for (auto &e : fs::recursive_directory_iterator(d)) {} }\n"),
             1);
}

static void test_a_using_declaration_is_found(void) {
    CHECK_EQ(io_hits("using std::filesystem::copy_file;\n"), 1);
}

static void test_operations_under_a_using_directive_are_found(void) {
    CHECK_EQ(io_hits("using namespace std::filesystem;\n"
                     "void t() { current_path(); directory_iterator it(p); }\n"),
             2);
}

static void test_an_unqualified_disk_operation_is_found(void) {
    CHECK_EQ(
        io_hits(FS "void t(const fs::path &p) { create_directories(p); if (!exists(p)) {} }\n"), 2);
}

static void test_an_alias_of_a_header_is_found(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "tests/fakes/disk.h", "namespace disk = ::std::filesystem;\n");
    fx_add(&tree, "tests/test_h.cpp", "void t() { disk::file_size(p); }\n");
    GdVec found = fx_run(CFG, &tree);
    CHECK_EQ(fx_count(&found, IO), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_descriptor_calls_are_found(void) {
    CHECK_EQ(io_hits("void t() { int fd = open(\"a\", 0);\n    while (read(fd, &c, 1) > 0) {}\n"
                     "    if (n > write(fd, &c, 1)) {} std::fopen(\"a\", \"r\"); }\n"),
             4);
}

static void test_a_global_call_beside_a_local_helper_is_found(void) {
    CHECK_EQ(io_hits("int read(int a) { return a; }\nvoid t() { ::read(fd, &c, 1); }\n"), 1);
}

static void test_a_file_stream_of_a_path_is_found(void) {
    CHECK_EQ(io_hits("std::ifstream in(std::filesystem::path(a));\n"), 1);
}

static void test_a_pure_c_header_passes(void) {
    Case given = {"include/a.h", "#include <stddef.h>\n/* class A { */\nint a;\n"};
    CHECK_EQ(count(given, HEADER), 0);
}

static void test_a_cpp_guard_is_found(void) {
    Case given = {"include/a.h", "#ifdef __cplusplus\n#endif\n"};
    CHECK_EQ(count(given, HEADER), 1);
}

static void test_an_extern_c_block_is_found(void) {
    CHECK_EQ(count((Case){"a.h", "extern \"C\" {\n}\n"}, HEADER), 1);
}

static void test_a_class_is_found(void) {
    CHECK_EQ(count((Case){"a.h", "class Widget : Base {};\n"}, HEADER), 1);
}

static void test_a_template_is_found(void) {
    CHECK_EQ(count((Case){"a.h", "template <typename T> T f(T a);\n"}, HEADER), 1);
}

static void test_a_cpp_include_is_found(void) {
    CHECK_EQ(count((Case){"a.h", "#include <vector>\n"}, HEADER), 1);
}

static void test_a_cpp_header_file_is_found(void) {
    CHECK_EQ(count((Case){"a.hpp", "int a;\n"}, HEADER), 1);
}

static void test_the_cpp_profile_keeps_its_headers(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "a.hpp", "int a;\n");
    GdVec found = fx_run("root = .\nprofile = cpp\nboundary_marker = m\nbaseline = b\n"
                         "clean_dirs = src\nchecks = quality.c23-header\n",
                         &tree);
    CHECK_EQ(fx_count_prefix(&found, ""), 0);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

static void test_a_script_file_is_found(void) {
    CHECK_EQ(count((Case){"tools/gen.PY", "x = 1\n"}, STRAY), 1);
}

static void test_a_shell_file_passes(void) {
    CHECK_EQ(count((Case){"ci/build.sh", "set -e\n"}, STRAY), 0);
}

static void test_one_rule_id_selects_that_rule_alone(void) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, "tools/gen.py", "x = 1\n");
    GdVec found = fx_run(FX_CFG_CORE "checks = quality.stray-language\n", &tree);
    CHECK_EQ(fx_count_prefix(&found, "quality."), 1);
    gd_vec_free(&found);
    gd_tree_free(&tree);
}

int main(void) {
    test_begin();
    test_all_gcc_flags_pass();
    test_msvc_flags_pass();
    test_a_missing_flag_is_found();
    test_a_flag_in_a_comment_does_not_count();
    test_no_cmake_file_is_found();
    test_a_full_tidy_config_passes();
    test_a_missing_tidy_config_is_found();
    test_tidy_without_checks_is_found();
    test_tidy_that_keeps_warnings_is_found();
    test_both_sanitizers_run_in_ci_pass();
    test_a_preset_named_ubsan_passes();
    test_no_undefined_preset_is_found();
    test_no_address_preset_is_found();
    test_no_ci_run_is_found();
    test_a_listed_matrix_preset_passes();
    test_a_block_list_matrix_preset_passes();
    test_an_included_matrix_preset_passes();
    test_a_matrix_without_the_preset_is_found();
    test_an_excluded_matrix_preset_is_found();
    test_a_commented_matrix_preset_is_found();
    test_a_preset_outside_the_matrix_is_found();
    test_a_matrix_preset_that_no_step_reads_is_found();
    test_a_matrix_preset_read_by_another_job_is_found();
    test_a_test_that_opens_a_file_is_found();
    test_a_colocated_test_is_judged();
    test_a_file_stream_include_is_found();
    test_a_standard_clock_is_found();
    test_a_member_call_passes();
    test_a_call_in_a_text_passes();
    test_a_host_seam_is_no_unit_test();
    test_pure_path_values_pass();
    test_a_variable_with_an_operation_name_passes();
    test_a_local_helper_named_read_passes();
    test_a_local_lambda_named_read_passes();
    test_a_local_member_named_open_passes();
    test_a_namespaced_open_passes();
    test_a_local_helper_with_an_operation_name_passes();
    test_an_aliased_disk_operation_is_found();
    test_a_qualified_disk_operation_is_found();
    test_a_directory_walk_is_found();
    test_a_using_declaration_is_found();
    test_operations_under_a_using_directive_are_found();
    test_an_unqualified_disk_operation_is_found();
    test_an_alias_of_a_header_is_found();
    test_descriptor_calls_are_found();
    test_a_global_call_beside_a_local_helper_is_found();
    test_a_file_stream_of_a_path_is_found();
    test_a_pure_c_header_passes();
    test_a_cpp_guard_is_found();
    test_an_extern_c_block_is_found();
    test_a_class_is_found();
    test_a_template_is_found();
    test_a_cpp_include_is_found();
    test_a_cpp_header_file_is_found();
    test_the_cpp_profile_keeps_its_headers();
    test_a_script_file_is_found();
    test_a_shell_file_passes();
    test_one_rule_id_selects_that_rule_alone();
    return test_finish();
}
