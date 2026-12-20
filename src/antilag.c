/*
 * handcam-pin — anti-lag: shows everything except the handcam later, so the
 * picture matches a camera that arrives late.
 *
 * OBS draws a scene bottom to top, straight onto the canvas. A "layer" source
 * placed right under the handcam therefore sees everything below the handcam
 * as a finished picture. It keeps the last few of those pictures in video
 * memory and paints the oldest one back, and the handcam is then drawn on top,
 * live. That is one copy in and one copy out per frame, however many sources
 * the scene has.
 *
 * Users only flip a switch on the Handcam Pin filter. update_everything() then
 * adds the layer to each scene with that camera, keeps it in place, and delays
 * all audio by the same time.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "plugin.h"

#include <graphics/matrix4.h>

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define LAYER_ID "handcam_antilag_layer"
#define S_DELAY "delay_ms"
#define CHECK_INTERVAL 0.25f /* seconds between checks for changed scenes */

/* Kept in a source's private settings, which OBS saves together with its sync
 * offset, so we always know which part of the offset is ours: after a crash, a
 * restart or a switch to another scene collection. */
#define P_ADDED "handcam_pin_added_sync_ns"

static atomic_int filter_count;
static atomic_int layer_count;
static atomic_bool audio_shifted;
static atomic_bool dirty = true;
static atomic_bool queued;
static float since_check;

static uint32_t frames_for(double ms)
{
	const uint64_t interval = obs_get_frame_interval_ns();
	if (!interval || !isfinite(ms) || ms <= 0.0)
		return 0;
	return (uint32_t)llround(fmin(ms, LAG_MAX_MS) * 1e6 / (double)interval);
}

/* ------------------------------------------------------------------------ */
/* The layer source                                                         */

struct layer {
	obs_source_t *source;
	gs_effect_t *effect;
	_Atomic double delay_ms;

	/* Graphics context only. frames[0] is the oldest of `count` pictures. */
	gs_texture_t **frames;
	uint32_t count, capacity;
	uint32_t w, h;
	enum gs_color_format format;
	uint64_t last; /* OBS frame time of the newest picture */
	bool failed;
};

static atomic_llong buffer_bytes; /* video memory used by all layers */

static long long frame_bytes(const struct layer *l)
{
	return (long long)l->w * l->h * gs_get_format_bpp(l->format) / 8;
}

static void drop_oldest(struct layer *l)
{
	gs_texture_destroy(l->frames[0]);
	l->count--;
	memmove(l->frames, l->frames + 1, sizeof(*l->frames) * l->count);
	atomic_fetch_sub(&buffer_bytes, frame_bytes(l));
}

static void drop_all(struct layer *l)
{
	while (l->count)
		drop_oldest(l);
	l->failed = false;
}

static const char *layer_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("AntiLagLayer");
}

static void layer_update(void *data, obs_data_t *settings)
{
	struct layer *l = data;
	atomic_store(&l->delay_ms, obs_data_get_double(settings, S_DELAY));
}

static void *layer_create(obs_data_t *settings, obs_source_t *source)
{
	struct layer *l = bzalloc(sizeof(*l));
	l->source = source;

	char *path = obs_module_file("antilag.effect");
	char *errors = NULL;
	obs_enter_graphics();
	if (path)
		l->effect = gs_effect_create_from_file(path, &errors);
	obs_leave_graphics();
	if (!l->effect)
		blog(LOG_ERROR, LOG_PREFIX "failed to load effect '%s': %s", path ? path : "(not found)",
		     errors ? errors : "(no compiler output)");
	bfree(errors);
	bfree(path);

	layer_update(l, settings);
	atomic_fetch_add(&layer_count, 1);
	return l;
}

static void layer_destroy(void *data)
{
	struct layer *l = data;
	obs_enter_graphics();
	drop_all(l);
	if (l->effect)
		gs_effect_destroy(l->effect);
	obs_leave_graphics();
	bfree(l->frames);
	bfree(l);
	atomic_fetch_sub(&layer_count, 1);
}

/* Not shown anywhere: give the video memory back. */
static void layer_hide(void *data)
{
	obs_enter_graphics();
	drop_all(data);
	obs_leave_graphics();
}

