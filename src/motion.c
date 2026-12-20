/*
 * handcam-tools — measures how the hand moves in the camera picture.
 *
 * The anti-lag calibration compares this with the mouse movement the editor
 * page sees; the time shift between the two is the camera's lag. Runs only
 * while calibrating.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "plugin.h"

#include <util/dstr.h>

#include <math.h>
#include <string.h>

#define LONGEST 96                /* px; the hand is a big blob, so small is enough */
#define MAX_SAMPLES (30 * 240)    /* 30 s at 240 fps */

struct sample {
	uint64_t time;
	float dx, dy; /* movement since the previous frame, px */
};

struct motion {
	gs_texrender_t *tex;
	gs_stagesurf_t *stage[2]; /* written one frame, read the next, so reading never stalls */
	uint64_t staged_at[2];
	uint64_t last;
	unsigned frames;
	uint32_t w, h;
	float *prev, *cur, *tmp;
	bool have_prev;
	struct sample *samples;
	size_t count;
};

struct motion *motion_create(void)
{
	struct motion *m = bzalloc(sizeof(*m));
	m->samples = bmalloc(sizeof(*m->samples) * MAX_SAMPLES);
	return m;
}

static void free_images(struct motion *m)
{
	for (int i = 0; i < 2; i++) {
		if (m->stage[i])
			gs_stagesurface_destroy(m->stage[i]);
		m->stage[i] = NULL;
	}
	bfree(m->prev);
	bfree(m->cur);
	bfree(m->tmp);
	m->prev = m->cur = m->tmp = NULL;
	m->have_prev = false;
	m->frames = 0;
}

void motion_destroy(struct motion *m)
{
	if (!m)
		return;
	free_images(m);
	if (m->tex)
		gs_texrender_destroy(m->tex);
	bfree(m->samples);
	bfree(m);
}

/* Two passes of a 1-2-1 blur: hides noise and makes gradients smooth. */
static void blur(float *img, float *tmp, int w, int h)
{
	for (int pass = 0; pass < 2; pass++) {
		for (int y = 0; y < h; y++) {
			const float *s = img + (size_t)y * w;
			float *d = tmp + (size_t)y * w;
			for (int x = 0; x < w; x++)
				d[x] = (s[x ? x - 1 : 0] + 2.0f * s[x] + s[x < w - 1 ? x + 1 : x]) * 0.25f;
		}
		for (int y = 0; y < h; y++) {
			const float *up = tmp + (size_t)(y ? y - 1 : 0) * w;
			const float *mid = tmp + (size_t)y * w;
			const float *down = tmp + (size_t)(y < h - 1 ? y + 1 : y) * w;
			float *d = img + (size_t)y * w;
			for (int x = 0; x < w; x++)
				d[x] = (up[x] + 2.0f * mid[x] + down[x]) * 0.25f;
		}
	}
}

/*
 * One least-squares optical-flow step over the whole picture (Lucas-Kanade).
 * The still mousepad doesn't change between frames, so only the hand counts.
 * The size of the result is rough, but calibration only needs its timing.
 */
static void measure(struct motion *m, uint64_t time)
{
	if (m->count >= MAX_SAMPLES)
		return;
	const int w = (int)m->w, h = (int)m->h;
	double a = 1.0, b = 0.0, c = 1.0, u = 0.0, v = 0.0;

	for (int y = 2; y < h - 2; y++) {
		const float *q = m->cur + (size_t)y * w;
		const float *p = m->prev + (size_t)y * w;
		for (int x = 2; x < w - 2; x++) {
			double gx = (q[x + 1] - q[x - 1] + p[x + 1] - p[x - 1]) * 0.25;
			double gy = (q[x + w] - q[x - w] + p[x + w] - p[x - w]) * 0.25;
			double d = q[x] - p[x];
			a += gx * gx;
			b += gx * gy;
			c += gy * gy;
			u += gx * d;
			v += gy * d;
		}
	}

	const double det = a * c - b * b;
	struct sample *s = &m->samples[m->count++];
	s->time = time;
	s->dx = (float)(-(c * u - b * v) / det);
	s->dy = (float)(-(a * v - b * u) / det);
}

static void read_back(struct motion *m, int slot)
{
	uint8_t *data;
	uint32_t linesize;
	if (!gs_stagesurface_map(m->stage[slot], &data, &linesize))
		return;
	for (uint32_t y = 0; y < m->h; y++) {
		const uint8_t *s = data + (size_t)y * linesize;
		float *d = m->cur + (size_t)y * m->w;
		for (uint32_t x = 0; x < m->w; x++, s += 4)
			d[x] = 0.3f * s[0] + 0.6f * s[1] + 0.1f * s[2];
	}
	gs_stagesurface_unmap(m->stage[slot]);
	blur(m->cur, m->tmp, (int)m->w, (int)m->h);

	if (m->have_prev)
		measure(m, m->staged_at[slot]);
	float *swap = m->prev;
	m->prev = m->cur;
	m->cur = swap;
	m->have_prev = true;
}

bool motion_is_current(const struct motion *m)
{
	return m->last == obs_get_video_frame_time();
}

void motion_render(struct motion *m, obs_source_t *filter)
{
	const uint64_t now = obs_get_video_frame_time();
	if (now == m->last)
		return; /* drawn more than once this frame (previews, projectors) */
	m->last = now;

	obs_source_t *target = obs_filter_get_target(filter);
	uint32_t sw = target ? obs_source_get_base_width(target) : 0;
	uint32_t sh = target ? obs_source_get_base_height(target) : 0;
	if (!sw || !sh)
		return;
	const double scale = (double)LONGEST / (double)(sw > sh ? sw : sh);
	uint32_t w = (uint32_t)fmax(8.0, round(sw * scale)), h = (uint32_t)fmax(8.0, round(sh * scale));

	if (!m->tex)
		m->tex = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	if (!m->stage[0] || w != m->w || h != m->h) {
		free_images(m);
		m->w = w;
		m->h = h;
		for (int i = 0; i < 2; i++)
			m->stage[i] = gs_stagesurface_create(w, h, GS_RGBA);
		m->prev = bmalloc(sizeof(float) * w * h);
		m->cur = bmalloc(sizeof(float) * w * h);
		m->tmp = bmalloc(sizeof(float) * w * h);
	}
	if (!m->tex || !m->stage[0] || !m->stage[1])
		return;

	const int slot = m->frames & 1;
	if (m->frames)
		read_back(m, !slot);
	if (!draw_filter_input(filter, m->tex, w, h))
		return;
	gs_stage_texture(m->stage[slot], gs_texrender_get_texture(m->tex));
	m->staged_at[slot] = now;
	m->frames++;
}

char *motion_result(const struct motion *m, double *t0_ms)
{
	struct dstr out = {0};
	const uint64_t t0 = m->count ? m->samples[0].time : 0;
	*t0_ms = (double)t0 / 1e6;
	for (size_t i = 0; i < m->count; i++) {
		const struct sample *s = &m->samples[i];
		dstr_catf(&out, "%.3f %.4f %.4f;", (double)(s->time - t0) / 1e6, s->dx, s->dy);
	}
	return out.array ? out.array : bstrdup("");
}
