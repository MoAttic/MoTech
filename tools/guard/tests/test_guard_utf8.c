#include "gd_fixture.h"

/* The boundary of the UTF-8 passthrough contract. Every tree is in memory. */

#define RULE "boundary.utf8-passthrough"

static const char *const CFG = FX_CFG_BASE "utf8_owner = src/utf8.c\n";

/* Counts the findings of one source file. */
static int count(const char *path, const char *code) {
    GdTree tree = gd_tree_make();
    fx_add(&tree, path, code);
    fx_add(&tree, "base.txt", "");
    GdVec found = fx_run(CFG, &tree);
    int hits = fx_count(&found, RULE) + fx_count(&found, "config.invalid");
    gd_vec_free(&found);
    gd_tree_free(&tree);
    return hits;
}

/* Counts the findings of one source outside the contract. */
static int uses(const char *code) {
    return count("src/a.c", code);
}

static void test_a_view_built_by_hand(void) {
    CHECK_EQ(uses("void f(void) { g((MoTechUtf8){p, n}); }\n"), 1);
    CHECK_EQ(uses("MoTechUtf8 a = {p, 3};\n"), 1);
    CHECK_EQ(uses("const MoTechUtf8 all[2] = {{p, 3}};\n"), 1);
    CHECK_EQ(count("tests/a.c", "MoTechUtf8 a = {p, 3};\n"), 1);
}

static void test_a_view_that_is_only_named_passes(void) {
    CHECK_EQ(uses("MoTechUtf8 a = {};\nMoTechUtf8 b;\nsize_t n = sizeof(MoTechUtf8);\n"), 0);
    CHECK_EQ(uses("MoTechUtf8 name_of(int i) { return names[i]; }\n"), 0);
    CHECK_EQ(uses("/* MoTechUtf8 a = {p, 3}; */\nconst char *k = \"utf8_size = 1\";\n"), 0);
}

static void test_a_member_that_is_written(void) {
    CHECK_EQ(uses("void f(void) { a.utf8_size = 1; }\n"), 1);
    CHECK_EQ(uses("void f(void) { a->utf8_bytes += 1; }\n"), 1);
    CHECK_EQ(uses("void f(void) { a.utf8_size--; }\n"), 1);
    CHECK_EQ(uses("void f(void) { ++b->a.utf8_size; }\n"), 1);
}

static void test_a_member_that_is_read_passes(void) {
    CHECK_EQ(uses("bool f(void) { return a.utf8_size == 1; }\n"), 0);
    CHECK_EQ(uses("void f(void) { n = a.utf8_size; c = a.utf8_bytes[0]; }\n"), 0);
    CHECK_EQ(uses("void f(void) { memcpy(out, a.utf8_bytes, a.utf8_size); }\n"), 0);
    CHECK_EQ(uses("void f(void) { n = strlen(s); draw(a.utf8_bytes); }\n"), 0);
}

static void test_bytes_that_reach_a_c_string_call(void) {
    CHECK_EQ(uses("void f(void) { n = strlen(a.utf8_bytes); }\n"), 1);
    CHECK_EQ(uses("void f(void) { c = toupper(a->utf8_bytes[0]); }\n"), 1);
    CHECK_EQ(uses("void f(void) { strcmp((const char *)(a.utf8_bytes), s); }\n"), 1);
}

static void test_the_contract_files(void) {
    CHECK_EQ(count("src/utf8.c", "void f(void) { *o = (MoTechUtf8){.utf8_bytes = b}; }\n"), 0);
    CHECK_EQ(count("src/utf8.c", "int glyph_of(int c);\n"), 1);
    CHECK_EQ(count("src/utf8.c", "int to_pak(const char *s);\n"), 1);
    CHECK_EQ(count("src/utf8.c", "int SaveName;\n"), 1);
    CHECK_EQ(count("src/utf8.c", "/* a glyph is code of the title */\nint a;\n"), 0);
}

int main(void) {
    test_begin();
    test_a_view_built_by_hand();
    test_a_view_that_is_only_named_passes();
    test_a_member_that_is_written();
    test_a_member_that_is_read_passes();
    test_bytes_that_reach_a_c_string_call();
    test_the_contract_files();
    return test_finish();
}