static void layer_changed(void *data)
{
	UNUSED_PARAMETER(data);
	antilag_poke(); /* audio follows whatever is on air */
}

static uint32_t layer_width(void *data)
{
	UNUSED_PARAMETER(data);
	struct obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_width : 0;
}

static uint32_t layer_height(void *data)
{
	UNUSED_PARAMETER(data);
	struct obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_height : 0;
}

/* We draw in whatever space the canvas is in. Without this, OBS would have us
 * draw SDR into a texture of its own on an HDR canvas. */
static enum gs_color_space layer_color_space(void *data, size_t count, const enum gs_color_space *preferred)
{
	UNUSED_PARAMETER(data);
	return count ? preferred[0] : GS_CS_SRGB;
}

static obs_properties_t *layer_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();
	obs_properties_add_text(props, "info", obs_module_text("AntiLagLayerInfo"), OBS_TEXT_INFO);
	return props;
}

/* GS_CS_SRGB targets hold sRGB-encoded colors, the other spaces linear light. */
static void draw(struct layer *l, gs_texture_t *tex, bool from_linear, bool to_linear, float multiplier)
{
	const char *technique = from_linear == to_linear ? "Draw" : to_linear ? "Decode" : "Encode";
	const bool srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	gs_effect_set_texture(gs_effect_get_param_by_name(l->effect, "image"), tex);
	gs_effect_set_float(gs_effect_get_param_by_name(l->effect, "multiplier"), multiplier);
	while (gs_effect_loop(l->effect, technique))
		gs_draw_sprite(tex, 0, l->w, l->h);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(srgb);
}

/* True while a scene is being drawn 1:1 onto a canvas-sized texture, i.e. the
 * real output (or a transition of it) and not a scaled preview or projector. */
static bool drawing_canvas(uint32_t w, uint32_t h)
{
	gs_texture_t *rt = gs_get_render_target();
	if (!rt || gs_texture_get_width(rt) != w || gs_texture_get_height(rt) != h)
		return false;

	struct gs_rect vp;
	gs_get_viewport(&vp);
	if (vp.x != 0 || vp.y != 0 || vp.cx != (int)w || vp.cy != (int)h)
		return false;

	struct matrix4 now, identity;
	gs_matrix_get(&now);
	matrix4_identity(&identity);
	const float *a = (const float *)&now, *b = (const float *)&identity;
	for (int i = 0; i < 16; i++) {
		if (fabsf(a[i] - b[i]) > 1e-3f)
			return false;
	}
	return true;
}

/* Append a copy of the canvas as drawn so far, reusing the oldest texture if
 * the buffer is already full. */
static bool capture(struct layer *l, uint32_t wanted)
{
	gs_texture_t *rt = gs_get_render_target();
	gs_zstencil_t *zs = gs_get_zstencil_target();
	const enum gs_color_space space = gs_get_color_space();

	if (l->capacity < wanted) {
		l->frames = brealloc(l->frames, sizeof(*l->frames) * wanted);
		l->capacity = wanted;
	}

	gs_texture_t *tex;
	if (l->count >= wanted) {
		while (l->count > wanted) /* the delay was lowered */
			drop_oldest(l);
		tex = l->frames[0];
		l->count--;
		memmove(l->frames, l->frames + 1, sizeof(*l->frames) * l->count);
	} else {
		tex = gs_texture_create(l->w, l->h, l->format, 1, NULL, GS_RENDER_TARGET);
		if (!tex) {
			blog(LOG_ERROR, LOG_PREFIX "anti-lag: out of video memory, not delaying");
			drop_all(l);
			l->failed = true;
			return false;
		}
		atomic_fetch_add(&buffer_bytes, frame_bytes(l));
	}

	const bool keep_linear = l->format == GS_RGBA16F;
	gs_viewport_push();
	gs_projection_push();
	gs_matrix_push();
	gs_matrix_identity();
	gs_set_render_target_with_color_space(tex, NULL, keep_linear ? space : GS_CS_SRGB);
	gs_set_viewport(0, 0, (int)l->w, (int)l->h);
	gs_ortho(0.0f, (float)l->w, 0.0f, (float)l->h, -100.0f, 100.0f);
	draw(l, rt, space != GS_CS_SRGB, keep_linear, 1.0f);
	gs_set_render_target_with_color_space(rt, zs, space);
	gs_matrix_pop();
	gs_projection_pop();
	gs_viewport_pop();

	l->frames[l->count++] = tex;
	return true;
}

