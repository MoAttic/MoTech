#include "motech/cursor.h"

#include <math.h>
#include <string.h>

/** The full value of one 8 bit color channel. */
constexpr uint8_t CHANNEL_FULL_VALUE = 255;

/** Turns a callback result into a negative status, so a bad positive result still fails. */
static int failure(int status, int fallback) {
    return status < 0 ? status : fallback;
}

/** True when every pack callback is set. */
static bool pack_ready(const MoTechPackApi *pack) {
    bool readable = pack != nullptr && pack->exists != nullptr && pack->read != nullptr;
    return readable && pack->release != nullptr;
}

/** True when both decoder callbacks are set. */
static bool decoder_ready(const MoTechCursorDecoder *decoder) {
    return decoder != nullptr && decoder->decode != nullptr && decoder->release != nullptr;
}

/** True when the image is a usable pixel buffer. */
static bool image_valid(const MoTechImage *image) {
    bool pixels = image->rgba != nullptr && image->width > 0 && image->height > 0;
    return pixels && image->width <= MOTECH_RENDER_MAX_DIMENSION &&
           image->height <= MOTECH_RENDER_MAX_DIMENSION;
}

/** True when the value is a fraction from 0 to 1. */
static bool fraction_valid(float value) {
    return isfinite(value) && value >= 0.0f && value <= 1.0f;
}

/** Reads one pack file and decodes it. The caller owns the image on success. */
static int fetch(const MoTechPackApi *pack, const MoTechCursorDecoder *decoder, const char *path,
                 MoTechImage *out) {
    void *data = nullptr;
    size_t size = 0;
    int status = pack->read(pack->self, path, &data, &size);
    if (status != MOTECH_OK) {
        return failure(status, MOTECH_ERR_IO);
    }
    if (data == nullptr || size == 0) {
        if (data != nullptr) {
            pack->release(pack->self, data);
        }
        return MOTECH_ERR_FORMAT;
    }
    MoTechImage image = {0, 0, nullptr};
    status = decoder->decode(decoder->user, data, size, &image);
    pack->release(pack->self, data);
    if (status != MOTECH_OK) {
        return failure(status, MOTECH_ERR_FORMAT);
    }
    if (!image_valid(&image)) {
        decoder->release(decoder->user, &image);
        return MOTECH_ERR_FORMAT;
    }
    *out = image;
    return MOTECH_OK;
}

int motech_cursor_load(MoTechCursorSet *set, const MoTechPackApi *pack,
                       const MoTechCursorDecoder *decoder, uint64_t generation,
                       MoTechCursorHotspot hotspot) {
    if (set == nullptr || !fraction_valid(hotspot.x) || !fraction_valid(hotspot.y)) {
        return MOTECH_ERR_INVALID;
    }
    if (!pack_ready(pack) || !decoder_ready(decoder)) {
        return MOTECH_ERR_CONTRACT;
    }
    if (pack->exists(pack->self, MOTECH_CURSOR_PATH_NORMAL) == 0 ||
        pack->exists(pack->self, MOTECH_CURSOR_PATH_HOVER) == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechImage normal = {0, 0, nullptr};
    MoTechImage hover = {0, 0, nullptr};
    int status = fetch(pack, decoder, MOTECH_CURSOR_PATH_NORMAL, &normal);
    if (status != MOTECH_OK) {
        return status;
    }
    status = fetch(pack, decoder, MOTECH_CURSOR_PATH_HOVER, &hover);
    if (status != MOTECH_OK) {
        decoder->release(decoder->user, &normal);
        return status;
    }
    /* The caller may pass the decoder stored in the set, which unload clears. */
    MoTechCursorDecoder kept = *decoder;
    motech_cursor_unload(set);
    set->normal = normal;
    set->hover = hover;
    set->hotspot_x = hotspot.x;
    set->hotspot_y = hotspot.y;
    set->generation = generation;
    set->decoder = kept;
    set->loaded = true;
    return MOTECH_OK;
}

int motech_cursor_reload_if(MoTechCursorSet *set, const MoTechPackApi *pack,
                            const MoTechCursorDecoder *decoder, uint64_t generation,
                            bool *reloaded) {
    if (set == nullptr || reloaded == nullptr || !set->loaded) {
        return MOTECH_ERR_INVALID;
    }
    if (set->generation == generation) {
        *reloaded = false;
        return MOTECH_OK;
    }
    MoTechCursorHotspot hotspot = {set->hotspot_x, set->hotspot_y};
    int status = motech_cursor_load(set, pack, decoder, generation, hotspot);
    if (status != MOTECH_OK) {
        return status;
    }
    *reloaded = true;
    return MOTECH_OK;
}

void motech_cursor_unload(MoTechCursorSet *set) {
    if (set == nullptr || !set->loaded) {
        return;
    }
    set->decoder.release(set->decoder.user, &set->normal);
    set->decoder.release(set->decoder.user, &set->hover);
    memset(set, 0, sizeof(*set));
}

int motech_cursor_scale(float target_height, float reference_height) {
    bool finite = isfinite(target_height) && isfinite(reference_height);
    if (!finite || target_height <= 0.0f || reference_height <= 0.0f) {
        return 0;
    }
    double ratio = floor((double)target_height / (double)reference_height + 0.5);
    if (ratio > (double)MOTECH_CURSOR_MAX_SCALE) {
        return 0;
    }
    return ratio < 1.0 ? 1 : (int)ratio;
}

MoTechCursorKind motech_cursor_decide(bool pointer_present, bool hovering, bool custom_enabled,
                                      bool captured) {
    if (!pointer_present || !custom_enabled || captured) {
        return MOTECH_CURSOR_HIDDEN;
    }
    return hovering ? MOTECH_CURSOR_HOVER : MOTECH_CURSOR_NORMAL;
}

int motech_cursor_quad(const MoTechCursorSet *set, MoTechCursorKind kind,
                       const MoTechCursorPlace *place, MoTechQuad *out) {
    bool unset = set == nullptr || place == nullptr || out == nullptr;
    if (unset || !set->loaded) {
        return MOTECH_ERR_INVALID;
    }
    bool scaled = place->scale >= 1 && place->scale <= MOTECH_CURSOR_MAX_SCALE;
    bool finite = isfinite(place->x) && isfinite(place->y);
    if (!scaled || !finite) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechImage *image = nullptr;
    if (kind == MOTECH_CURSOR_NORMAL) {
        image = &set->normal;
    } else if (kind == MOTECH_CURSOR_HOVER) {
        image = &set->hover;
    } else {
        return MOTECH_ERR_INVALID;
    }
    float w = (float)image->width * (float)place->scale;
    float h = (float)image->height * (float)place->scale;
    MoTechQuad quad = {
        {place->x - set->hotspot_x * w, place->y - set->hotspot_y * h, w, h},
        {0.0f, 0.0f, 0.0f, 0.0f},
        image,
        {CHANNEL_FULL_VALUE, CHANNEL_FULL_VALUE, CHANNEL_FULL_VALUE, CHANNEL_FULL_VALUE}};
    *out = quad;
    return MOTECH_OK;
}
