#include "motech/net.h"

#include <string.h>

constexpr size_t TEXT_BYTES = 64;
constexpr size_t IPV4_BYTES = 4;
constexpr size_t IPV6_BYTES = 16;
constexpr size_t IPV6_GROUPS = 8;
constexpr uint32_t OCTET_MAX = 255;
constexpr uint32_t PORT_MAX = 65535;
constexpr uint32_t DECIMAL_BASE = 10;
constexpr uint32_t HEX_BASE = 16;
constexpr unsigned HEX_GROUP_DIGITS = 4;
constexpr unsigned BYTE_BITS = 8;
constexpr uint16_t SEQUENCE_HALF = 32768;
constexpr uint32_t KNOWN_CAPS =
    MOTECH_NET_CAP_ENCRYPTED | MOTECH_NET_CAP_DISCOVERY | MOTECH_NET_CAP_IN_PROCESS;

/** A bounded text under construction, long enough for any address. */
typedef struct AddressText {
    char bytes[TEXT_BYTES];
    size_t size;
} AddressText;

/** True when every callback of a transport table is present. */
static bool callbacks_present(const MoTechNetApi *api) {
    bool control = api->open != nullptr && api->close != nullptr && api->connect != nullptr;
    control = control && api->disconnect != nullptr;
    bool traffic = api->send != nullptr && api->send_unconnected != nullptr && api->poll != nullptr;
    bool reports =
        api->stats != nullptr && api->peer_stats != nullptr && api->local_address != nullptr;
    reports = reports && api->clock_ns != nullptr;
    return control && traffic && reports;
}

int motech_net_api_check(const MoTechNetApi *api) {
    if (api == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&api->table, MOTECH_TABLE_BYTES_THROUGH(MoTechNetApi, clock_ns));
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!callbacks_present(api) || (api->capabilities & ~KNOWN_CAPS) != 0u) {
        return MOTECH_ERR_CONTRACT;
    }
    uint32_t safe = MOTECH_NET_CAP_IN_PROCESS | MOTECH_NET_CAP_ENCRYPTED;
    return (api->capabilities & safe) != 0u ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

bool motech_net_sequence_newer(uint16_t a, uint16_t b) {
    uint16_t diff = (uint16_t)(a - b);
    return diff != 0u && diff < SEQUENCE_HALF;
}

int motech_net_stats_write(const MoTechNetStats *counters, uint32_t peer_count,
                           MoTechNetStats *out) {
    if (counters == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&out->table, MOTECH_TABLE_BYTES_THROUGH(MoTechNetStats, reserved));
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechTableHeader table = out->table;
    *out = *counters;
    out->table = table;
    out->peer_count = peer_count;
    return MOTECH_OK;
}

bool motech_net_digest_equal(const uint8_t a[MOTECH_NET_DIGEST_BYTES],
                             const uint8_t b[MOTECH_NET_DIGEST_BYTES]) {
    if (a == nullptr || b == nullptr) {
        return false;
    }
    uint32_t diff = 0;
    for (size_t i = 0; i < MOTECH_NET_DIGEST_BYTES; i++) {
        diff |= (uint32_t)a[i] ^ (uint32_t)b[i];
    }
    return diff == 0u;
}

/** The value of one hexadecimal digit, or HEX_BASE for any other character. */
static uint32_t hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return (uint32_t)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return (uint32_t)(c - 'a') + DECIMAL_BASE;
    }
    if (c >= 'A' && c <= 'F') {
        return (uint32_t)(c - 'A') + DECIMAL_BASE;
    }
    return HEX_BASE;
}

/** Reads a decimal number up to `max` with no leading zero, and moves the cursor past it. */
static bool read_number(const char **cursor, uint32_t max, uint32_t *out) {
    const char *p = *cursor;
    bool leading_zero = *p == '0' && hex_value(p[1]) < DECIMAL_BASE;
    if (hex_value(*p) >= DECIMAL_BASE || leading_zero) {
        return false;
    }
    uint64_t value = 0;
    while (hex_value(*p) < DECIMAL_BASE) {
        value = value * DECIMAL_BASE + hex_value(*p);
        if (value > max) {
            return false;
        }
        p++;
    }
    *cursor = p;
    *out = (uint32_t)value;
    return true;
}

/** Reads four dotted octets and moves the cursor past them. */
static bool read_ipv4(const char **cursor, uint8_t out[IPV4_BYTES]) {
    const char *p = *cursor;
    for (size_t i = 0; i < IPV4_BYTES; i++) {
        if (i > 0 && *p++ != '.') {
            return false;
        }
        uint32_t octet = 0;
        if (!read_number(&p, OCTET_MAX, &octet)) {
            return false;
        }
        out[i] = (uint8_t)octet;
    }
    *cursor = p;
    return true;
}

