#include "check.h"
#include "tiny_clock.h"

static void check_steady(void) {
    const MoTechTinyHost host = motech_tiny_clock_host(
        &(MoTechTinyClock){.now_step_ns = 10, .cpu_step_ns = 8, .peak_bytes = 32, .load = 1.5});
    CHECK_EQ(host.now_ns(), 10u);
    CHECK_EQ(host.now_ns(), 20u);
    CHECK_EQ(host.cpu_ns(), 8u);
    CHECK_EQ(host.cpu_ns(), 16u);
    CHECK_EQ(host.peak_bytes(), 32u);
    CHECK_NEAR(host.load(), 1.5, 0.0);
}

static void check_growing(void) {
    const MoTechTinyHost host = motech_tiny_clock_host(&(MoTechTinyClock){.now_grow_ns = 1});
    CHECK_EQ(host.now_ns(), 1u);
    CHECK_EQ(host.now_ns(), 3u);
    CHECK_EQ(host.now_ns(), 6u);
}

int main(void) {
    test_begin();
    check_steady();
    check_growing();
    check_steady(); /* a new host starts at 0 again */
    return test_finish();
}