/* SDR fits 8 bits (10 on a 10/16-bit canvas); only HDR needs half floats. */
static enum gs_color_format buffer_format(const struct obs_video_info *ovi)
{
	if (ovi->colorspace == VIDEO_CS_2100_PQ || ovi->colorspace == VIDEO_CS_2100_HLG)
		return GS_RGBA16F;
	switch (ovi->output_format) {
	case VIDEO_FORMAT_I010:
	case VIDEO_FORMAT_P010:
	case VIDEO_FORMAT_I210:
	case VIDEO_FORMAT_I412:
	case VIDEO_FORMAT_YA2L:
	case VIDEO_FORMAT_P216:
	case VIDEO_FORMAT_P416:
		return GS_R10G10B10A2;
	default:
		return GS_RGBA;
	}
}

static void layer_render(void *data, gs_effect_t *unused)
{
	UNUSED_PARAMETER(unused);
	struct layer *l = data;
	struct obs_video_info ovi;
	const uint32_t delay = frames_for(atomic_load(&l->delay_ms));

	/* With a filter on it we'd be handed an empty texture, not the canvas. */
	if (!l->effect || !delay || obs_source_filter_count(l->source) || !obs_get_video_info(&ovi))
		return;

	const enum gs_color_format format = buffer_format(&ovi);
	const uint64_t now = obs_get_video_frame_time();
	const bool stale = now > l->last + 250000000ULL; /* wasn't drawn for a while */
	if (l->w != ovi.base_width || l->h != ovi.base_height || l->format != format || (l->count && stale)) {
		drop_all(l);
		l->w = ovi.base_width;
		l->h = ovi.base_height;
		l->format = format;
	}

	/* Once per OBS frame. Until the buffer is full the oldest picture stands still. */
	if (now != l->last && !l->failed && drawing_canvas(l->w, l->h)) {
		if (capture(l, delay + 1))
			l->last = now;
	}
	if (!l->count)
		return;

	const enum gs_color_space space = gs_get_color_space();
	const float multiplier = space == GS_CS_709_SCRGB ? obs_get_video_sdr_white_level() / 80.0f : 1.0f;
	draw(l, l->frames[0], l->format == GS_RGBA16F, space != GS_CS_SRGB, multiplier);
}

/* Hidden from the "add source" menu: the plugin adds and removes it itself. */
static struct obs_source_info layer_info = {
	.id = LAYER_ID,
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE |
			OBS_SOURCE_CAP_DISABLED,
	.get_name = layer_name,
	.create = layer_create,
	.destroy = layer_destroy,
	.update = layer_update,
	.hide = layer_hide,
	.activate = layer_changed,
	.deactivate = layer_changed,
	.get_width = layer_width,
	.get_height = layer_height,
	.get_properties = layer_properties,
	.video_render = layer_render,
	.video_get_color_space = layer_color_space,
	.icon_type = OBS_ICON_TYPE_CAMERA,
};

/* ------------------------------------------------------------------------ */
/* Finding handcams                                                         */

static bool is_layer(obs_source_t *source)
{
	const char *id = obs_source_get_unversioned_id(source);
	return id && strcmp(id, LAYER_ID) == 0;
}

static void check_filter(obs_source_t *parent, obs_source_t *filter, void *param)
{
	UNUSED_PARAMETER(parent);
	double *ms = param;
	const char *id = obs_source_get_unversioned_id(filter);
	if (!id || strcmp(id, FILTER_ID) != 0 || !obs_source_enabled(filter))
		return;
	obs_data_t *s = obs_source_get_settings(filter);
	if (obs_data_get_bool(s, S_LAG_ON))
		*ms = fmax(*ms, obs_data_get_double(s, S_LAG_MS));
	obs_data_release(s);
}

