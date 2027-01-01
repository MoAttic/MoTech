#include "relay.h"

#include "motech/conformance.h"
#include "motech/profiler.h"

/* Runs the Network conformance checks of the engine over the fake network, one mode per run. */

static const char PASSPHRASE[] = "correct horse";
static const char WRONG[] = "correct hearse";

/** Prints a failed conformance check. */
static void print_line([[maybe_unused]] void *user, const char *line) {
    (void)fprintf(stderr, "%s\n", line);
}

/** Lets time pass and moves the relay when there is one. */
static void elapse(void *user, uint64_t elapsed_ns) {
    enum { SLICES = 4 };
    for (int i = 0; i < SLICES; i++) {
        if (user != nullptr) {
            relay_pump(user);
        }
        pause_ns(elapsed_ns / SLICES);
    }
    if (user != nullptr) {
        relay_pump(user);
    }
}

/** A config with a passphrase. */
static MoTechNetConfig make_config(uint32_t role, uint32_t options, uint16_t port,
                                   const char *passphrase) {
    return (MoTechNetConfig){
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = role,
        .options = options,
        .max_peers = 4,
        .port = port,
        .passphrase_size = (uint16_t)strlen(passphrase),
        .passphrase = passphrase,
    };
}

/** Runs the checks of one endpoint on a transport of its own. */
static void run_single(MoTechConformance *report) {
    MoTechNetUdp *transport = nullptr;
    MoTechNetApi api;
    CHECK(motech_netudp_create(&transport) == MOTECH_OK);
    CHECK(motech_netudp_api(transport, &api) == MOTECH_OK);
    CHECK(motech_net_api_check(&api) == MOTECH_OK);
    CHECK(motech_conformance_net(report, &api) == MOTECH_OK);
    motech_netudp_destroy(transport);
}

/** Runs the checks of two endpoints. */
static void run_pair(MoTechConformance *report, uint32_t host_options, uint32_t family,
                     Relay *relay) {
    uint16_t port = free_port();
    CHECK(port != 0);
    uint16_t join_port = relay != nullptr ? relay_open(relay, port) : port;
    uint32_t client_options =
        family == MOTECH_NET_FAMILY_IPV6 ? MOTECH_NET_OPTION_IPV6 : MOTECH_NET_OPTION_IPV4;
    MoTechNetConfig host_config = make_config(MOTECH_NET_HOST, host_options, port, PASSPHRASE);
    MoTechNetConfig client_config = make_config(MOTECH_NET_CLIENT, client_options, 0, PASSPHRASE);
    MoTechNetConfig wrong_config = make_config(MOTECH_NET_CLIENT, client_options, 0, WRONG);
    MoTechNetUdp *host = nullptr;
    MoTechNetUdp *client = nullptr;
    MoTechNetApi host_api;
    MoTechNetApi client_api;
    CHECK(motech_netudp_create(&host) == MOTECH_OK);
    CHECK(motech_netudp_create(&client) == MOTECH_OK);
    CHECK(motech_netudp_api(host, &host_api) == MOTECH_OK);
    CHECK(motech_netudp_api(client, &client_api) == MOTECH_OK);
    MoTechConformanceLink link = {
        .host = &host_api,
        .client = &client_api,
        .host_config = &host_config,
        .client_config = &client_config,
        .wrong_config = &wrong_config,
        .address = local_host(family, join_port),
        .elapse = elapse,
        .user = relay,
    };
    CHECK(motech_conformance_net_link(report, &link) == MOTECH_OK);
    motech_netudp_destroy(client);
    motech_netudp_destroy(host);
    if (relay != nullptr) {
        relay_close(relay);
    }
}

#if MOTECH_PROFILE

/** What a fake profiler heard of the pump zone. */
typedef struct PumpHeard {
    uint32_t begins;
    uint32_t ends;
    uint32_t others; /* marks of any other name or owner */
} PumpHeard;

static void hear_pump(PumpHeard *heard, const MoTechProfileSite *site, uint32_t *marks) {
    const bool ours = strcmp(site->name, "Net Pump") == 0 && site->tag == MOTECH_PROFILE_TAG_NET;
    *(ours ? marks : &heard->others) += 1;
}

static void pump_begin(void *self, const MoTechProfileSite *site) {
    PumpHeard *heard = self;
    hear_pump(heard, site, &heard->begins);
}

static void pump_end(void *self, const MoTechProfileSite *site) {
    PumpHeard *heard = self;
    hear_pump(heard, site, &heard->ends);
}

