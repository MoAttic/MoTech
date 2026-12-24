#ifndef MOTECH_TEST_REF_ANIMATION_H
#define MOTECH_TEST_REF_ANIMATION_H

#include "motech/animation.h"

/*
 * Minimal reference Animation plugin: one skeleton, one clip, straight blends between keys and no
 * solvers. It proves the plugin seam without an engine.
 */
typedef struct RefAnimation RefAnimation;

RefAnimation *ref_animation_create(void);
void ref_animation_destroy(RefAnimation *animation);
void ref_animation_api(RefAnimation *animation, MoTechAnimationApi *out);

#endif
