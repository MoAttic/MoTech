/* The headers of Ogg Vorbis and WAV files, without a decoder. */
#include "motech/music_meta.h"

#include <string.h>

constexpr unsigned BYTE_BITS = 8;
constexpr size_t U16_BYTES = 2;
constexpr size_t U32_BYTES = 4;
constexpr size_t U64_BYTES = 8;
constexpr size_t TAG_BYTES = 4;
constexpr size_t DECIMAL = 10;

/** A run of bytes that the caller lends. */
typedef struct Bytes {
    const uint8_t *data;
    size_t size;
} Bytes;

/** Reads a little endian number of a few bytes. */
static uint64_t little(const uint8_t *from, size_t bytes) {
    uint64_t value = 0;
    for (size_t i = bytes; i-- > 0;) {
        value = value << BYTE_BITS | from[i];
    }
    return value;
}

/** Reads a little endian number of 32 bits. */
static uint32_t little32(const uint8_t *from) {
    return (uint32_t)little(from, U32_BYTES);
}

/* A page: tag, version, flags, frame count, stream, number, checksum and the sizes of its parts. */
constexpr size_t PAGE_VERSION = 4;
constexpr size_t PAGE_FLAGS = 5;
constexpr size_t PAGE_GRANULE = 6;
constexpr size_t PAGE_SERIAL = 14;
constexpr size_t PAGE_NUMBER = 18;
constexpr size_t PAGE_SEGMENTS = 26;
constexpr size_t PAGE_HEADER = 27;
constexpr uint8_t PAGE_CONTINUES = 1;
/* A segment of this size is followed by more of its packet. */
constexpr size_t SEGMENT_FULL = 255;

/** One page of an Ogg file, whose parts all lie inside the file. */
typedef struct Page {
    const uint8_t *sizes; /* of each segment */
    size_t segments;
    size_t body; /* where the first segment starts */
    size_t next; /* where the next page starts */
    uint64_t granule;
    uint32_t serial;
    uint32_t number;
    bool continues; /* the first segment goes on with the packet of the page before */
} Page;

/** Reads the page at a place of the file and refuses one that is broken or cut off. */
static bool read_page(Bytes in, size_t at, Page *out) {
    if (in.size - at < PAGE_HEADER) {
        return false;
    }
    const uint8_t *head = in.data + at;
    if (memcmp(head, "OggS", TAG_BYTES) != 0 || head[PAGE_VERSION] != 0) {
        return false;
    }
    const size_t segments = head[PAGE_SEGMENTS];
    size_t left = in.size - at - PAGE_HEADER;
    if (segments > left) {
        return false;
    }
    left -= segments;
    size_t body = 0;
    for (size_t i = 0; i < segments; i++) {
        body += head[PAGE_HEADER + i];
    }
    if (body > left) {
        return false;
    }
    const size_t start = at + PAGE_HEADER + segments;
    *out = (Page){.sizes = head + PAGE_HEADER,
                  .segments = segments,
                  .body = start,
                  .next = start + body,
                  .granule = little(head + PAGE_GRANULE, U64_BYTES),
                  .serial = little32(head + PAGE_SERIAL),
                  .number = little32(head + PAGE_NUMBER),
                  .continues = (head[PAGE_FLAGS] & PAGE_CONTINUES) != 0};
    return true;
}

/** The packets of one stream, read byte by byte across segments and pages. */
typedef struct Packets {
    Bytes in;
    Page page;
    size_t segment; /* the next one of the page */
    size_t at;      /* the next byte */
    size_t left;    /* the unread bytes of the segment */
    bool last;      /* the packet ends with this segment */
} Packets;

/** Goes to the next page of the stream. It must follow the last one without a gap. */
static bool next_page(Packets *p, bool inside) {
    Page page = p->page;
    do {
        if (!read_page(p->in, page.next, &page)) {
            return false;
        }
    } while (page.serial != p->page.serial);
    if (page.continues != inside || page.number != p->page.number + 1u) {
        return false;
    }
    p->page = page;
    p->segment = 0;
    p->at = page.body;
    return true;
}

/** Goes to the next segment, inside a packet or at the start of one. */
static bool next_segment(Packets *p, bool inside) {
    p->at += p->left;
    p->left = 0;
    while (p->segment == p->page.segments) {
        if (!next_page(p, inside)) {
            return false;
        }
    }
    p->left = p->page.sizes[p->segment];
    p->last = p->left < SEGMENT_FULL;
    p->segment++;
    return true;
}

