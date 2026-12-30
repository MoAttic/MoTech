#include <limits.h>
#include <stdint.h>

#include "check.h"
#include "motech/console.h"
#include "test_cvars.h"

typedef struct Capture {
    char text[1024];
    int calls;
    int argc;
    char args[8][32];
} Capture;

static void on_output(void *user, const char *text) {
    Capture *c = (Capture *)user;
    test_append(c->text, sizeof(c->text), text);
    test_append(c->text, sizeof(c->text), "\n");
}

static void record(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)con;
    Capture *c = (Capture *)user;
    c->calls++;
    c->argc = argc;
    for (int i = 0; i < argc && i < 8; i++) {
        test_format(c->args[i], sizeof(c->args[i]), "%s", argv[i]);
    }
}

static void say(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)user;
    (void)argc;
    (void)argv;
    motech_console_print(con, "said");
}

static int script_reader([[maybe_unused]] void *user, const char *path, char **text) {
    if (strcmp(path, "data/a.cfg") == 0) {
        *text = strdup("echo from script");
    } else if (strcmp(path, "data/loop.cfg") == 0) {
        *text = strdup("exec data/loop.cfg");
    } else {
        return MOTECH_ERR_NOT_FOUND;
    }
    return *text ? MOTECH_OK : MOTECH_ERR_NOMEM;
}

/* Every script runs itself three times, which the depth limit alone lets grow to thousands. */
static int fan_reader(void *user, const char *path, char **text) {
    (void)path;
    (*(size_t *)user)++;
    *text = strdup("exec fan; exec fan; exec fan");
    return *text ? MOTECH_OK : MOTECH_ERR_NOMEM;
}

