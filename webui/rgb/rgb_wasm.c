/* rgb_wasm.c - the keyboard's own lighting code (firmware/src/rgb_core.c) for the settings page's lighting preview,
 * built to webui/ui/rgb.wasm by webui/rgb/build.py. The page writes the settings and scenes into the buffers, calls
 * lp_frame and reads 104 x RGB. Scenes 0-3 are the keyboard's, scene 4 is the one in the page's editor. */
#include <string.h>
#include "rgb_core.h"
#include "rgb_layout.h"
#define EXPORT(name) __attribute__((export_name(name)))
#define LP_SCENES (RGB_SCENES + 1)

static kb_rgb_t r;
static kb_rgb2_t r2;
static rgb_scene_t scene[LP_SCENES], in;
static uint8_t px[RGB_LEDS][3];
static uint32_t version;

const rgb_scene_t *rgb_scene_get(int idx) { return idx >= 0 && idx < LP_SCENES ? &scene[idx] : 0; }
/* even only: rgb_core.c keys a scene as (version << 2) | index, and index 4 needs a third bit */
uint32_t rgb_scene_version(void) { return version * 2u; }

EXPORT("lp_rgb") uint8_t *lp_rgb(void) { return (uint8_t *)&r; }              /* 25 bytes, settings 487-511 */
EXPORT("lp_rgb2") uint8_t *lp_rgb2(void) { return (uint8_t *)&r2; }           /* 64 bytes, settings 1024-1087 */
EXPORT("lp_scene") uint8_t *lp_scene(void) { return (uint8_t *)&in; }         /* 224 bytes, taken by lp_scene_set */
EXPORT("lp_px") uint8_t *lp_px(void) { return (uint8_t *)px; }
EXPORT("lp_x") const uint8_t *lp_x(void) { return rgb_x; }                    /* LED places, quarter keys */
EXPORT("lp_y") const uint8_t *lp_y(void) { return rgb_y; }

/* -1: taken; else the first bad byte (nothing changed) */
EXPORT("lp_scene_set") int lp_scene_set(int idx)
{
    const int bad = idx < 0 || idx >= LP_SCENES ? 0 : rgb_scene_check(&in);
    if (bad >= 0) return bad;
    memcpy(&scene[idx], &in, sizeof in);
    version++;
    return -1;
}
EXPORT("lp_press") void lp_press(int key, uint32_t ms) { rgb_press(key, ms); }
EXPORT("lp_intro") void lp_intro(uint32_t ms, uint32_t len) { rgb_intro_start(ms, len); }
EXPORT("lp_playing") int lp_playing(void) { return rgb_intro_playing(); }
EXPORT("lp_frame") void lp_frame(uint32_t ms) { rgb_frame(&r, &r2, ms, px); rgb_cap(px, r.power); }
_Static_assert(sizeof(kb_rgb_t) == 25 && sizeof(kb_rgb2_t) == 64 && sizeof(rgb_scene_t) == 224, "layouts the page writes");