/** The groups of an IPv6 address as read, with the place of its zero run. */
typedef struct Ipv6Groups {
    uint16_t value[IPV6_GROUPS];
    size_t count;
    size_t gap; /* index of the zero run, valid when has_gap */
    bool has_gap;
} Ipv6Groups;

/** Reads one group of one to four hexadecimal digits. */
static uint16_t read_group(const char **cursor) {
    uint32_t value = 0;
    for (unsigned i = 0; i < HEX_GROUP_DIGITS && hex_value(**cursor) < HEX_BASE; i++) {
        value = value * HEX_BASE + hex_value(**cursor);
        (*cursor)++;
    }
    return (uint16_t)value;
}

/** Reads a dotted IPv4 tail as the last two groups. */
static bool read_ipv4_tail(const char **cursor, Ipv6Groups *groups) {
    uint8_t tail[IPV4_BYTES];
    if (groups->count + 2 > IPV6_GROUPS || !read_ipv4(cursor, tail)) {
        return false;
    }
    for (size_t i = 0; i < IPV4_BYTES; i += 2) {
        uint32_t high = (uint32_t)tail[i] << BYTE_BITS;
        groups->value[groups->count++] = (uint16_t)(high | tail[i + 1]);
    }
    return true;
}

/** Takes a "::" at the cursor. A second zero run is refused. */
static bool take_gap(const char **cursor, Ipv6Groups *groups) {
    if (groups->has_gap) {
        return false;
    }
    groups->has_gap = true;
    groups->gap = groups->count;
    *cursor += 2;
    return true;
}

/** Moves past "::" or ":" after a group. False ends the group list with the cursor unmoved. */
static bool take_separator(const char **cursor, Ipv6Groups *groups) {
    const char *p = *cursor;
    if (p[0] == ':' && p[1] == ':') {
        return take_gap(cursor, groups);
    }
    if (p[0] == ':' && hex_value(p[1]) < HEX_BASE) {
        (*cursor)++;
        return true;
    }
    return false;
}

/** True when the digits at the cursor start a dotted IPv4 tail. */
static bool starts_ipv4(const char *p) {
    while (hex_value(*p) < HEX_BASE) {
        p++;
    }
    return *p == '.';
}

/** Reads the groups and separators of an IPv6 address. */
static bool read_groups(const char **cursor, Ipv6Groups *groups) {
    const char *p = *cursor;
    bool colon_bad = p[0] == ':';
    if (colon_bad) {
        colon_bad = p[1] != ':' || !take_gap(&p, groups);
    }
    if (colon_bad) {
        return false;
    }
    while (groups->count < IPV6_GROUPS && hex_value(*p) < HEX_BASE) {
        if (starts_ipv4(p)) {
            if (!read_ipv4_tail(&p, groups)) {
                return false;
            }
            break;
        }
        groups->value[groups->count++] = read_group(&p);
        if (!take_separator(&p, groups)) {
            break;
        }
    }
    *cursor = p;
    return true;
}

/** Reads IPv6 text into network order bytes and expands its zero run. */
static bool read_ipv6(const char **cursor, uint8_t out[IPV6_BYTES]) {
    Ipv6Groups groups = {0};
    if (!read_groups(cursor, &groups)) {
        return false;
    }
    if (groups.has_gap ? groups.count >= IPV6_GROUPS : groups.count != IPV6_GROUPS) {
        return false;
    }
    size_t zeros = IPV6_GROUPS - groups.count;
    size_t head = groups.has_gap ? groups.gap : groups.count;
    for (size_t at = 0; at < IPV6_GROUPS; at++) {
        uint16_t group = 0;
        if (at < head) {
            group = groups.value[at];
        } else if (at >= head + zeros) {
            group = groups.value[at - zeros];
        }
        out[at * 2] = (uint8_t)(group >> BYTE_BITS);
        out[at * 2 + 1] = (uint8_t)(group & OCTET_MAX);
    }
    return true;
}

/** Reads IPv6 text with its optional numeric scope. */
static bool read_scoped_ipv6(const char **cursor, MoTechNetAddress *out) {
    out->family = MOTECH_NET_FAMILY_IPV6;
    if (!read_ipv6(cursor, out->bytes)) {
        return false;
    }
    if (**cursor != '%') {
        return true;
    }
    (*cursor)++;
    return read_number(cursor, UINT32_MAX, &out->scope);
}

/** Reads an optional ":port" and requires the end of the text. */
static bool read_port_and_end(const char *p, MoTechNetAddress *out) {
    if (*p == ':') {
        p++;
        uint32_t port = 0;
        if (!read_number(&p, PORT_MAX, &port)) {
            return false;
        }
        out->port = (uint16_t)port;
    }
    return *p == '\0';
}

