/*
 * handcam-tools — shared declarations.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <obs-module.h>

/* From when the plugin was called Handcam Pin. Saved in scene collections, so it stays. */
#define FILTER_ID "handcam_pin"
#define LOG_PREFIX "[handcam-tools] "

/* Anti-lag settings. They live on the Handcam Tools filter. */
#define S_LAG_ON "lag_on"
#define S_LAG_MS "lag_ms"
#define LAG_MAX_MS 1000.0

/* ---- antilag.c: delays everything but the handcam ---- */

void antilag_load(void);
void antilag_unload(void);
/* A Handcam Tools filter was created (+1) or destroyed (-1). */
void antilag_count_filter(int change);
/* Settings changed: apply them on the next frame instead of the next check. */
void antilag_poke(void);
/* Adds what anti-lag is doing to the answer of the vendor request "GetStatus". */
void antilag_status(obs_source_t *handcam, obs_data_t *response);

/* ---- motion.c: how the hand moves in the camera picture (for calibration) ---- */

struct motion;

struct motion *motion_create(void);
void motion_destroy(struct motion *m); /* call inside the graphics context */
/* Call while rendering the filter: measures its input once per OBS frame. */
void motion_render(struct motion *m, obs_source_t *filter);
/* This OBS frame was already measured. */
bool motion_is_current(const struct motion *m);
/* "t dx dy;..." (t in ms after *t0_ms), bfree it. Not while motion_render() may run. */
char *motion_result(const struct motion *m, double *t0_ms);

/* ---- mouse.c: the mouse's own movement (for calibration, Windows only) ---- */

struct mouse;

struct mouse *mouse_start(void); /* NULL if not supported: the editor page records it then */
void mouse_stop(struct mouse *m); /* stop recording; what was recorded stays readable */
void mouse_free(struct mouse *m); /* after mouse_stop() */
size_t mouse_count(struct mouse *m);
/* "t x y;..." (t in ms after t0_ms, on the same clock as motion_result), bfree it. */
char *mouse_result(struct mouse *m, double t0_ms);

/* ---- handcam-tools.c ---- */

/* Draw a filter's input (its source plus any filters before it), scaled to cx x cy. */
bool draw_filter_input(obs_source_t *filter, gs_texrender_t *into, uint32_t cx, uint32_t cy);
