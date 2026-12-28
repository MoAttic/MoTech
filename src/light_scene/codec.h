#ifndef MOTECH_LIGHT_CODEC_H
#define MOTECH_LIGHT_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * One cursor that writes or reads the binary or the JSON form. A schema is written once against it.
 * The first failure stays in status and every later call does nothing. A read runs twice: without
 * an arena it checks the bytes and counts the memory, with one it fills it.
 */
typedef struct MoTechLightCodec {
    const uint8_t *in; /* set for a read */
    uint8_t *out;      /* set for a write that keeps its bytes, else nullptr */
    size_t size;       /* of in, or the room of out */
    size_t pos;
    uint8_t *arena;
    size_t used; /* bytes of the arena */
    int status;  /* MoTechStatus */
    bool json;
    bool comma; /* JSON: the next member follows another */
} MoTechLightCodec;

/** Passes the header of a file: the binary magic or the JSON family, then the one version. */
void motech_light_codec_begin(MoTechLightCodec *c, const char magic[4], const char *family,
                              uint32_t version);
/** Ends a file. A read refuses bytes that are left over. */
void motech_light_codec_finish(MoTechLightCodec *c);
/** Passes one structure mark of JSON and writes nothing in the binary form. */
void motech_light_codec_mark(MoTechLightCodec *c, char mark);
/** Passes the name of the next JSON member. */
void motech_light_codec_key(MoTechLightCodec *c, const char *key);
/** Passes the comma that stands before an array item. */
void motech_light_codec_item(MoTechLightCodec *c, uint32_t index);
/** Passes one unsigned value without a name. */
void motech_light_codec_element(MoTechLightCodec *c, uint32_t *value);
/** Passes a named unsigned value. */
void motech_light_codec_u32(MoTechLightCodec *c, const char *key, uint32_t *value);
/** Passes a named count and refuses one above max. */
void motech_light_codec_count(MoTechLightCodec *c, const char *key, uint32_t *value, uint32_t max);
/** Passes a named 64 bit value, which JSON holds as 16 hex digits. */
void motech_light_codec_u64(MoTechLightCodec *c, const char *key, uint64_t *value);
/** Passes named floats. A count of 1 is a number, more is an array. */
void motech_light_codec_floats(MoTechLightCodec *c, const char *key, float *values, uint32_t count);
/** Passes a named array of unsigned values. */
void motech_light_codec_u32s(MoTechLightCodec *c, const char *key, uint32_t *values,
                             uint32_t count);
/** Passes a value below name_count, which JSON holds as its name. */
void motech_light_codec_named(MoTechLightCodec *c, const char *key, uint32_t *value,
                              const char *const *names, uint32_t name_count);
/** Passes count bytes, base64 in JSON. A read stores them at out, or only checks them. */
void motech_light_codec_bytes(MoTechLightCodec *c, const char *key, const uint8_t *in, uint8_t *out,
                              uint32_t count);
/** Takes room in the arena and returns nullptr without one. */
void *motech_light_codec_alloc(MoTechLightCodec *c, uint32_t count, size_t size);

#endif
