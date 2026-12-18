/* rgb_eq.c - host wrapper for test_rgb_scene.py: one rgb_core.c (the current one, or the reference copy of the
 * renderer from before scenes drew the built-in effects, ref/rgb_core_builtin_ref.c) behind three plain functions.
 * The scene store is a stub (empty scenes), so effect 7 draws the plain colour in both. */
#include <string.h>
#include "rgb_core.h"
#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

static rgb_scene_t empty;
const rgb_scene_t *rgb_scene_get(int idx) { return idx >= 0 && idx < RGB_SCENES ? &empty : 0; }
uint32_t rgb_scene_version(void) { return 0; }

/* r: kb_rgb_t (25 bytes), r2: kb_rgb2_t (64 bytes), px: 104 x 3 */
EXPORT void eq_render(const uint8_t *r, const uint8_t *r2, uint32_t ms, uint8_t *px)
{
    kb_rgb_t a;
    kb_rgb2_t b;
    memcpy(&a, r, sizeof a);
    memcpy(&b, r2, sizeof b);
    rgb_render(&a, &b, ms, (uint8_t (*)[3])px);
}
EXPORT void eq_press(int key, uint32_t ms) { rgb_press(key, ms); }
#ifndef EQ_REF
EXPORT void eq_builtin(const uint8_t *r, const uint8_t *r2, uint8_t *out)   /* the built-in settings as a scene */
{
    kb_rgb_t a;
    kb_rgb2_t b;
    memcpy(&a, r, sizeof a);
    memcpy(&b, r2, sizeof b);
    rgb_builtin_scene(&a, &b, (rgb_scene_t *)(void *)out);
}
#endif
EXPORT int eq_sizes(void) { return (int)(sizeof(kb_rgb_t) * 1000 + sizeof(kb_rgb2_t)); }
