#include "check.h"
#include "motech/console.h"

typedef struct Capture {
    char text[1024];
    int calls;
    int argc;
    char args[8][32];
} Capture;

static void on_output(void *user, const char *text) {
    Capture *c = (Capture *)user;
    strcat(c->text, text);
    strcat(c->text, "\n");
}

static void record(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)con;
    Capture *c = (Capture *)user;
    c->calls++;
    c->argc = argc;
    for (int i = 0; i < argc && i < 8; i++) {
        snprintf(c->args[i], sizeof(c->args[i]), "%s", argv[i]);
    }
}

static void say(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)user;
    (void)argc;
    (void)argv;
    motech_console_print(con, "said");
}

int main(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    MoTechConsole *con = motech_console_create(cvars);
    CHECK(con != NULL);
    CHECK(motech_console_create(NULL) == NULL);
    Capture cap;
    memset(&cap, 0, sizeof(cap));
    motech_console_set_output(con, on_output, &cap);

    /* register and dispatch */
    CHECK_EQ(motech_console_register(con, "rec", record, &cap, "records"), MOTECH_OK);
    CHECK_EQ(motech_console_register(con, "REC", record, &cap, ""), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_console_register(con, "bad name", record, &cap, ""), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_console_register(con, "nofn", NULL, &cap, ""), MOTECH_ERR_INVALID);
    CHECK(motech_console_has_command(con, "Rec"));
    CHECK_STR(motech_console_help(con, "rec"), "records");
    CHECK(motech_console_help(con, "nothing") == NULL);
    CHECK_EQ(motech_console_command_count(con), 3u); /* set, echo, rec */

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

    /* echo and set */
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, "echo hello   \"big world\""), MOTECH_OK);
    CHECK_STR(cap.text, "hello big world\n");
    CHECK_EQ(motech_console_exec(con, "set volume 7"), MOTECH_OK);
    CHECK_STR(motech_cvar_find(cvars, "volume")->string, "7");
    CHECK_EQ(motech_console_exec(con, "set volume 9"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(cvars, "volume")->integer, 9);
    cap.text[0] = 0;
    motech_console_exec(con, "set volume");
    CHECK(strstr(cap.text, "usage") != NULL);

    /* a cvar name alone prints, with a value sets */
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, "VOLUME"), MOTECH_OK);
    CHECK(strstr(cap.text, "\"volume\" is \"9\"") != NULL);
    CHECK_EQ(motech_console_exec(con, "volume 3"), MOTECH_OK);
    CHECK_EQ(motech_cvar_find(cvars, "volume")->integer, 3);

    /* read only cvars refuse */
    motech_cvar_register(cvars, "locked", "1", MOTECH_CVAR_READONLY);
    cap.text[0] = 0;
    CHECK_EQ(motech_console_exec(con, "locked 2"), MOTECH_ERR_READONLY);
    CHECK_STR(motech_cvar_find(cvars, "locked")->string, "1");
    CHECK(strstr(cap.text, "read only") != NULL);

    /* unknown names report, later statements still run, first error is returned */
    cap.text[0] = 0;
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "nosuch; rec ok; locked 5"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(cap.calls, 1);
    CHECK(strstr(cap.text, "unknown command \"nosuch\"") != NULL);

    /* a command may print through the console */
    motech_console_register(con, "say", say, NULL, NULL);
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
        snprintf(n, sizeof(n), "cmd%d", i);
        CHECK_EQ(motech_console_register(con, n, record, &cap, NULL), MOTECH_OK);
    }
    cap.calls = 0;
    CHECK_EQ(motech_console_exec(con, "cmd39"), MOTECH_OK);
    CHECK_EQ(cap.calls, 1);

    CHECK_EQ(motech_console_exec(con, NULL), MOTECH_ERR_INVALID);
    motech_console_destroy(con);
    motech_cvar_registry_destroy(cvars);
    return test_finish();
}
