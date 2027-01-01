/* The names of music cues and the stack of the cues that wait. */
#include "motech/music_stack.h"

#include <string.h>

/** Tells whether c may stand in a part of a cue name. */
static bool part_char(char c) {
    const bool lower = c >= 'a' && c <= 'z';
    const bool digit = c >= '0' && c <= '9';
    const bool joiner = c == '_' || c == '-';
    return lower || digit || joiner;
}

bool motech_music_cue_valid(const char *cue) {
    size_t part = 0;
    for (size_t i = 0; cue != nullptr && i < MOTECH_MUSIC_CUE_MAX; i++) {
        if (part_char(cue[i])) {
            part++;
            continue;
        }
        const bool ends = cue[i] == '\0';
        const bool parts = cue[i] == '/';
        const bool known = ends || parts;
        if (part == 0 || !known) {
            return false;
        }
        if (ends) {
            return true;
        }
        part = 0;
    }
    return false;
}

/** Tells whether a context names a cue and a path that ends. */
static bool context_valid(const MoTechMusicContext *context) {
    return context != nullptr && motech_music_cue_valid(context->cue) &&
           memchr(context->path, '\0', sizeof context->path) != nullptr;
}

int motech_music_stack_push(MoTechMusicStack *stack, const MoTechMusicContext *next,
                            size_t left_frame) {
    if (stack == nullptr || !context_valid(next)) {
        return MOTECH_ERR_INVALID;
    }
    if (stack->depth >= MOTECH_MUSIC_STACK_DEPTH) {
        return MOTECH_ERR_FULL;
    }
    const MoTechMusicContext copy = *next; /* next may be the top of this stack */
    if (stack->depth > 0) {
        stack->contexts[stack->depth - 1].start_frame = left_frame;
    }
    stack->contexts[stack->depth] = copy;
    stack->depth++;
    return MOTECH_OK;
}

int motech_music_stack_pop(MoTechMusicStack *stack, MoTechMusicContext *back) {
    if (stack == nullptr || back == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (stack->depth == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    stack->depth--;
    stack->contexts[stack->depth] = (MoTechMusicContext){0};
    const MoTechMusicContext *top = motech_music_stack_top(stack);
    *back = top != nullptr ? *top : (MoTechMusicContext){0};
    return MOTECH_OK;
}

int motech_music_stack_replace(MoTechMusicStack *stack, const MoTechMusicContext *next) {
    if (stack == nullptr || !context_valid(next)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechMusicContext copy = *next;
    stack->depth = stack->depth > 0 ? stack->depth : 1;
    stack->contexts[stack->depth - 1] = copy;
    return MOTECH_OK;
}

const MoTechMusicContext *motech_music_stack_top(const MoTechMusicStack *stack) {
    if (stack == nullptr || stack->depth == 0) {
        return nullptr;
    }
    return &stack->contexts[stack->depth - 1];
}