/** Passes what is left of a packet and goes to the next one. */
static bool next_packet(Packets *p) {
    while (!p->last) {
        if (!next_segment(p, true)) {
            return false;
        }
    }
    return next_segment(p, false);
}

/** Takes bytes of the packet, or passes them when out is null. */
static bool take(Packets *p, uint8_t *out, size_t size) {
    size_t done = 0;
    while (done < size) {
        if (p->left == 0) {
            if (p->last || !next_segment(p, true)) {
                return false;
            }
            continue;
        }
        const size_t part = size - done < p->left ? size - done : p->left;
        if (out != nullptr) {
            memcpy(out + done, p->in.data + p->at, part);
        }
        p->at += part;
        p->left -= part;
        done += part;
    }
    return true;
}

/** Takes a number of 32 bits. */
static bool take_u32(Packets *p, uint32_t *out) {
    uint8_t bytes[U32_BYTES];
    if (!take(p, bytes, sizeof bytes)) {
        return false;
    }
    *out = little32(bytes);
    return true;
}

/* The first bytes of each header packet: its type and the name of the codec. */
static const uint8_t kFormatMark[] = {1, 'v', 'o', 'r', 'b', 'i', 's'};
static const uint8_t kCommentMark[] = {3, 'v', 'o', 'r', 'b', 'i', 's'};
constexpr size_t MARK_BYTES = sizeof kFormatMark;
/* The format packet after its mark: version, channels, rate, three bit rates, blocks and the end
 * mark. */
constexpr size_t FORMAT_CHANNELS = 4;
constexpr size_t FORMAT_RATE = 5;
constexpr size_t FORMAT_END = 22;
constexpr size_t FORMAT_BYTES = 23;

/** Takes the mark of a header packet. */
static bool take_mark(Packets *p, const uint8_t mark[MARK_BYTES]) {
    uint8_t held[MARK_BYTES];
    return take(p, held, sizeof held) && memcmp(held, mark, MARK_BYTES) == 0;
}

/** Takes the format packet of the stream. */
static bool take_format(Packets *p, MoTechMusicMeta *out) {
    uint8_t format[FORMAT_BYTES];
    if (!next_packet(p) || !take_mark(p, kFormatMark) || !take(p, format, sizeof format)) {
        return false;
    }
    out->channels = format[FORMAT_CHANNELS];
    out->sample_rate = little32(format + FORMAT_RATE);
    const bool ends = little32(format) == 0 && (format[FORMAT_END] & 1) != 0;
    return ends && out->channels != 0 && out->sample_rate != 0;
}

/** The comments that name a loop, in the order of their names. */
enum { LOOP_START, LOOP_END, LOOP_LENGTH, LOOP_TAGS };
static const char *const kLoopTags[LOOP_TAGS] = {"LOOPSTART=", "LOOPEND=", "LOOPLENGTH="};
/* The most digits of a frame count. */
constexpr size_t DIGITS_MOST = 20;
/* Enough of a comment to tell a loop tag from any other and a number from one that is too long. */
constexpr size_t COMMENT_HEAD = 40;

/** The loop tags of a file. The first one of each name stands. */
typedef struct LoopTags {
    size_t value[LOOP_TAGS];
    bool given[LOOP_TAGS];
    bool broken;
} LoopTags;

/** Reads a whole number that fills the text. */
static bool read_frames(const uint8_t *text, size_t size, size_t *out) {
    if (size == 0 || size > DIGITS_MOST) {
        return false;
    }
    size_t value = 0;
    for (size_t i = 0; i < size; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        const size_t digit = (size_t)text[i] - '0';
        if (value > (SIZE_MAX - digit) / DECIMAL) {
            return false;
        }
        value = value * DECIMAL + digit;
    }
    *out = value;
    return true;
}

/** Tells whether a comment starts with a name in capitals, in whatever case it stands there. */
static bool starts_with(const uint8_t *text, size_t size, const char *name) {
    const size_t length = strlen(name);
    if (size < length) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        const bool lower = text[i] >= 'a' && text[i] <= 'z';
        const int letter = lower ? text[i] - 'a' + 'A' : text[i];
        if (letter != name[i]) {
            return false;
        }
    }
    return true;
}

/** Keeps a comment that is a loop tag. */
static void read_comment(LoopTags *tags, const uint8_t *text, size_t size) {
    for (size_t i = 0; i < LOOP_TAGS; i++) {
        if (tags->given[i] || !starts_with(text, size, kLoopTags[i])) {
            continue;
        }
        const size_t name = strlen(kLoopTags[i]);
        tags->given[i] = true;
        tags->broken = tags->broken || !read_frames(text + name, size - name, &tags->value[i]);
    }
}

