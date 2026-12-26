#include <stdlib.h>
#include <string.h>

#include "internal.h"

/**
 * @module The numbered log of world changes and the baseline for a late joiner. A client MUST apply
 * each entry once and in order.
 */

/** Sizes of the two log payloads. Each head ends where the data starts. */
enum {
    WORD_BYTES = 4,
    BYTE_BITS = 8,
    ENTRY_NUMBER_AT = 1,
    ENTRY_KIND_AT = ENTRY_NUMBER_AT + WORD_BYTES,
    ENTRY_HEAD_BYTES = ENTRY_KIND_AT + WORD_BYTES,
    BASELINE_COVERED_AT = 1,
    BASELINE_TOTAL_AT = BASELINE_COVERED_AT + WORD_BYTES,
    BASELINE_OFFSET_AT = BASELINE_TOTAL_AT + WORD_BYTES,
    BASELINE_HEAD_BYTES = BASELINE_OFFSET_AT + WORD_BYTES
};

/** The log of one side. A host uses newest and wire, a client also the baseline members. */
struct MoTechWorldLog {
    const MoTechReplicationOps *ops;
    MoTechWireSink sink;
    uint32_t newest;
    bool loaded;       /* client: the baseline was applied */
    uint8_t *baseline; /* client: the baseline while its chunks arrive */
    uint32_t total;
    uint32_t received;
    uint32_t covered;
    uint8_t wire[MOTECH_NET_MAX_MESSAGE_BYTES]; /* host: the payload being sent */
};

/** Writes a 32 bit number, little endian. */
static void put_u32(uint8_t *out, uint32_t value) {
    for (uint32_t i = 0; i < WORD_BYTES; i++) {
        out[i] = (uint8_t)(value >> (i * BYTE_BITS));
    }
}

/** Reads a 32 bit little endian number. */
static uint32_t get_u32(const uint8_t *in) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < WORD_BYTES; i++) {
        value |= (uint32_t)in[i] << (i * BYTE_BITS);
    }
    return value;
}

MoTechWorldLog *motech_world_log_create(const MoTechReplicationOps *ops, MoTechWireSink sink) {
    MoTechWorldLog *log = calloc(1, sizeof(*log));
    if (log == nullptr) {
        return nullptr;
    }
    log->ops = ops;
    log->sink = sink;
    return log;
}

void motech_world_log_destroy(MoTechWorldLog *log) {
    if (log == nullptr) {
        return;
    }
    free(log->baseline);
    free(log);
}

/** Sends the first `size` bytes of the wire buffer to one peer on the reliable channel. */
static int send_wire(MoTechWorldLog *log, uint32_t peer, size_t size) {
    return log->sink.send(log->sink.self, peer, MOTECH_NET_RELIABLE, log->wire, size);
}

int motech_world_log_append(MoTechWorldLog *log, uint32_t peer_mask, uint32_t kind,
                            const void *data, size_t size) {
    bool missing_data = data == nullptr && size > 0;
    if (size > MOTECH_LOG_ENTRY_MAX_BYTES || missing_data) {
        return MOTECH_ERR_INVALID;
    }
    log->newest++;
    log->wire[0] = MOTECH_WIRE_LOG_ENTRY;
    put_u32(log->wire + ENTRY_NUMBER_AT, log->newest);
    put_u32(log->wire + ENTRY_KIND_AT, kind);
    if (size > 0) {
        memcpy(log->wire + ENTRY_HEAD_BYTES, data, size);
    }
    /* A failed peer must not leave a gap at the others, so every peer is tried. */
    int result = MOTECH_OK;
    for (uint32_t peer = 0; peer_mask != 0; peer++, peer_mask >>= 1) {
        if ((peer_mask & 1u) == 0) {
            continue;
        }
        int sent = send_wire(log, peer, ENTRY_HEAD_BYTES + size);
        if (result == MOTECH_OK) {
            result = sent;
        }
    }
    return result;
}

/**
 * Asks the title for its baseline in a buffer that doubles until it fits. The caller frees `out`,
 * which is set only on MOTECH_OK.
 */