static void pump_count(void *self, uint32_t counter, uint64_t amount) {
    (void)self;
    (void)counter;
    (void)amount;
}

static void pump_arena(void *self, const MoTechProfileSite *site, uint64_t used,
                       uint64_t capacity) {
    (void)self;
    (void)site;
    (void)used;
    (void)capacity;
}

static void pump_gpu_time(void *self, uint64_t ns) {
    (void)self;
    (void)ns;
}

static void pump_frame_end(void *self) {
    (void)self;
}

static void pump_stack(void *self, const void *stack) {
    (void)self;
    (void)stack;
}

static uint64_t pump_now(void *self) {
    (void)self;
    return 1;
}

static void pump_send(void *self, const void *key) {
    (void)self;
    (void)key;
}

static void pump_take(void *self, const MoTechProfileSite *site, const void *key) {
    (void)self;
    (void)site;
    (void)key;
}

static void pump_gpu_pass(void *self, const MoTechProfileSite *site, uint64_t start_ns,
                          uint64_t ns) {
    (void)self;
    (void)site;
    (void)start_ns;
    (void)ns;
}

/** A bound profiler hears one zone for each poll of an open transport and none for a closed one. */
static void test_pump_zone(void) {
    PumpHeard heard = {0};
    const MoTechProfilerApi fake = {.table = MOTECH_TABLE_HEADER(MoTechProfilerApi),
                                    .self = &heard,
                                    .zone_begin = pump_begin,
                                    .zone_end = pump_end,
                                    .count = pump_count,
                                    .arena = pump_arena,
                                    .gpu_time = pump_gpu_time,
                                    .frame_end = pump_frame_end,
                                    .stack = pump_stack,
                                    .now = pump_now,
                                    .send = pump_send,
                                    .take = pump_take,
                                    .gpu_pass = pump_gpu_pass};
    MoTechNetUdp *transport = nullptr;
    MoTechNetApi api;
    CHECK(motech_netudp_create(&transport) == MOTECH_OK);
    CHECK(motech_netudp_api(transport, &api) == MOTECH_OK);
    MoTechNetConfig config =
        make_config(MOTECH_NET_HOST, MOTECH_NET_OPTION_IPV4, free_port(), PASSPHRASE);
    MoTechNetEvent event;
    CHECK(motech_profile_bind(&fake) == MOTECH_OK);
    CHECK(api.poll(api.self, &event) == 0);
    CHECK(heard.begins == 0 && heard.ends == 0);
    CHECK(api.open(api.self, &config) == MOTECH_OK);
    CHECK(api.poll(api.self, &event) == 0);
    CHECK(api.poll(api.self, &event) == 0);
    CHECK(motech_profile_unbind(&fake) == MOTECH_OK);
    (void)printf("zone \"Net Pump\": %u begins, %u ends, %u others\n", heard.begins, heard.ends,
                 heard.others);
    CHECK(heard.begins == 2 && heard.ends == 2 && heard.others == 0);
    motech_netudp_destroy(transport);
}

#else

static void test_pump_zone(void) {
}

#endif

int main(int argc, char **argv) {
    static Relay relay = {.loss = 10, .repeat = 5, .reorder = 10};
    const uint32_t both = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6;
    const char *mode = argc == 2 ? argv[1] : "";
    MoTechConformance report = {.log = print_line};
    test_pump_zone();
    if (strcmp(mode, "ipv4") == 0) {
        run_single(&report);
        run_pair(&report, MOTECH_NET_OPTION_IPV4, MOTECH_NET_FAMILY_IPV4, nullptr);
    } else if (strcmp(mode, "ipv6") == 0) {
        run_pair(&report, MOTECH_NET_OPTION_IPV6, MOTECH_NET_FAMILY_IPV6, nullptr);
    } else if (strcmp(mode, "dual") == 0) {
        run_pair(&report, both, MOTECH_NET_FAMILY_IPV6, nullptr);
    } else if (strcmp(mode, "faults") == 0) {
        run_pair(&report, both, MOTECH_NET_FAMILY_IPV4, &relay);
    } else {
        (void)fprintf(stderr, "usage: motech_netudp_test_link ipv4|ipv6|dual|faults\n");
        return 2;
    }
    (void)printf("conformance %s: %u passed, %u failed\n", mode, report.passed, report.failed);
    CHECK(report.passed > 0 && report.failed == 0);
    return finish("test_link");
}