static void test_exec_budget(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    size_t reads = 0;
    motech_console_set_reader(con, fan_reader, &reads);
    CHECK_EQ(motech_console_exec(con, "exec fan; set after 1"), MOTECH_OK);
    CHECK_EQ(reads, MOTECH_CONSOLE_EXEC_MAX);
    CHECK(motech_cvar_find(cvars, "after") != nullptr);
    CHECK_STR(motech_console_log_line(con, motech_console_log_count(con) - 1),
              "exec: too many scripts in one run");
    /* the next top level run has the whole budget again */
    CHECK_EQ(motech_console_exec(con, "exec fan"), MOTECH_OK);
    CHECK_EQ(reads, 2 * MOTECH_CONSOLE_EXEC_MAX);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* The line editor works on whole UTF-8 characters, and a NaN key value presses nothing. */
static void test_editor_edges(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_console_input_text(con, "a\xc3\xbc\xe2\x82\xac\xf0\x9f\x98\x80");
    static const char *const after[] = {"a\xc3\xbc\xe2\x82\xac", "a\xc3\xbc", "a", "", ""};
    for (size_t i = 0; i < sizeof(after) / sizeof(after[0]); i++) {
        motech_console_input_backspace(con);
        CHECK_STR(motech_console_input_line(con), after[i]);
    }
    /* stray continuation bytes go, the plain character in front of them stays */
    motech_console_input_text(con, "a\x80\x80");
    motech_console_input_backspace(con);
    CHECK_STR(motech_console_input_line(con), "a");
    motech_console_input_backspace(con);

    /* a character that the line limit would cut is dropped as a whole */
    char fill[MOTECH_CONSOLE_LINE_MAX];
    memset(fill, 'x', sizeof(fill));
    fill[MOTECH_CONSOLE_LINE_MAX - 4] = 0;
    motech_console_input_text(con, fill);
    motech_console_input_text(con, "\xf0\x9f\x98\x80");
    CHECK_EQ(strlen(motech_console_input_line(con)), MOTECH_CONSOLE_LINE_MAX - 4);
    motech_console_input_text(con, "yz\xc3\xbc");
    CHECK_EQ(strlen(motech_console_input_line(con)), MOTECH_CONSOLE_LINE_MAX - 2);
    motech_console_input_text(con, "w");
    CHECK_EQ(strlen(motech_console_input_line(con)), MOTECH_CONSOLE_LINE_MAX - 1);

    MoTechInputEvent tog = {
        MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, MOTECH_CONSOLE_TOGGLE_CODE, NAN, 0, 0};
    CHECK(motech_console_handle_input(con, &tog));
    CHECK(!motech_console_is_open(con));
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* A full line takes nothing more, and stray continuation bytes erase nothing. */
static void test_full_line(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    char fill[MOTECH_CONSOLE_LINE_MAX];
    memset(fill, 'x', sizeof(fill));
    fill[MOTECH_CONSOLE_LINE_MAX - 3] = 0;
    motech_console_input_text(con, fill);
    motech_console_input_text(con, "\xc3\xbc");
    motech_console_input_text(con, "\x80\x80");
    CHECK_EQ(strlen(motech_console_input_line(con)), MOTECH_CONSOLE_LINE_MAX - 1);
    CHECK_STR(motech_console_input_line(con) + MOTECH_CONSOLE_LINE_MAX - 3, "\xc3\xbc");
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

static void keep_printed(void *user, const char *text) {
    test_format((char *)user, MOTECH_CONSOLE_LINE_MAX, "%s", text);
}

/* Printing the oldest line of a full log drops that line while it is still being printed. */
static void test_print_own_log_line(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_console_log(con, "oldest");
    for (size_t i = 1; i < MOTECH_CONSOLE_LOG_LINES; i++) {
        motech_console_log(con, "x");
    }
    char seen[MOTECH_CONSOLE_LINE_MAX] = "";
    motech_console_set_output(con, keep_printed, seen);
    motech_console_print(con, motech_console_log_line(con, 0));
    CHECK_STR(seen, "oldest");
    CHECK_STR(motech_console_log_line(con, MOTECH_CONSOLE_LOG_LINES - 1), "oldest");
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* The newest line of the log, or "" when the log is empty. */
static const char *newest(const MoTechConsole *con) {
    const size_t n = motech_console_log_count(con);
    return n > 0 ? motech_console_log_line(con, n - 1) : "";
}

static int broken_reader([[maybe_unused]] void *user, [[maybe_unused]] const char *path,
                         [[maybe_unused]] char **text) {
    return MOTECH_ERR_IO;
}

/* Every built in answers bad input with one exact line and changes no cvar. */
static void test_builtin_refusals(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_cvar_register(cvars, "lock", "1", MOTECH_CVAR_READONLY);
    motech_console_set_reader(con, broken_reader, nullptr);
    static const struct {
        const char *run;
        const char *says;
    } cases[] = {
        {"set", "usage: set <name> <value>"},
        {"set a b c", "usage: set <name> <value>"},
        {"set \"bad name\" 1", "cannot create cvar"},
        {"set lock 2", "read only"},
        {"get", "usage: get <name>"},
        {"get nope", "unknown cvar \"nope\""},
        {"toggle", "usage: toggle <name>"},
        {"toggle nope", "unknown cvar"},
        {"toggle lock", "read only"},
        {"exec", "usage: exec <path>"},
        {"exec gone.cfg", "exec: cannot read \"gone.cfg\": io error"},
        {"help nope", "no help for \"nope\""},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        motech_console_log_clear(con);
        CHECK_EQ(motech_console_exec(con, cases[i].run), MOTECH_OK);
        CHECK_EQ(motech_console_log_count(con), 1u);
        CHECK_STR(newest(con), cases[i].says);
    }
    CHECK_EQ(motech_cvar_count(cvars), 1u);
    CHECK_STR(test_cvar(cvars, "lock")->string, "1");
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* The listing commands print every entry and then the exact count. */
static void test_listings(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_cvar_register(cvars, "zoom", "37", 0);
    motech_cvar_register(cvars, "lock", "984", MOTECH_CVAR_READONLY);
    CHECK_EQ(motech_console_exec(con, "cvarlist"), MOTECH_OK);
    CHECK_EQ(motech_console_log_count(con), 3u);
    CHECK_STR(motech_console_log_line(con, 0), "zoom \"37\" (default \"37\")");
    CHECK_STR(motech_console_log_line(con, 1), "lock \"984\" (default \"984\") readonly");
    CHECK_STR(newest(con), "2 cvars");

    static const char *const lists[] = {"cmdlist", "help"};
    for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
        motech_console_log_clear(con);
        CHECK_EQ(motech_console_exec(con, lists[i]), MOTECH_OK);
        CHECK_EQ(motech_console_log_count(con), motech_console_command_count(con) + 1);
        CHECK_STR(newest(con), "10 commands");
    }
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* History keeps the newest lines in order once its ring wraps, and nothing reads past an end. */
static void test_history_ring(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    constexpr size_t extra = 3;
    for (size_t i = 0; i < MOTECH_CONSOLE_HISTORY_LINES + extra; i++) {
        char line[32];
        test_format(line, sizeof(line), "echo %zu", i);
        motech_console_input_text(con, line);
        CHECK_EQ(motech_console_submit(con), MOTECH_OK);
    }
    CHECK_EQ(motech_console_history_count(con), MOTECH_CONSOLE_HISTORY_LINES);
    CHECK_STR(motech_console_history_line(con, 0), "echo 3");
    CHECK_STR(motech_console_history_line(con, MOTECH_CONSOLE_HISTORY_LINES - 1), "echo 66");
    CHECK(motech_console_history_line(con, MOTECH_CONSOLE_HISTORY_LINES) == nullptr);
    CHECK(motech_console_history_line(con, SIZE_MAX) == nullptr);
    CHECK(motech_console_log_line(con, SIZE_MAX) == nullptr);
    motech_console_log_clear(con);
    CHECK_EQ(motech_console_exec(con, "history"), MOTECH_OK);
    CHECK_EQ(motech_console_log_count(con), MOTECH_CONSOLE_HISTORY_LINES);
    CHECK_STR(motech_console_log_line(con, 0), "1  echo 3");
    CHECK_STR(newest(con), "64  echo 66");

    CHECK_EQ(motech_console_log_count(nullptr), 0u);
    CHECK_EQ(motech_console_history_count(nullptr), 0u);
    CHECK_STR(motech_console_input_line(nullptr), "");
    CHECK_EQ(motech_console_submit(nullptr), MOTECH_ERR_INVALID);
    CHECK(!motech_console_is_open(nullptr));
    CHECK(!motech_console_handle_input(con, nullptr));
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* Broken quoting and very long statements are read without running past their end. */
static void test_hostile_scripts(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    static const char *const broken[] = {"\"", "\"\"\"", "set a \"open; set b 1", ";;;\n\n",
                                         "//", "/",      "echo \\\" \\\\"};
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        (void)motech_console_exec(con, broken[i]);
    }
    const MoTechCvar *a = motech_cvar_find(cvars, "a");
    CHECK(a != nullptr && strcmp(a->string, "open; set b 1") == 0);
    CHECK(motech_cvar_find(cvars, "b") == nullptr);
    static char huge[8192];
    memset(huge, 'a', sizeof(huge) - 1);
    CHECK_EQ(motech_console_exec(con, huge), MOTECH_ERR_NOT_FOUND);
    static const char opened[] = "echo \"";
    memcpy(huge, opened, sizeof(opened) - 1);
    CHECK_EQ(motech_console_exec(con, huge), MOTECH_OK);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

static void submit(MoTechConsole *con, const char *line) {
    motech_console_input_text(con, line);
    CHECK_EQ(motech_console_submit(con), MOTECH_OK);
}

/* A submitted line stands in the log and in the sink above what it prints. */
static void test_command_echo(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    Capture cap;
    memset(&cap, 0, sizeof(cap));
    motech_console_set_output(con, on_output, &cap);
    submit(con, "echo one; echo two");
    CHECK_EQ(motech_console_log_count(con), 3u);
    CHECK_STR(motech_console_log_line(con, 0), "> echo one; echo two");
    CHECK_STR(motech_console_log_line(con, 1), "one");
    CHECK_STR(motech_console_log_line(con, 2), "two");
    CHECK_STR(cap.text, "> echo one; echo two\none\ntwo\n");
    CHECK(motech_console_log_is_command(con, 0));
    CHECK(!motech_console_log_is_command(con, 1));
    CHECK(!motech_console_log_is_command(con, 3));
    CHECK(!motech_console_log_is_command(nullptr, 0));

    /* output that looks like an echo is output, and a line run by the game is not echoed */
    CHECK_EQ(motech_console_exec(con, "echo \"> echo\""), MOTECH_OK);
    CHECK_STR(newest(con), "> echo");
    CHECK(!motech_console_log_is_command(con, motech_console_log_count(con) - 1));

    /* an empty line prints nothing, and the log is empty behind clear */
    size_t lines = motech_console_log_count(con);
    CHECK_EQ(motech_console_submit(con), MOTECH_OK);
    CHECK_EQ(motech_console_log_count(con), lines);
    submit(con, "clear");
    CHECK_EQ(motech_console_log_count(con), 0u);

    /* the mark of a command goes when the ring reuses its slot */
    submit(con, "echo");
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES; i++) {
        motech_console_print(con, "output");
    }
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES; i++) {
        CHECK(!motech_console_log_is_command(con, i));
    }

    /* the longest line is echoed whole */
    char fill[MOTECH_CONSOLE_LINE_MAX];
    memset(fill, 'x', sizeof(fill) - 1);
    fill[sizeof(fill) - 1] = 0;
    motech_console_set_output(con, nullptr, nullptr);
    motech_console_input_text(con, fill);
    CHECK_EQ(motech_console_submit(con), MOTECH_ERR_NOT_FOUND);
    const char *echo = motech_console_log_line(con, motech_console_log_count(con) - 2);
    CHECK_EQ(strlen(echo), strlen(MOTECH_CONSOLE_PROMPT) + strlen(fill));
    CHECK_STR(echo + strlen(MOTECH_CONSOLE_PROMPT), fill);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* The recall walks to the oldest line and back to what was typed before it. */
static void test_history_recall(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_console_input_text(con, "draft");
    motech_console_history_previous(con); /* no history yet */
    motech_console_history_next(con);
    CHECK_STR(motech_console_input_line(con), "draft");
    motech_console_set_open(con, false);

    submit(con, "echo 1");
    submit(con, "echo 2");
    submit(con, "echo 3");
    motech_console_input_text(con, "echo dra");
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_HOME);
    motech_console_history_next(con); /* nothing recalled, so the cursor stays too */
    CHECK_EQ(motech_console_input_cursor(con), 0u);
    static const char *const older[] = {"echo 3", "echo 2", "echo 1", "echo 1"};
    for (size_t i = 0; i < sizeof(older) / sizeof(older[0]); i++) {
        motech_console_history_previous(con);
        CHECK_STR(motech_console_input_line(con), older[i]);
        CHECK_EQ(motech_console_input_cursor(con), strlen(older[i]));
    }
    static const char *const newer[] = {"echo 2", "echo 3", "echo dra", "echo dra"};
    for (size_t i = 0; i < sizeof(newer) / sizeof(newer[0]); i++) {
        motech_console_history_next(con);
        CHECK_STR(motech_console_input_line(con), newer[i]);
    }
    motech_console_input_text(con, "ft");
    CHECK_STR(motech_console_input_line(con), "echo draft");

    /* an edited recall runs as edited, leaves the history line alone and drops the draft */
    motech_console_history_previous(con);
    motech_console_history_previous(con);
    submit(con, "0");
    CHECK_STR(newest(con), "20");
    CHECK_STR(motech_console_history_line(con, 1), "echo 2");
    CHECK_STR(motech_console_history_line(con, 3), "echo 20");
    motech_console_history_next(con);
    CHECK_STR(motech_console_input_line(con), "");
    motech_console_history_previous(con);
    CHECK_STR(motech_console_input_line(con), "echo 20");

    /* closing drops the recall */
    motech_console_set_open(con, false);
    CHECK_STR(motech_console_input_line(con), "");
    motech_console_history_next(con);
    CHECK_STR(motech_console_input_line(con), "");

    /* the oldest line of a wrapped ring is the last one recalled */
    for (size_t i = 0; i < MOTECH_CONSOLE_HISTORY_LINES + 2; i++) {
        char line[32];
        test_format(line, sizeof(line), "echo n%zu", i);
        submit(con, line);
    }
    for (size_t i = 0; i < MOTECH_CONSOLE_HISTORY_LINES + 5; i++) {
        motech_console_history_previous(con);
    }
    CHECK_STR(motech_console_input_line(con), "echo n2");
    motech_console_history_previous(nullptr);
    motech_console_history_next(nullptr);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* The cursor steps over whole characters, and text and both erase keys work where it stands. */
static void test_cursor_editing(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_console_input_text(con, "mp 1");
    CHECK_EQ(motech_console_input_cursor(con), 4u);
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_RIGHT);
    CHECK_EQ(motech_console_input_cursor(con), 4u);
    motech_console_input_delete(con);
    CHECK_STR(motech_console_input_line(con), "mp 1");
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_HOME);
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_LEFT);
    motech_console_input_backspace(con);
    CHECK_EQ(motech_console_input_cursor(con), 0u);
    CHECK_STR(motech_console_input_line(con), "mp 1");
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_RIGHT);
    motech_console_input_text(con, "a");
    CHECK_STR(motech_console_input_line(con), "map 1");
    CHECK_EQ(motech_console_input_cursor(con), 2u);
    motech_console_input_delete(con);
    CHECK_STR(motech_console_input_line(con), "ma 1");
    motech_console_input_backspace(con);
    CHECK_STR(motech_console_input_line(con), "m 1");
    CHECK_EQ(motech_console_input_cursor(con), 1u);
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_END);
    motech_console_input_text(con, "2");
    CHECK_STR(motech_console_input_line(con), "m 12");
    MoTechConsoleMove none;
    memset(&none, 0, sizeof none); /* no move has the number 0 */
    motech_console_input_move(con, none);
    CHECK_EQ(motech_console_input_cursor(con), 4u);
    motech_console_set_open(con, false);
    CHECK_EQ(motech_console_input_cursor(con), 0u);

    /* characters of one, two, three and four bytes */
    motech_console_input_text(con, "a\xc3\xbc\xe2\x82\xac\xf0\x9f\x98\x80");
    static const size_t stops[] = {6, 3, 1, 0, 0};
    for (size_t i = 0; i < sizeof(stops) / sizeof(stops[0]); i++) {
        motech_console_input_move(con, MOTECH_CONSOLE_MOVE_LEFT);
        CHECK_EQ(motech_console_input_cursor(con), stops[i]);
    }
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_RIGHT);
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_RIGHT);
    CHECK_EQ(motech_console_input_cursor(con), 3u);
    motech_console_input_delete(con);
    CHECK_STR(motech_console_input_line(con), "a\xc3\xbc\xf0\x9f\x98\x80");
    motech_console_input_backspace(con);
    CHECK_STR(motech_console_input_line(con), "a\xf0\x9f\x98\x80");
    motech_console_set_open(con, false);

    /* a full line takes nothing more at the cursor and keeps its end */
    char fill[MOTECH_CONSOLE_LINE_MAX];
    memset(fill, 'x', sizeof(fill) - 1);
    fill[sizeof(fill) - 1] = 0;
    motech_console_input_text(con, fill);
    motech_console_input_move(con, MOTECH_CONSOLE_MOVE_HOME);
    motech_console_input_text(con, "y");
    CHECK_STR(motech_console_input_line(con), fill);
    motech_console_input_delete(con);
    motech_console_input_text(con, "yz");
    CHECK_EQ(motech_console_input_line(con)[0], 'y');
    CHECK_EQ(motech_console_input_line(con)[1], 'x');
    CHECK_EQ(strlen(motech_console_input_line(con)), MOTECH_CONSOLE_LINE_MAX - 1);

    motech_console_input_delete(nullptr);
    motech_console_input_move(nullptr, MOTECH_CONSOLE_MOVE_LEFT);
    CHECK_EQ(motech_console_input_cursor(nullptr), 0u);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

