/*
 * handcam-tools — records mouse movement while calibrating anti-lag.
 *
 * The editor page can do this too, but inside an OBS dock it can't lock the
 * pointer (CEF doesn't support it), so strokes that leave the dock would be
 * lost. On Windows, raw input gives us every movement wherever the pointer is,
 * stamped with the same clock as the camera. Other systems use the page.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <sys/stat.h> /* before util/platform.h (declares os_stat) */

#include "plugin.h"

#ifdef _WIN32

#include <util/dstr.h>
#include <util/platform.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define MAX_SAMPLES 16384           /* 30 s at one per STEP_NS */
#define STEP_NS 2000000ULL          /* merge reports closer than this (8 kHz mice) */

struct sample {
	uint64_t time;
	double x, y;
};

struct mouse {
	HANDLE thread, ready;
	DWORD thread_id;
	bool ok;
	CRITICAL_SECTION lock; /* guards the rest */
	struct sample samples[MAX_SAMPLES];
	size_t count;
	double x, y;
	LONG last_x, last_y; /* for devices that report positions (remote desktop, tablets) */
	bool have_last;
};

static void on_input(struct mouse *m, HRAWINPUT handle)
{
	const uint64_t now = os_gettime_ns();
	RAWINPUT in;
	UINT size = sizeof(in);
	if (GetRawInputData(handle, RID_INPUT, &in, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1 ||
	    in.header.dwType != RIM_TYPEMOUSE)
		return;

	double dx = in.data.mouse.lLastX, dy = in.data.mouse.lLastY;
	if (in.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) {
		/* 0..65535 across the screen */
		const LONG x = in.data.mouse.lLastX, y = in.data.mouse.lLastY;
		dx = m->have_last ? (x - m->last_x) * (double)GetSystemMetrics(SM_CXSCREEN) / 65536.0 : 0.0;
		dy = m->have_last ? (y - m->last_y) * (double)GetSystemMetrics(SM_CYSCREEN) / 65536.0 : 0.0;
		m->last_x = x;
		m->last_y = y;
		m->have_last = true;
	}
	if (dx == 0.0 && dy == 0.0)
		return; /* a click or the wheel */

	EnterCriticalSection(&m->lock);
	m->x += dx;
	m->y += dy;
	if (m->count && now - m->samples[m->count - 1].time < STEP_NS) {
		m->samples[m->count - 1].x = m->x;
		m->samples[m->count - 1].y = m->y;
	} else if (m->count < MAX_SAMPLES) {
		m->samples[m->count++] = (struct sample){now, m->x, m->y};
	}
	LeaveCriticalSection(&m->lock);
}

static DWORD WINAPI listen(void *param)
{
	struct mouse *m = param;
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); /* for exact times */
	HWND window = CreateWindowExW(0, L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
	RAWINPUTDEVICE device = {.usUsagePage = 1, .usUsage = 2, .dwFlags = RIDEV_INPUTSINK, .hwndTarget = window};
	m->ok = window && RegisterRawInputDevices(&device, 1, sizeof(device));
	SetEvent(m->ready);

	MSG msg;
	while (m->ok && GetMessageW(&msg, NULL, 0, 0) > 0) {
		if (msg.message == WM_INPUT)
			on_input(m, (HRAWINPUT)msg.lParam);
		DispatchMessageW(&msg); /* also lets Windows free the input */
	}

	if (m->ok) {
		device.dwFlags = RIDEV_REMOVE;
		device.hwndTarget = NULL;
		RegisterRawInputDevices(&device, 1, sizeof(device));
	}
	if (window)
		DestroyWindow(window);
	return 0;
}

struct mouse *mouse_start(void)
{
	struct mouse *m = bzalloc(sizeof(*m));
	InitializeCriticalSection(&m->lock);
	m->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
	m->thread = CreateThread(NULL, 0, listen, m, 0, &m->thread_id);
	if (m->thread)
		WaitForSingleObject(m->ready, INFINITE);
	if (!m->ok) {
		mouse_stop(m);
		mouse_free(m);
		return NULL;
	}
	return m;
}

void mouse_stop(struct mouse *m)
{
	if (!m || !m->thread)
		return;
	PostThreadMessageW(m->thread_id, WM_QUIT, 0, 0);
	WaitForSingleObject(m->thread, INFINITE);
	CloseHandle(m->thread);
	m->thread = NULL;
}

void mouse_free(struct mouse *m)
{
	if (!m)
		return;
	CloseHandle(m->ready);
	DeleteCriticalSection(&m->lock);
	bfree(m);
}

size_t mouse_count(struct mouse *m)
{
	EnterCriticalSection(&m->lock);
	const size_t count = m->count;
	LeaveCriticalSection(&m->lock);
	return count;
}

char *mouse_result(struct mouse *m, double t0_ms)
{
	struct dstr out = {0};
	EnterCriticalSection(&m->lock);
	for (size_t i = 0; i < m->count; i++) {
		const struct sample *s = &m->samples[i];
		dstr_catf(&out, "%.3f %.1f %.1f;", (double)s->time / 1e6 - t0_ms, s->x, s->y);
	}
	LeaveCriticalSection(&m->lock);
	return out.array ? out.array : bstrdup("");
}

#else

struct mouse *mouse_start(void)
{
	return NULL;
}

void mouse_stop(struct mouse *m)
{
	UNUSED_PARAMETER(m);
}

void mouse_free(struct mouse *m)
{
	UNUSED_PARAMETER(m);
}

size_t mouse_count(struct mouse *m)
{
	UNUSED_PARAMETER(m);
	return 0;
}

char *mouse_result(struct mouse *m, double t0_ms)
{
	UNUSED_PARAMETER(m);
	UNUSED_PARAMETER(t0_ms);
	return NULL;
}

#endif
