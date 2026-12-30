#include "motech/select_exit.h"

#include "check.h"

/* A made up character that leaves on a cart: 3 m ahead, then 4 m to the side. */
#define HEAD "{\"schema\":\"motech.select-exit/1\",\"move\":\"move-0012\",\"loop\":true"
#define PROP                                                                                       \
    ",\"prop\":{\"model\":\"models/fixture/cart.glb\",\"position\":[0,0.5,0],"                     \
    "\"rotation\":[0,0,0,1],\"rolling\":[{\"node\":\"wheel\",\"radius\":0.5}]}"
#define PATH                                                                                       \
    ",\"path\":[{\"time\":0,\"position\":[0,0,0],\"yaw\":0},"                                      \
    "{\"time\":1,\"position\":[0,0,3],\"yaw\":0},{\"time\":3,\"position\":[4,0,3],\"yaw\":90}]}"

/* Reads a text as the file of an exit. */
static int read_text(const char *text, MoTechSelectExit *out) {
    return motech_select_exit_read(text, strlen(text), out);
}

static void test_reads_all(void) {
    MoTechSelectExit exit;
    CHECK_EQ(read_text(HEAD PROP PATH, &exit), MOTECH_OK);
    CHECK_STR(exit.move, "move-0012");
    CHECK(exit.loop);
    CHECK_STR(exit.prop_model, "models/fixture/cart.glb");
    CHECK(exit.prop_position.y == 0.5f);
    CHECK(exit.prop_rotation[3] == 1.0f);
    CHECK_EQ(exit.rolling_count, 1u);
    CHECK_STR(exit.rolling[0].node, "wheel");
    CHECK_EQ(exit.key_count, 3u);
    CHECK(motech_select_exit_seconds(&exit) == 3.0f);
}

static void test_without_prop(void) {
    MoTechSelectExit exit;
    CHECK_EQ(read_text(HEAD PATH, &exit), MOTECH_OK);
    CHECK_STR(exit.prop_model, "");
    CHECK_EQ(exit.rolling_count, 0u);
}

static void test_path(void) {
    static const struct {
        float seconds, x, z, yaw, distance;
        bool done;
    } cases[] = {
        {-1.0f, 0.0f, 0.0f, 0.0f, 0.0f, false}, {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false},
        {0.5f, 0.0f, 1.5f, 0.0f, 1.5f, false},  {1.0f, 0.0f, 3.0f, 0.0f, 3.0f, false},
        {2.0f, 2.0f, 3.0f, 45.0f, 5.0f, false}, {3.0f, 4.0f, 3.0f, 90.0f, 7.0f, true},
        {99.0f, 4.0f, 3.0f, 90.0f, 7.0f, true},
    };
    MoTechSelectExit exit;
    CHECK_EQ(read_text(HEAD PROP PATH, &exit), MOTECH_OK);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const MoTechSelectExitPose pose = motech_select_exit_at(&exit, cases[i].seconds);
        CHECK_NEAR(pose.position.x, cases[i].x, 1e-5);
        CHECK_NEAR(pose.position.z, cases[i].z, 1e-5);
        CHECK_NEAR(pose.yaw, cases[i].yaw, 1e-4);
        CHECK_NEAR(pose.distance, cases[i].distance, 1e-5);
        CHECK_EQ(pose.done, cases[i].done);
    }
    CHECK_NEAR(motech_select_exit_roll(&exit.rolling[0], 7.0f), 14.0f, 1e-5);
}

static void test_refusals(void) {
    static const char *const bad[] = {
        HEAD "}",
        HEAD ",\"path\":[]}",
        HEAD ",\"path\":[{\"time\":0,\"position\":[0,0,0],\"yaw\":0}]}",
        HEAD ",\"path\":[{\"time\":1,\"position\":[0,0,0],\"yaw\":0},"
             "{\"time\":2,\"position\":[0,0,0],\"yaw\":0}]}",
        HEAD ",\"path\":[{\"time\":0,\"position\":[0,0,0],\"yaw\":0},"
             "{\"time\":0,\"position\":[0,0,1],\"yaw\":0}]}",
        HEAD ",\"path\":[{\"time\":0,\"position\":[0,0,0],\"yaw\":0},"
             "{\"time\":21,\"position\":[0,0,1],\"yaw\":0}]}",
        HEAD ",\"path\":[{\"time\":0,\"position\":[0,0],\"yaw\":0},"
             "{\"time\":1,\"position\":[0,0,1],\"yaw\":0}]}",
        HEAD ",\"extra\":1" PATH,
        HEAD ",\"prop\":{\"model\":\"models/fixture/cart.glb\",\"position\":[0,0,0],"
             "\"rotation\":[0,0,0,2]}" PATH,
        HEAD ",\"prop\":{\"model\":\"models/fixture/cart.glb\",\"position\":[0,0,0],"
             "\"rotation\":[0,0,0,0.5]}" PATH,
        HEAD
        ",\"prop\":{\"model\":\"../cart.glb\",\"position\":[0,0,0],\"rotation\":[0,0,0,1]}" PATH,
        HEAD ",\"prop\":{\"model\":\"images/cart.png\",\"position\":[0,0,0],"
             "\"rotation\":[0,0,0,1]}" PATH,
        HEAD ",\"prop\":{\"model\":\"models/fixture/cart.glb\",\"position\":[0,0,0],"
             "\"rotation\":[0,0,0,1],\"rolling\":[{\"node\":\"wheel\",\"radius\":0}]}" PATH,
        "{\"schema\":\"motech.select-exit/1\",\"move\":\"\",\"loop\":true" PATH,
        "{\"schema\":\"motech.select-exit/1\",\"move\":\"run\",\"loop\":1" PATH,
        "[]",
        "not json",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        MoTechSelectExit exit = {.key_count = 77};
        CHECK_EQ(read_text(bad[i], &exit), MOTECH_ERR_FORMAT);
        CHECK_EQ(exit.key_count, 77u);
    }
    MoTechSelectExit exit;
    CHECK_EQ(read_text("{\"schema\":\"motech.select-exit/2\"}", &exit), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_select_exit_read(nullptr, 0, &exit), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_select_exit_read("{}", 2, nullptr), MOTECH_ERR_INVALID);
}

int main(void) {
    test_begin();
    test_reads_all();
    test_without_prop();
    test_path();
    test_refusals();
    return test_finish();
}
