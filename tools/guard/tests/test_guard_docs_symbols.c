#include "gd_docs_fixture.h"

/* Parses one declaration under a docblock and checks the single symbol it names. */
static void check_symbol(const char *decl, const char *name, GdSymKind kind) {
    char text[512] = "/**\n * @behavior Does it.\n */\n";
    test_append(text, sizeof text, decl);
    GdTree tree = gd_tree_make();
    fx_add(&tree, "a.h", text);
    GdBuf desc = {.data = nullptr, .len = 0, .cap = 0};
    GdVec syms = gd_vec_make(sizeof(GdDocSym));
    gd_parse_docblocks(gd_tree_at(&tree, 0), &desc, &syms);
    CHECK_EQ((int)syms.count, 1);
    if (syms.count == 1) {
        GdDocSym *sym = gd_vec_at(&syms, 0);
        CHECK_STR(sym->name, name);
        CHECK_EQ((int)sym->kind, (int)kind);
        gd_docsym_free(sym);
    }
    gd_vec_free(&syms);
    gd_buf_free(&desc);
    gd_tree_free(&tree);
}

static void test_attributed_symbols(void) {
    check_symbol("[[deprecated(\"x\")]]\nint motech_a(void);\n", "motech_a", GD_SYM_FUNCTION);
    check_symbol("[[deprecated(\"]] f(\")]] int motech_b(void);\n", "motech_b", GD_SYM_FUNCTION);
    check_symbol("__attribute__((format(printf, 1, 2)))\nvoid motech_c(const char *f, ...);\n",
                 "motech_c", GD_SYM_FUNCTION);
    check_symbol("static\n__declspec(noinline)\nint motech_d(void);\n", "motech_d",
                 GD_SYM_FUNCTION);
    check_symbol("alignas(16) struct MoTechE {\n    int x;\n};\n", "MoTechE", GD_SYM_TYPE);
    check_symbol("struct [[deprecated(\"x\")]] MoTechF {\n    int x;\n};\n", "MoTechF",
                 GD_SYM_TYPE);
    check_symbol("[[deprecated(\n    \"long\")]]\ntypedef void (*MoTechG)(int v);\n", "MoTechG",
                 GD_SYM_TYPEDEF);
}

/* Counts the undocumented functions of a header holding this body after its module docblock. */
static int undocumented(const char *body) {
    char header[1024] = "#ifndef MOTECH_A_H\n#define MOTECH_A_H\n/**\n * @module M one.\n */\n";
    test_append(header, sizeof header, body);
    test_append(header, sizeof header, "#endif\n");
    GdTree tree = project(header);
    int count = count_rule(&tree, "docs.undocumented-symbol");
    gd_tree_free(&tree);
    return count;
}

static void test_indented_prototypes(void) {
    CHECK_EQ(undocumented("    int motech_add(int a, int b);\n"), 1);
    CHECK_EQ(undocumented("#ifdef __cplusplus\nextern \"C\" {\n#endif\n"
                          "\tint motech_add(int a, int b);\n"
                          "#ifdef __cplusplus\n}\n#endif\n"),
             1);
    CHECK_EQ(undocumented("namespace m {\n  void motech_x(void);\n}\n"), 1);
    CHECK_EQ(undocumented("static inline int\n    motech_add(int a, int b);\n"), 1);
    CHECK_EQ(undocumented("int x; int motech_add(int a, int b);\n"), 1);
    CHECK_EQ(undocumented("/**\n * A.\n * @behavior B.\n */\n"
                          "static inline int motech_add(int a, int b) {\n"
                          "    if (a) {\n        motech_log(a);\n    }\n"
                          "    return motech_sum(a, b);\n}\n"),
             0);
    CHECK_EQ(undocumented("#define MOTECH_Z(a) \\\n    motech_zone(a)\n"), 0);
    CHECK_EQ(undocumented("static const int motech_k =\n    motech_make(1);\n"), 0);
    CHECK_EQ(undocumented("static_assert(\n    motech_size(1) == 1);\n"), 0);
    CHECK_EQ(undocumented("typedef int\n    motech_fn(int);\n"), 0);
    CHECK_EQ(undocumented("struct S {\n    int (*motech_cb)(int);\n};\n"), 0);
    CHECK_EQ(undocumented("[[deprecated(\"use motech_b()\")]]\n"), 0);
}

static void test_branches_that_open_braces(void) {
    CHECK_EQ(undocumented("#ifdef A\nstruct s {\n#else\nstruct t {\n#endif\n    int x;\n};\n"
                          "void motech_x(void);\n"),
             1);
    CHECK_EQ(undocumented("#if A\nstruct s {\n#elif B\n  # ifdef C\nstruct t {\n  # else\n"
                          "struct u {\n  # endif\n#else\nstruct v {\n#endif\n    int x;\n};\n"
                          "void motech_x(void);\n"),
             1);
    CHECK_EQ(undocumented("#ifdef A\ntypedef int t;\n#else\nvoid motech_x(void);\n#endif\n"), 1);
    CHECK_EQ(undocumented("#ifdef A\nint y;\n#elifdef B\nstruct s {\n#elifndef C\n"
                          "void motech_x(void);\n#endif\n"),
             1);
    CHECK_EQ(undocumented("static int motech_k =\n#if A\n    1;\n#else\n    motech_make(0);\n"
                          "#endif\n"),
             0);
}

/* Counts one rule in a tree that also holds this second public header. */
static int second_header(const char *path, const char *body, const char *rule) {
    GdTree tree = project(HEADER);
    fx_add(&tree, path, body);
    int count = count_rule(&tree, rule);
    gd_tree_free(&tree);
    return count;
}

static void test_cpp_headers(void) {
    const char *const paths[] = {"include/motech/b.hh", "include/motech/b.hpp"};
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; i++) {
        const char *bare = "/**\n * @module M one.\n */\nint motech_b(void);\n";
        const char *untagged = "/**\n * Adds.\n */\nint motech_b(void);\n";
        CHECK_EQ(second_header(paths[i], bare, "docs.undocumented-symbol"), 1);
        CHECK_EQ(second_header(paths[i], "int x;\n", "docs.missing-module-tag"), 1);
        CHECK_EQ(second_header(paths[i], untagged, "docs.missing-behavior-tag"), 1);
    }
}

static void test_cpp_declarations(void) {
    CHECK_EQ(undocumented("template <class T = int>\nvoid motech_x(T v);\n"), 1);
    CHECK_EQ(undocumented("template <int N = (1 > 0), class T = S<int>> void motech_x(T v);\n"), 1);
    CHECK_EQ(undocumented("/**\n * A.\n * @behavior B.\n */\n"
                          "template <class T = int>\nvoid motech_x(T v);\n"),
             0);
    check_symbol("template <class T = int>\nvoid motech_h(T v);\n", "motech_h", GD_SYM_FUNCTION);
    check_symbol("template <class T>\nstruct MoTechI {\n    T x;\n};\n", "MoTechI", GD_SYM_TYPE);
    check_symbol("class MoTechJ {\n};\n", "MoTechJ", GD_SYM_TYPE);
    check_symbol("union MoTechK {\n    int a;\n};\n", "MoTechK", GD_SYM_TYPE);
    check_symbol("enum class MoTechL : int {\n    A\n};\n", "MoTechL", GD_SYM_ENUM);
    check_symbol("enum struct MoTechM {\n    A\n};\n", "MoTechM", GD_SYM_ENUM);
}

int main(void) {
    test_begin();
    test_attributed_symbols();
    test_indented_prototypes();
    test_branches_that_open_braces();
    test_cpp_headers();
    test_cpp_declarations();
    return test_finish();
}