/** Reads any of the three accepted spellings into a record preset with the default port. */
static bool read_address(const char *text, MoTechNetAddress *out) {
    const char *p = text;
    if (*p == '[') {
        p++;
        if (!read_scoped_ipv6(&p, out) || *p != ']') {
            return false;
        }
        return read_port_and_end(p + 1, out);
    }
    if (read_ipv4(&p, out->bytes)) {
        out->family = MOTECH_NET_FAMILY_IPV4;
        return read_port_and_end(p, out);
    }
    p = text;
    memset(out->bytes, 0, sizeof(out->bytes));
    return read_scoped_ipv6(&p, out) && *p == '\0';
}

int motech_net_address_parse(const char *text, uint16_t default_port, MoTechNetAddress *out) {
    if (text == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechNetAddress address = {.port = default_port};
    if (!read_address(text, &address)) {
        return MOTECH_ERR_FORMAT;
    }
    *out = address;
    return MOTECH_OK;
}

/** Appends one character. TEXT_BYTES holds the longest address, so nothing is cut. */
static void put_char(AddressText *text, char c) {
    if (text->size + 1 < TEXT_BYTES) {
        text->bytes[text->size++] = c;
    }
}

/** Appends a number in a base up to 16, in lower case and without leading zeros. */
static void put_number(AddressText *text, uint32_t value, uint32_t base) {
    static const char digits[] = "0123456789abcdef";
    uint32_t place = 1;
    while (value / place >= base) {
        place *= base;
    }
    for (; place > 0; place /= base) {
        put_char(text, digits[(value / place) % base]);
    }
}

/** Appends dotted octets. */
static void put_ipv4(AddressText *text, const uint8_t *bytes) {
    for (size_t i = 0; i < IPV4_BYTES; i++) {
        if (i > 0) {
            put_char(text, '.');
        }
        put_number(text, bytes[i], DECIMAL_BASE);
    }
}

/** Finds the longest run of two or more zero groups, the first one on a tie. */
static void find_zero_run(const uint16_t *groups, size_t *start, size_t *length) {
    *start = IPV6_GROUPS;
    *length = 0;
    size_t run = 0;
    for (size_t i = 0; i < IPV6_GROUPS; i++) {
        run = groups[i] == 0 ? run + 1 : 0;
        if (run > 1 && run > *length) {
            *length = run;
            *start = i + 1 - run;
        }
    }
}

/** Appends the short form of an IPv6 address. */
static void put_ipv6(AddressText *text, const uint8_t *bytes) {
    uint16_t groups[IPV6_GROUPS];
    for (size_t i = 0; i < IPV6_GROUPS; i++) {
        uint32_t high = (uint32_t)bytes[i * 2] << BYTE_BITS;
        groups[i] = (uint16_t)(high | bytes[i * 2 + 1]);
    }
    size_t start = 0;
    size_t length = 0;
    find_zero_run(groups, &start, &length);
    for (size_t i = 0; i < IPV6_GROUPS; i++) {
        if (length > 0 && i == start) {
            put_char(text, ':');
            put_char(text, ':');
            i += length - 1;
            continue;
        }
        if (i > 0 && !(length > 0 && i == start + length)) {
            put_char(text, ':');
        }
        put_number(text, groups[i], HEX_BASE);
    }
}

/** True when a record is one that the parser can produce. */
static bool formattable(const MoTechNetAddress *address) {
    if (address->reserved != 0u) {
        return false;
    }
    if (address->family == MOTECH_NET_FAMILY_IPV6) {
        return true;
    }
    if (address->family != MOTECH_NET_FAMILY_IPV4 || address->scope != 0u) {
        return false;
    }
    for (size_t i = IPV4_BYTES; i < IPV6_BYTES; i++) {
        if (address->bytes[i] != 0u) {
            return false;
        }
    }
    return true;
}

int motech_net_address_format(const MoTechNetAddress *address, char *text, size_t size) {
    if (address == nullptr || text == nullptr || !formattable(address)) {
        return MOTECH_ERR_INVALID;
    }
    AddressText out = {0};
    if (address->family == MOTECH_NET_FAMILY_IPV4) {
        put_ipv4(&out, address->bytes);
    } else {
        put_char(&out, '[');
        put_ipv6(&out, address->bytes);
        if (address->scope != 0u) {
            put_char(&out, '%');
            put_number(&out, address->scope, DECIMAL_BASE);
        }
        put_char(&out, ']');
    }
    put_char(&out, ':');
    put_number(&out, address->port, DECIMAL_BASE);
    if (size <= out.size) {
        return MOTECH_ERR_FULL;
    }
    memcpy(text, out.bytes, out.size + 1);
    return MOTECH_OK;
}

bool motech_net_address_equal(const MoTechNetAddress *a, const MoTechNetAddress *b) {
    return a != nullptr && b != nullptr && memcmp(a, b, sizeof(*a)) == 0;
}