/* The lag set on this source, 0 if it isn't a handcam with anti-lag on. */
static double source_lag(obs_source_t *source)
{
	double ms = 0.0;
	obs_source_enum_filters(source, check_filter, &ms);
	return frames_for(ms) ? ms : 0.0;
}

/* Referenced copies of OBS's lists, so nothing is changed while OBS holds
 * their locks. */
struct list {
	void **items;
	size_t count, capacity;
};

static void list_add(struct list *l, void *item)
{
	if (l->count == l->capacity) {
		l->capacity = l->capacity ? l->capacity * 2 : 32;
		l->items = brealloc(l->items, sizeof(*l->items) * l->capacity);
	}
	l->items[l->count++] = item;
}

static bool list_has(const struct list *l, const void *item)
{
	for (size_t i = 0; i < l->count; i++) {
		if (l->items[i] == item)
			return true;
	}
	return false;
}

static bool add_source_ref(void *param, obs_source_t *source)
{
	obs_source_t *ref = obs_source_get_ref(source);
	if (ref)
		list_add(param, ref);
	return true;
}

static void free_sources(struct list *l)
{
	for (size_t i = 0; i < l->count; i++)
		obs_source_release(l->items[i]);
	bfree(l->items);
}

static bool add_item_ref(obs_scene_t *scene, obs_sceneitem_t *item, void *param)
{
	UNUSED_PARAMETER(scene);
	obs_sceneitem_addref(item);
	list_add(param, item);
	return true;
}

static void free_items(struct list *l)
{
	for (size_t i = 0; i < l->count; i++)
		obs_sceneitem_release(l->items[i]);
	bfree(l->items);
}

struct found {
	double ms;    /* largest lag of the handcams in here, 0 = none */
	bool visible; /* at least one of them can be seen */
};

/* Look for handcams in a source, including inside groups and nested scenes. */
static void find_handcams(obs_source_t *source, bool visible, int depth, struct found *f)
{
	const double ms = source_lag(source);
	if (ms > 0.0) {
		f->ms = fmax(f->ms, ms);
		f->visible |= visible;
	}
	obs_scene_t *scene = obs_scene_from_source(source);
	if (!scene)
		scene = obs_group_from_source(source);
	if (!scene || depth > 8)
		return;
	struct list items = {0};
	obs_scene_enum_items(scene, add_item_ref, &items);
	for (size_t i = 0; i < items.count; i++)
		find_handcams(obs_sceneitem_get_source(items.items[i]),
			      visible && obs_sceneitem_visible(items.items[i]), depth + 1, f);
	free_items(&items);
}

/* ------------------------------------------------------------------------ */
/* Keeping scenes and audio up to date (UI thread)                          */

static obs_source_t *new_layer(double ms)
{
	const char *base = obs_module_text("AntiLagLayer");
	char name[256];
	snprintf(name, sizeof(name), "%s", base);
	for (int n = 2;; n++) {
		obs_source_t *taken = obs_get_source_by_name(name);
		if (!taken)
			break;
		obs_source_release(taken);
		snprintf(name, sizeof(name), "%s %d", base, n);
	}
	obs_data_t *s = obs_data_create();
	obs_data_set_double(s, S_DELAY, ms);
	obs_source_t *layer = obs_source_create(LAYER_ID, name, s, NULL);
	obs_data_release(s);
	return layer;
}

/* Full canvas, plain blending, locked: anything else would shift the picture
 * or make OBS draw us into a texture of our own. Only touches what is off. */