/** Turns the tags into a loop, or into none when they name no sound one. */
static MoTechMusicLoop tagged_loop(const LoopTags *tags) {
    const bool ended = tags->given[LOOP_END] || tags->given[LOOP_LENGTH];
    const bool tagged = ended || tags->given[LOOP_START];
    if (tags->broken || !tagged) {
        return (MoTechMusicLoop){0};
    }
    const size_t start = tags->value[LOOP_START];
    size_t end = MOTECH_MUSIC_TO_END;
    if (tags->given[LOOP_END]) {
        end = tags->value[LOOP_END];
    } else if (ended && tags->value[LOOP_LENGTH] < SIZE_MAX - start) {
        end = start + tags->value[LOOP_LENGTH];
    }
    return start < end ? (MoTechMusicLoop){true, start, end} : (MoTechMusicLoop){0};
}

/** Takes the comment packet, which may span many pages, and keeps its loop. */
static bool take_comments(Packets *p, MoTechMusicMeta *out) {
    uint32_t size = 0;
    uint32_t count = 0;
    if (!next_packet(p) || !take_mark(p, kCommentMark) || !take_u32(p, &size)) {
        return false;
    }
    if (!take(p, nullptr, size) || !take_u32(p, &count)) {
        return false;
    }
    LoopTags tags = {0};
    for (uint32_t i = 0; i < count; i++) {
        uint8_t text[COMMENT_HEAD];
        if (!take_u32(p, &size)) {
            return false;
        }
        const size_t head = size < COMMENT_HEAD ? size : COMMENT_HEAD;
        if (!take(p, text, head) || !take(p, nullptr, size - head)) {
            return false;
        }
        read_comment(&tags, text, head);
    }
    uint8_t end = 0;
    out->tagged = tagged_loop(&tags);
    return take(p, &end, sizeof end) && (end & 1) != 0;
}

/** Finds the length of the song, which the last whole page of its stream tells. */
static size_t count_frames(const Packets *p) {
    size_t frames = 0;
    Page page = p->page;
    while (read_page(p->in, page.next, &page)) {
        /* A page on which no packet ends has all bits set. */
        const bool told = page.granule <= INT64_MAX && page.granule <= SIZE_MAX;
        if (told && page.serial == p->page.serial) {
            frames = (size_t)page.granule;
        }
    }
    return frames;
}

/** Reads an Ogg file whose first stream is Vorbis. */
static bool read_ogg(Bytes in, MoTechMusicMeta *out) {
    Packets packets = {.in = in, .last = true};
    if (!read_page(in, 0, &packets.page)) {
        return false;
    }
    packets.at = packets.page.body;
    if (!take_format(&packets, out) || !take_comments(&packets, out)) {
        return false;
    }
    out->frames = count_frames(&packets);
    return true;
}

/* A WAV file: the RIFF tag, a size, the WAVE tag, then chunks of a tag, a size and a body. */
constexpr size_t WAVE_TAG = 8;
constexpr size_t WAVE_CHUNKS = 12;
constexpr size_t CHUNK_HEADER = 8;
/* The format chunk. */
constexpr size_t FMT_CHANNELS = 2;
constexpr size_t FMT_RATE = 4;
constexpr size_t FMT_BLOCK = 12;
constexpr size_t FMT_BYTES = 16;
constexpr uint64_t CODEC_PCM = 1;
constexpr uint64_t CODEC_FLOAT = 3;
constexpr uint64_t CODEC_EXTENSIBLE = 0xFFFE;
/* The sampler chunk: a header that ends in a count, and one record for each loop. */
constexpr size_t SMPL_COUNT = 28;
constexpr size_t SMPL_BYTES = 36;
constexpr size_t SMPL_LOOP_KIND = 4;
constexpr size_t SMPL_LOOP_START = 8;
constexpr size_t SMPL_LOOP_LAST = 12;
constexpr size_t SMPL_LOOP_BYTES = 24;

/** The chunks of a WAV file that count, of which the first of each kind stands. */
typedef struct Chunks {
    Bytes format;
    Bytes samples;
    Bytes sampler;
} Chunks;

