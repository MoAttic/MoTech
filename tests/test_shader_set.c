#include "check.h"
#include "motech/shader_set.h"

/* The programs of a set with rows of one and of two, and their lines in buffers of every size. */

static const MoTechShaderRow ROWS[] = {
    {"#define SIZE 1\n", true}, {"#define SIZE 2\n", false}, {"", true}};
static const MoTechShaderSet SET = {
    .version = "#version 300 es\n", .keeps_all = "#define KEEPS 1\n", .rows = ROWS, .row_count = 3};

enum { HEAD_BYTES = 64 };

static void test_numbers(void) {
    CHECK_EQ(motech_shader_program(&SET, 0, false), 0u);
    CHECK_EQ(motech_shader_program(&SET, 0, true), 1u);
    CHECK_EQ(motech_shader_program(&SET, 1, false), 2u);
    CHECK_EQ(motech_shader_program(&SET, 1, true), 2u); /* it keeps them anyway */
    CHECK_EQ(motech_shader_program(&SET, 2, true), 5u);
    static const bool EXISTS[] = {true, true, true, false, true, true, false, false};
    size_t count = 0;
    for (size_t program = 0; program < sizeof EXISTS / sizeof EXISTS[0]; program++) {
        CHECK_EQ(motech_shader_exists(&SET, program), EXISTS[program]);
        count += EXISTS[program] ? 1 : 0;
    }
    CHECK(!motech_shader_exists(&SET, SIZE_MAX));
    CHECK_EQ(motech_shader_count(&SET), count);
    const MoTechShaderSet none = {.version = "", .keeps_all = "", .rows = ROWS};
    CHECK_EQ(motech_shader_count(&none), 0u);
    CHECK(!motech_shader_exists(&none, 0));
}

static void test_heads(void) {
    static const char *const HEADS[] = {"#version 300 es\n#define SIZE 1\n",
                                        "#version 300 es\n#define SIZE 1\n#define KEEPS 1\n",
                                        "#version 300 es\n#define SIZE 2\n",
                                        nullptr,
                                        "#version 300 es\n",
                                        "#version 300 es\n#define KEEPS 1\n"};
    for (size_t program = 0; program < sizeof HEADS / sizeof HEADS[0]; program++) {
        char head[HEAD_BYTES] = "old";
        const int rc = motech_shader_head(&SET, program, head, sizeof head);
        CHECK_EQ(rc, HEADS[program] ? MOTECH_OK : MOTECH_ERR_NOT_FOUND);
        CHECK_STR(head, HEADS[program] ? HEADS[program] : "");
    }
}

/* One byte short is refused and writes nothing past the end. */
static void test_small_buffers(void) {
    const size_t whole = strlen("#version 300 es\n#define SIZE 1\n#define KEEPS 1\n") + 1;
    for (size_t cap = 0; cap <= whole; cap++) {
        char head[HEAD_BYTES];
        memset(head, 'x', sizeof head);
        CHECK_EQ(motech_shader_head(&SET, 1, head, cap),
                 cap == whole ? MOTECH_OK : MOTECH_ERR_FULL);
        CHECK_EQ(head[cap], 'x');
        CHECK(cap == 0 || cap == whole || head[0] == 0);
    }
}

int main(void) {
    test_begin();
    test_numbers();
    test_heads();
    test_small_buffers();
    return test_finish();
}