static int save_baseline(const MoTechReplicationOps *ops, uint8_t **out, size_t *size) {
    size_t capacity = MOTECH_BASELINE_CHUNK_BYTES;
    for (;;) {
        uint8_t *buffer = malloc(capacity);
        if (buffer == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        size_t used = 0;
        int status = ops->baseline_save(ops->self, buffer, capacity, &used);
        if (status == MOTECH_OK && used <= capacity) {
            *out = buffer;
            *size = used;
            return MOTECH_OK;
        }
        free(buffer);
        if (status == MOTECH_OK) {
            return MOTECH_ERR_CONTRACT;
        }
        if (status != MOTECH_ERR_FULL || capacity == MOTECH_LOG_BASELINE_MAX_BYTES) {
            return status;
        }
        capacity = capacity > MOTECH_LOG_BASELINE_MAX_BYTES / 2 ? MOTECH_LOG_BASELINE_MAX_BYTES
                                                                : capacity * 2;
    }
}

/** The bytes that the chunk at `offset` of a baseline of `total` bytes carries. */
static uint32_t chunk_bytes(uint32_t total, uint32_t offset) {
    uint32_t left = total - offset;
    return left < MOTECH_BASELINE_CHUNK_BYTES ? left : MOTECH_BASELINE_CHUNK_BYTES;
}

/** Sends a baseline in chunks. An empty one still takes one chunk. */
static int send_baseline(MoTechWorldLog *log, uint32_t peer, const uint8_t *baseline,
                         uint32_t total) {
    uint32_t offset = 0;
    do {
        uint32_t length = chunk_bytes(total, offset);
        log->wire[0] = MOTECH_WIRE_BASELINE;
        put_u32(log->wire + BASELINE_COVERED_AT, log->newest);
        put_u32(log->wire + BASELINE_TOTAL_AT, total);
        put_u32(log->wire + BASELINE_OFFSET_AT, offset);
        memcpy(log->wire + BASELINE_HEAD_BYTES, baseline + offset, length);
        int status = send_wire(log, peer, BASELINE_HEAD_BYTES + length);
        if (status != MOTECH_OK) {
            return status;
        }
        offset += length;
    } while (offset < total);
    return MOTECH_OK;
}

int motech_world_log_welcome(MoTechWorldLog *log, uint32_t peer) {
    uint8_t *baseline = nullptr;
    size_t size = 0;
    int status = save_baseline(log->ops, &baseline, &size);
    if (status != MOTECH_OK) {
        return status;
    }
    status = send_baseline(log, peer, baseline, (uint32_t)size);
    free(baseline);
    return status;
}

/** Applies the next entry. It needs a loaded baseline and the number after the newest one. */
static int receive_entry(MoTechWorldLog *log, const uint8_t *in, size_t size) {
    if (!log->loaded || size < ENTRY_HEAD_BYTES ||
        size - ENTRY_HEAD_BYTES > MOTECH_LOG_ENTRY_MAX_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t number = get_u32(in + ENTRY_NUMBER_AT);
    if (number != log->newest + 1) {
        return MOTECH_ERR_FORMAT;
    }
    int status = log->ops->log_apply(log->ops->self, get_u32(in + ENTRY_KIND_AT),
                                     in + ENTRY_HEAD_BYTES, size - ENTRY_HEAD_BYTES);
    if (status != MOTECH_OK) {
        return status;
    }
    log->newest = number;
    return MOTECH_OK;
}

/** Reserves the client buffer from the first chunk of a baseline. */
static int begin_baseline(MoTechWorldLog *log, uint32_t covered, uint32_t total) {
    if (total > MOTECH_LOG_BASELINE_MAX_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    log->baseline = malloc(total > 0 ? total : 1);
    if (log->baseline == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    log->total = total;
    log->covered = covered;
    log->received = 0;
    return MOTECH_OK;
}

/** Hands the whole baseline to the title and frees it. Returns 1 on success. */
static int load_baseline(MoTechWorldLog *log) {
    int status = log->ops->baseline_load(log->ops->self, log->baseline, log->total);
    free(log->baseline);
    log->baseline = nullptr;
    if (status != MOTECH_OK) {
        return status;
    }
    log->loaded = true;
    log->newest = log->covered;
    return 1;
}

/** Takes one chunk. Chunks come in offset order and each but the last one is full. */
static int receive_chunk(MoTechWorldLog *log, const uint8_t *in, size_t size) {
    if (log->loaded || size < BASELINE_HEAD_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t covered = get_u32(in + BASELINE_COVERED_AT);
    uint32_t total = get_u32(in + BASELINE_TOTAL_AT);
    if (log->baseline == nullptr) {
        int status = begin_baseline(log, covered, total);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    if (covered != log->covered || total != log->total ||
        get_u32(in + BASELINE_OFFSET_AT) != log->received) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t length = chunk_bytes(total, log->received);
    if (size - BASELINE_HEAD_BYTES != length) {
        return MOTECH_ERR_FORMAT;
    }
    memcpy(log->baseline + log->received, in + BASELINE_HEAD_BYTES, length);
    log->received += length;
    return log->received == log->total ? load_baseline(log) : 0;
}

int motech_world_log_receive(MoTechWorldLog *log, const void *data, size_t size) {
    const uint8_t *in = data;
    if (size == 0) {
        return MOTECH_ERR_FORMAT;
    }
    if (in[0] == MOTECH_WIRE_LOG_ENTRY) {
        return receive_entry(log, in, size);
    }
    if (in[0] == MOTECH_WIRE_BASELINE) {
        return receive_chunk(log, in, size);
    }
    return MOTECH_ERR_FORMAT;
}

uint32_t motech_world_log_newest(const MoTechWorldLog *log) {
    return log->newest;
}