/* The view scrolls between the oldest page and the newest line, and output does not move it. */
static void test_scrollback(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    motech_console_scroll(con, 5);
    CHECK_EQ(motech_console_scroll_offset(con), 0u); /* an empty log */
    for (int i = 0; i < 20; i++) {
        motech_console_print(con, "line");
    }
    motech_console_scroll(con, PTRDIFF_MAX);
    CHECK_EQ(motech_console_scroll_offset(con), 19u); /* no view yet, so one line of it */
    motech_console_set_view(con, 5, 6);
    CHECK_EQ(motech_console_scroll_offset(con), 14u);
    motech_console_scroll(con, PTRDIFF_MIN);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);

    motech_console_scroll(con, 3);
    motech_console_scroll(con, -1);
    CHECK_EQ(motech_console_scroll_offset(con), 2u);
    motech_console_scroll_pages(con, 1);
    CHECK_EQ(motech_console_scroll_offset(con), 6u); /* a page keeps one line in sight */
    motech_console_scroll_pages(con, -1);
    CHECK_EQ(motech_console_scroll_offset(con), 2u);
    motech_console_scroll_pages(con, INT_MAX);
    CHECK_EQ(motech_console_scroll_offset(con), 14u);
    motech_console_scroll_pages(con, INT_MIN);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);
    motech_console_print(con, "newest");
    CHECK_EQ(motech_console_scroll_offset(con), 0u); /* at the newest line it follows the output */

    /* scrolled back, the view stays on its lines while output arrives */
    motech_console_scroll(con, 1);
    motech_console_print(con, "later");
    CHECK_EQ(motech_console_scroll_offset(con), 2u);
    CHECK_STR(motech_console_log_line(con, motech_console_log_count(con) - 1 - 2), "line");
    /* until the ring drops them, when it stands on the oldest page */
    for (size_t i = 0; i < 2 * MOTECH_CONSOLE_LOG_LINES; i++) {
        motech_console_print(con, "flood");
    }
    CHECK_EQ(motech_console_scroll_offset(con), MOTECH_CONSOLE_LOG_LINES - 6);

    submit(con, "echo hi"); /* a submit returns to the newest line, an empty one too */
    CHECK_EQ(motech_console_scroll_offset(con), 0u);
    motech_console_scroll(con, 4);
    CHECK_EQ(motech_console_submit(con), MOTECH_OK);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);
    motech_console_scroll(con, 4);
    motech_console_set_open(con, false);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);
    motech_console_scroll(con, 4);
    motech_console_log_clear(con);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);

    /* a view of nothing counts as one line, and a log shorter than the view does not scroll */
    motech_console_print(con, "a");
    motech_console_print(con, "b");
    motech_console_set_view(con, 0, 0);
    motech_console_scroll_pages(con, 1);
    CHECK_EQ(motech_console_scroll_offset(con), 1u);
    motech_console_set_view(con, SIZE_MAX, SIZE_MAX);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);
    motech_console_scroll_pages(con, 1);
    CHECK_EQ(motech_console_scroll_offset(con), 0u);

    motech_console_set_view(nullptr, 1, 1);
    motech_console_scroll(nullptr, 1);
    motech_console_scroll_pages(nullptr, 1);
    CHECK_EQ(motech_console_scroll_offset(nullptr), 0u);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
}