/** Finds the chunks. The last one is cut to the end of the file. */
static Chunks find_chunks(Bytes in) {
    Chunks found = {0};
    size_t at = WAVE_CHUNKS;
    while (in.size - at >= CHUNK_HEADER) {
        const uint8_t *head = in.data + at;
        const size_t size = little32(head + TAG_BYTES);
        at += CHUNK_HEADER;
        const size_t left = in.size - at;
        const Bytes body = {in.data + at, size < left ? size : left};
        const struct {
            const char *tag;
            Bytes *to;
        } kinds[] = {{"fmt ", &found.format}, {"data", &found.samples}, {"smpl", &found.sampler}};
        for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
            if (kinds[i].to->data == nullptr && memcmp(head, kinds[i].tag, TAG_BYTES) == 0) {
                *kinds[i].to = body;
            }
        }
        at += body.size;
        at += size % 2 != 0 && at < in.size ? 1 : 0; /* a body of odd size has a pad byte */
    }
    return found;
}

/** Reads the first forward loop of the sampler chunk, whose last frame is part of the loop. */
static MoTechMusicLoop sampler_loop(Bytes sampler) {
    if (sampler.size < SMPL_BYTES) {
        return (MoTechMusicLoop){0};
    }
    const size_t held = (sampler.size - SMPL_BYTES) / SMPL_LOOP_BYTES;
    const size_t named = little32(sampler.data + SMPL_COUNT);
    for (size_t i = 0; i < held && i < named; i++) {
        const uint8_t *record = sampler.data + SMPL_BYTES + i * SMPL_LOOP_BYTES;
        const size_t start = little32(record + SMPL_LOOP_START);
        const uint32_t last = little32(record + SMPL_LOOP_LAST);
        if (little32(record + SMPL_LOOP_KIND) == 0 && start <= last) {
            const size_t end = last < UINT32_MAX ? (size_t)last + 1 : MOTECH_MUSIC_TO_END;
            return (MoTechMusicLoop){true, start, end};
        }
    }
    return (MoTechMusicLoop){0};
}

/** Reads a WAV file. */
static bool read_wave(Bytes in, MoTechMusicMeta *out) {
    if (in.size < WAVE_CHUNKS || memcmp(in.data + WAVE_TAG, "WAVE", TAG_BYTES) != 0) {
        return false;
    }
    const Chunks found = find_chunks(in);
    if (found.format.size < FMT_BYTES || found.samples.data == nullptr) {
        return false;
    }
    const uint8_t *format = found.format.data;
    const uint64_t codec = little(format, U16_BYTES);
    const size_t block = (size_t)little(format + FMT_BLOCK, U16_BYTES);
    out->channels = (uint32_t)little(format + FMT_CHANNELS, U16_BYTES);
    out->sample_rate = little32(format + FMT_RATE);
    if (block == 0 || out->channels == 0 || out->sample_rate == 0) {
        return false;
    }
    /* A block of a packed codec holds many frames, and only its decoder knows how many. */
    const bool plain = codec == CODEC_PCM || codec == CODEC_FLOAT || codec == CODEC_EXTENSIBLE;
    out->frames = plain ? found.samples.size / block : 0;
    out->tagged = sampler_loop(found.sampler);
    return true;
}

int motech_music_meta_read(const void *data, size_t size, MoTechMusicMeta *out) {
    if (data == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const Bytes in = {data, size};
    MoTechMusicMeta read = {0};
    bool sound = false;
    if (size >= TAG_BYTES && memcmp(data, "RIFF", TAG_BYTES) == 0) {
        sound = read_wave(in, &read);
    } else {
        sound = read_ogg(in, &read);
    }
    if (!sound) {
        return MOTECH_ERR_FORMAT;
    }
    *out = read;
    return MOTECH_OK;
}

int motech_music_loop_settle(const MoTechMusicLoop *asked, size_t frames, MoTechMusicLoop *out) {
    if (asked == nullptr || out == nullptr || frames == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (!asked->loop) {
        *out = (MoTechMusicLoop){0};
        return MOTECH_OK;
    }
    const size_t start = asked->start; /* out may be the asked loop itself */
    const size_t end = asked->end < frames ? asked->end : frames;
    *out = (MoTechMusicLoop){.loop = true, .end = frames};
    if (start < end) {
        out->start = start;
        out->end = end;
    }
    return MOTECH_OK;
}

int motech_music_meta_loop(const MoTechMusicMeta *meta, size_t frames, bool looped,
                           MoTechMusicLoop *out) {
    MoTechMusicLoop asked = {.loop = looped, .end = MOTECH_MUSIC_TO_END};
    if (looped && meta != nullptr && meta->tagged.loop) {
        asked = meta->tagged;
    }
    return motech_music_loop_settle(&asked, frames, out);
}