static void pin_layer_item(obs_sceneitem_t *item)
{
	struct obs_transform_info t;
	obs_sceneitem_get_info2(item, &t);
	const bool moved = fabsf(t.pos.x) > 0.01f || fabsf(t.pos.y) > 0.01f || fabsf(t.rot) > 0.001f ||
			   fabsf(t.scale.x - 1.0f) > 0.0001f || fabsf(t.scale.y - 1.0f) > 0.0001f ||
			   t.bounds_type != OBS_BOUNDS_NONE || t.alignment != (OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	if (moved) {
		memset(&t, 0, sizeof(t));
		vec2_set(&t.scale, 1.0f, 1.0f);
		t.alignment = OBS_ALIGN_LEFT | OBS_ALIGN_TOP;
		t.bounds_type = OBS_BOUNDS_NONE;
		obs_sceneitem_set_info2(item, &t);
	}

	struct obs_sceneitem_crop crop;
	obs_sceneitem_get_crop(item, &crop);
	if (crop.left || crop.top || crop.right || crop.bottom) {
		memset(&crop, 0, sizeof(crop));
		obs_sceneitem_set_crop(item, &crop);
	}
	if (obs_sceneitem_get_scale_filter(item) != OBS_SCALE_DISABLE)
		obs_sceneitem_set_scale_filter(item, OBS_SCALE_DISABLE);
	if (obs_sceneitem_get_blending_mode(item) != OBS_BLEND_NORMAL)
		obs_sceneitem_set_blending_mode(item, OBS_BLEND_NORMAL);
	if (obs_sceneitem_get_blending_method(item) != OBS_BLEND_METHOD_DEFAULT)
		obs_sceneitem_set_blending_method(item, OBS_BLEND_METHOD_DEFAULT);
	if (!obs_sceneitem_locked(item))
		obs_sceneitem_set_locked(item, true);
}

struct insert {
	obs_source_t *layer;
	int position;
	bool visible;
};

static void insert_layer(void *param, obs_scene_t *scene)
{
	struct insert *in = param;
	obs_sceneitem_t *item = obs_scene_add(scene, in->layer);
	if (!item)
		return;
	pin_layer_item(item);
	obs_sceneitem_set_visible(item, in->visible);
	obs_sceneitem_set_order_position(item, in->position);
}

/* used: layers other scenes already have (a duplicated scene shares them, but
 * every scene needs its own buffer). */
static void update_scene(obs_source_t *scene_source, struct list *used)
{
	obs_scene_t *scene = obs_scene_from_source(scene_source);
	if (!scene)
		return;

	struct list items = {0}; /* bottom to top */
	obs_scene_enum_items(scene, add_item_ref, &items);

	struct found cams = {0};
	obs_sceneitem_t *lowest = NULL, *layer = NULL, *under_lowest = NULL, *previous = NULL;
	bool anything_below = false;

	for (size_t i = 0; i < items.count; i++) {
		obs_sceneitem_t *item = items.items[i];
		obs_source_t *source = obs_sceneitem_get_source(item);
		if (is_layer(source)) {
			if (layer || list_has(used, source)) {
				obs_sceneitem_remove(item);
				continue;
			}
			layer = item;
		} else {
			struct found here = {0};
			find_handcams(source, obs_sceneitem_visible(item), 0, &here);
			if (here.ms > 0.0) {
				cams.ms = fmax(cams.ms, here.ms);
				cams.visible |= here.visible;
				if (!lowest) {
					lowest = item;
					under_lowest = previous;
				}
			} else if (!lowest && (obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO)) {
				anything_below = true;
			}
		}
		previous = item;
	}

	if (!lowest || !anything_below) {
		if (layer)
			obs_sceneitem_remove(layer);
	} else if (!layer) {
		struct insert in = {new_layer(cams.ms), obs_sceneitem_get_order_position(lowest), cams.visible};
		if (in.layer) {
			obs_scene_atomic_update(scene, insert_layer, &in);
			list_add(used, in.layer); /* only compared, the scene keeps it alive */
			obs_source_release(in.layer);
		}
	} else {
		obs_source_t *source = obs_sceneitem_get_source(layer);
		list_add(used, source);
		if (under_lowest != layer) { /* something was moved */
			const int from = obs_sceneitem_get_order_position(layer);
			const int to = obs_sceneitem_get_order_position(lowest);
			obs_sceneitem_set_order_position(layer, from > to ? to : to - 1);
		}
		pin_layer_item(layer);
		if (obs_sceneitem_visible(layer) != cams.visible)
			obs_sceneitem_set_visible(layer, cams.visible);

		obs_data_t *s = obs_source_get_settings(source);
		if (fabs(obs_data_get_double(s, S_DELAY) - cams.ms) > 0.0001) {
			obs_data_t *change = obs_data_create();
			obs_data_set_double(change, S_DELAY, cams.ms);
			obs_source_update(source, change);
			obs_data_release(change);
		}
		obs_data_release(s);
	}
	free_items(&items);
}

/* Give every audio source the same extra delay as the picture. Positive sync
 * offsets cost OBS nothing: it just mixes the samples in later. */
static void update_audio(void)
{
	struct list sources = {0};
	obs_enum_sources(add_source_ref, &sources);

	double ms = 0.0;
	for (size_t i = 0; i < sources.count; i++) {
		if (obs_source_active(sources.items[i]))
			ms = fmax(ms, source_lag(sources.items[i]));
	}
	/* Whole milliseconds, which is what OBS's audio settings show. */
	const int64_t delay = (int64_t)((frames_for(ms) * obs_get_frame_interval_ns() + 500000) / 1000000) * 1000000;

	for (size_t i = 0; i < sources.count; i++) {
		obs_source_t *source = sources.items[i];
		const uint32_t flags = obs_source_get_output_flags(source);
		if (!(flags & OBS_SOURCE_AUDIO) || (flags & OBS_SOURCE_COMPOSITE))
			continue;
		/* The camera's own microphone stays with the camera. */
		int64_t wanted = source_lag(source) > 0.0 ? 0 : delay;

		obs_data_t *priv = obs_source_get_private_settings(source);
		const int64_t added = obs_data_get_int(priv, P_ADDED);
		const int64_t current = obs_source_get_sync_offset(source);
		/* OBS ignores a change that starts at exactly 0 while the source is
		 * playing (obs-source.c, last_sync_offset). So go to 1 ns first; the
		 * next check, some audio packets later, sets the real value. */
		if (current == 0 && wanted)
			wanted = 1;
		if (added != wanted) {
			obs_source_set_sync_offset(source, current - added + wanted);
			if (wanted)
				obs_data_set_int(priv, P_ADDED, wanted);
			else
				obs_data_erase(priv, P_ADDED);
		}
		obs_data_release(priv);
	}
	atomic_store(&audio_shifted, delay != 0);
	free_sources(&sources);
}

static void update_everything(void *unused)
{
	UNUSED_PARAMETER(unused);
	atomic_store(&queued, false);

	struct list scenes = {0}, used = {0};
	obs_enum_scenes(add_source_ref, &scenes);
	for (size_t i = 0; i < scenes.count; i++)
		update_scene(scenes.items[i], &used);
	bfree(used.items);
	free_sources(&scenes);
	update_audio();
}

/* Scenes can change in many ways (edits, undo, scripts, websocket clients), so
 * look a few times a second instead of chasing every signal. It only reads
 * lists, and it doesn't run at all without a Handcam Pin filter. */
static void on_tick(void *unused, float seconds)
{
	UNUSED_PARAMETER(unused);
	since_check += seconds;
	const bool in_use = atomic_load(&filter_count) || atomic_load(&layer_count) || atomic_load(&audio_shifted);
	if (!atomic_exchange(&dirty, false) && !(in_use && since_check >= CHECK_INTERVAL))
		return;
	since_check = 0.0f;
	if (!atomic_exchange(&queued, true))
		obs_queue_task(OBS_TASK_UI, update_everything, NULL, false);
}

/* ------------------------------------------------------------------------ */

void antilag_count_filter(int change)
{
	atomic_fetch_add(&filter_count, change);
	antilag_poke();
}

void antilag_poke(void)
{
	atomic_store(&dirty, true);
}

void antilag_status(obs_source_t *handcam, obs_data_t *response)
{
	obs_data_set_double(response, "frame_ms", (double)obs_get_frame_interval_ns() / 1e6);
	obs_data_set_int(response, "frames", frames_for(source_lag(handcam)));
	obs_data_set_double(response, "max_ms", LAG_MAX_MS);
	obs_data_set_bool(response, "on_air", obs_source_active(handcam));
	obs_data_set_bool(response, "audio", atomic_load(&audio_shifted));
	obs_data_set_int(response, "memory", atomic_load(&buffer_bytes));
}

void antilag_load(void)
{
	obs_register_source(&layer_info);
	obs_add_tick_callback(on_tick, NULL);
}

void antilag_unload(void)
{
	obs_remove_tick_callback(on_tick, NULL);
}