int main(void) {
    test_begin();
    test_command_echo();
    test_history_recall();
    test_cursor_editing();
    test_scrollback();
    test_builtin_refusals();
    test_listings();
    test_history_ring();
    test_editor_edges();
    test_full_line();
    test_print_own_log_line();
    test_hostile_scripts();
    test_exec_budget();
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    CHECK(con != nullptr);
    CHECK(motech_console_create(nullptr) == nullptr);
    Capture cap;
    memset(&cap, 0, sizeof(cap));
    motech_console_set_output(con, on_output, &cap);

    /* register and dispatch */
    CHECK_EQ(motech_console_register(con, "rec", record, &cap, "records"), MOTECH_OK);
    CHECK_EQ(motech_console_register(con, "REC", record, &cap, ""), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_console_register(con, "bad name", record, &cap, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_console_register(con, "+", record, &cap, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_console_register(con, "++a", record, &cap, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_console_register(con, "nofn", nullptr, &cap, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_console_register(con, "+a", record, &cap, "held"), MOTECH_OK);
    CHECK_EQ(motech_console_register(con, "-a", record, &cap, "release"), MOTECH_OK);
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "+a; -a"), MOTECH_OK);
    CHECK_EQ(cap.calls, 2);
    cap.calls = 0;
    CHECK_EQ(motech_console_unregister(con, "+a"), MOTECH_OK);
    CHECK_EQ(motech_console_unregister(con, "-a"), MOTECH_OK);
    CHECK(motech_console_has_command(con, "Rec"));
    CHECK_STR(motech_console_help(con, "rec"), "records");
    CHECK(motech_console_help(con, "nothing") == nullptr);
    CHECK_EQ(motech_console_command_count(con), 11u); /* ten built ins and rec */

    CHECK_EQ(motech_console_exec(con, "rec one two"), MOTECH_OK);
    CHECK_EQ(cap.calls, 1);
    CHECK_EQ(cap.argc, 3);
    CHECK_STR(cap.args[0], "rec");
    CHECK_STR(cap.args[1], "one");
    CHECK_STR(cap.args[2], "two");

    /* quotes, separators, comments */
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "rec \"a b  c\" d; rec x\nrec y // rec z\n  rec w"),
             MOTECH_OK);
    CHECK_EQ(cap.calls, 4);
    CHECK_STR(cap.args[0], "rec");
    CHECK_STR(cap.args[1], "w");
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "rec \"a b  c\" d"), MOTECH_OK);
    CHECK_EQ(cap.argc, 3);
    CHECK_STR(cap.args[1], "a b  c");
    CHECK_STR(cap.args[2], "d");
    CHECK_EQ(motech_console_exec(con, "rec \"\" tail"), MOTECH_OK);
    CHECK_EQ(cap.argc, 3);
    CHECK_STR(cap.args[1], "");
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "   \n ; ;// only a comment"), MOTECH_OK);
    CHECK_EQ(cap.calls, 0);
    CHECK_EQ(motech_console_exec(con, "rec a;rec b"), MOTECH_OK);
    CHECK_EQ(cap.calls, 2);

    /* 32 words run, one more refuses the statement and the next one still runs */
    char many[128] = "rec";
    for (int i = 1; i < 32; i++) {
        test_append(many, sizeof(many), " w");
    }
    CHECK_EQ(motech_console_exec(con, many), MOTECH_OK);
    CHECK_EQ(cap.argc, 32);
    test_append(many, sizeof(many), " w; rec after");
    cap.calls = 0;
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, many), MOTECH_ERR_INVALID);
    CHECK_EQ(cap.calls, 1);
    CHECK_STR(cap.args[1], "after");
    CHECK(strstr(cap.text, "at most 32 words") != nullptr);
    CHECK_EQ(motech_console_exec(con, "\vrec a\f\"open"), MOTECH_OK);
    CHECK_EQ(cap.argc, 3);
    CHECK_STR(cap.args[0], "rec");
    CHECK_STR(cap.args[2], "open");

    /* echo and set */
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, "echo hello   \"big world\""), MOTECH_OK);
    CHECK_STR(cap.text, "hello big world\n");
    CHECK_EQ(motech_console_exec(con, "set volume 7"), MOTECH_OK);
    CHECK_STR(test_cvar(cvars, "volume")->string, "7");
    CHECK_EQ(motech_console_exec(con, "set volume 9"), MOTECH_OK);
    CHECK_EQ(test_cvar(cvars, "volume")->integer, 9);
    cap.text[0] = 0;
    motech_console_exec(con, "set volume");
    CHECK(strstr(cap.text, "usage") != nullptr);

    /* a cvar name alone prints, with a value sets */
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, "VOLUME"), MOTECH_OK);
    CHECK(strstr(cap.text, "\"volume\" is \"9\"") != nullptr);
    CHECK_EQ(motech_console_exec(con, "volume 3"), MOTECH_OK);
    CHECK_EQ(test_cvar(cvars, "volume")->integer, 3);

    /* read only cvars refuse */
    motech_cvar_register(cvars, "locked", "1", MOTECH_CVAR_READONLY);
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, "locked 2"), MOTECH_ERR_READONLY);
    CHECK_STR(test_cvar(cvars, "locked")->string, "1");
    CHECK(strstr(cap.text, "read only") != nullptr);

    /* unknown names report, later statements still run, first error is returned */
    cap.text[0] = 0;
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "nosuch; rec ok; locked 5"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(cap.calls, 1);
    CHECK(strstr(cap.text, "unknown command \"nosuch\"") != nullptr);

    /* a command may print through the console */
    motech_console_register(con, "say", say, nullptr, nullptr);
    cap.text[0] = 0;
    motech_console_exec(con, "say");
    CHECK_STR(cap.text, "said\n");

    /* unregister */
    CHECK_EQ(motech_console_unregister(con, "rec"), MOTECH_OK);
    CHECK_EQ(motech_console_unregister(con, "rec"), MOTECH_ERR_NOT_FOUND);
    CHECK(!motech_console_has_command(con, "rec"));
    CHECK(motech_console_has_command(con, "say"));
    CHECK_EQ(motech_console_exec(con, "rec a"), MOTECH_ERR_NOT_FOUND);

    /* growth past the initial capacity */
    for (int i = 0; i < 40; i++) {
        char n[16];
        test_format(n, sizeof(n), "cmd%d", i);
        CHECK_EQ(motech_console_register(con, n, record, &cap, nullptr), MOTECH_OK);
    }
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "cmd39"), MOTECH_OK);
    CHECK_EQ(cap.calls, 1);

    CHECK_EQ(motech_console_exec(con, nullptr), MOTECH_ERR_INVALID);

    /* built ins: from here on read the log ring instead of the sink */
    motech_console_set_output(con, nullptr, nullptr);
    CHECK(motech_console_is_complete(con));
    motech_console_log_clear(con);
    CHECK_EQ(motech_console_exec(con, "set vol 5; get vol"), MOTECH_OK);
    CHECK_STR(motech_console_log_line(con, 0), "vol = 5");
    CHECK_EQ(motech_console_log_count(con), 1u);
    CHECK_EQ(motech_console_exec(con, "toggle vol; toggle vol"), MOTECH_OK);
    CHECK_EQ(test_cvar(cvars, "vol")->integer, 1);
    CHECK_EQ(motech_console_exec(con, "help get"), MOTECH_OK);
    CHECK(strncmp(motech_console_log_line(con, motech_console_log_count(con) - 1), "get:", 4) == 0);
    CHECK_EQ(motech_console_exec(con, "clear"), MOTECH_OK);
    CHECK_EQ(motech_console_log_count(con), 0u);

    /* open, close and capture */
    MoTechInputEvent tick = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, 1, 1, 0, 0};
    MoTechInputEvent tog = {
        MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, MOTECH_CONSOLE_TOGGLE_CODE, 1, 0, 0};
    CHECK(!motech_console_is_open(con));
    CHECK(!motech_console_handle_input(con, &tick));
    CHECK(motech_console_handle_input(con, &tog));
    CHECK(motech_console_is_open(con));
    CHECK(motech_console_handle_input(con, &tick));
    motech_console_toggle(con);
    CHECK(!motech_console_is_open(con));

    /* another toggle key takes over, and the old one is a plain key again */
    MoTechInputSource pad = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_BUTTON, 6};
    MoTechInputEvent pad_down = {MOTECH_INPUT_BUTTON, MOTECH_DEVICE_GAMEPAD, 6, 1, 0, 0};
    motech_console_set_toggle_source(con, pad);
    CHECK(!motech_console_handle_input(con, &tog));
    CHECK(!motech_console_is_open(con));
    CHECK(motech_console_handle_input(con, &pad_down));
    CHECK(motech_console_is_open(con));
    CHECK(motech_console_handle_input(con, &pad_down));
    CHECK(!motech_console_is_open(con));
    motech_console_set_toggle_source(nullptr, pad);

    /* line editor and history */
    motech_console_input_text(con, "echo hi");
    CHECK_EQ(motech_console_submit(con), MOTECH_OK);
    CHECK_EQ(motech_console_history_count(con), 1u);
    CHECK_STR(motech_console_history_line(con, 0), "echo hi");
    CHECK_EQ(motech_console_submit(con), MOTECH_OK); /* empty line is ignored */
    CHECK_EQ(motech_console_history_count(con), 1u);

    /* exec needs a reader and stops at the nesting limit */
    CHECK_EQ(motech_console_exec(con, "exec data/a.cfg"), MOTECH_OK);
    CHECK_STR(motech_console_log_line(con, motech_console_log_count(con) - 1),
              "exec: no script reader");
    motech_console_set_reader(con, script_reader, nullptr);
    CHECK_EQ(motech_console_exec(con, "exec data/a.cfg"), MOTECH_OK);
    CHECK_STR(motech_console_log_line(con, motech_console_log_count(con) - 1), "from script");
    CHECK_EQ(motech_console_exec(con, "exec data/loop.cfg"), MOTECH_OK);
    CHECK_STR(motech_console_log_line(con, motech_console_log_count(con) - 1),
              "exec: nested too deep");

    /* the log ring wraps */
    for (size_t i = 0; i < MOTECH_CONSOLE_LOG_LINES + 3; i++) {
        motech_console_log(con, "x");
    }
    CHECK_EQ(motech_console_log_count(con), MOTECH_CONSOLE_LOG_LINES);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
    return test_finish();
}
