#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef void SDL_Window;
static FILE *out;
static long frames, dump_at = -1;
static double last, t0;
static int vp_logged;
static float period;

#define AT(base, off, type) (*(type *)((char *)(base) + (off)))
#define SIM_ROOT 0x0918ac44
#define SCENE_ROOT 0x091984e0
#define CAMERA_ROOT 0x09186240
#define CAMERA_TYPE 0x091883c0
#define PLAYER_CAMERA_FN 0x0864fb50
#define COMPONENT_FN 0x085e2f20

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static FILE *log_file(void)
{
	if (!out) {
		const char *p = getenv("CQ_PROBE_LOG");
		out = p ? fopen(p, "a") : stderr;
		setvbuf(out, NULL, _IOLBF, 0);
		const char *d = getenv("CQ_PROBE_DUMP_FRAME");
		dump_at = d ? atol(d) : -1;
		const char *per = getenv("CQ_PROBE_PERIOD");
		period = per ? atof(per) : 0;
		t0 = now();
	}
	return out;
}

#define NEXT(name) static __typeof__(name) *real; if (!real) real = dlsym(RTLD_NEXT, #name)

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, uint32_t flags)
{
	NEXT(SDL_CreateWindow);
	fprintf(log_file(), "[window] w=%d h=%d flags=0x%x\n", w, h, flags);
	return real(title, x, y, w, h, flags);
}

int SDL_GL_SetSwapInterval(int interval)
{
	NEXT(SDL_GL_SetSwapInterval);
	int r = real(interval);
	fprintf(log_file(), "[swapinterval] set=%d ret=%d frame=%ld\n", interval, r, frames);
	return r;
}

void SDL_SetWindowSize(SDL_Window *win, int w, int h)
{
	NEXT(SDL_SetWindowSize);
	fprintf(log_file(), "[window] resize w=%d h=%d\n", w, h);
	real(win, w, h);
}

void glViewport(int x, int y, int w, int h)
{
	NEXT(glViewport);
	if (vp_logged < 400 && frames % 300 == 0) {
		vp_logged++;
		fprintf(log_file(), "[viewport] frame=%ld x=%d y=%d w=%d h=%d\n", frames, x, y, w, h);
	}
	real(x, y, w, h);
}

static void dump(const char *path)
{
	void (*rp)(int, int, int, int, unsigned, unsigned, void *) = dlsym(RTLD_DEFAULT, "glReadPixels");
	void (*gi)(unsigned, int *) = dlsym(RTLD_DEFAULT, "glGetIntegerv");
	int vp[4] = {0};
	if (!rp || !gi || !path)
		return;
	gi(0x0BA2, vp);
	size_t n = (size_t)vp[2] * vp[3] * 3;
	unsigned char *px = malloc(n);
	rp(0, 0, vp[2], vp[3], 0x1907, 0x1401, px);
	FILE *f = fopen(path, "wb");
	fprintf(f, "P6 %d %d 255\n", vp[2], vp[3]);
	for (int row = vp[3] - 1; row >= 0; row--)
		fwrite(px + (size_t)row * vp[2] * 3, 1, (size_t)vp[2] * 3, f);
	fclose(f);
	free(px);
	fprintf(log_file(), "[dump] frame=%ld w=%d h=%d path=%s\n", frames, vp[2], vp[3], path);
}

static void request(void)
{
	const char *req = getenv("CQ_PROBE_REQ");
	char name[512];
	FILE *f;
	if (!req || frames % 10 || !(f = fopen(req, "r")))
		return;
	int ok = fgets(name, sizeof name, f) != NULL;
	fclose(f);
	unlink(req);
	name[strcspn(name, "\n")] = 0;
	if (ok && name[0])
		dump(name);
}

static void *world(void)
{
	void *sim = *(void **)SIM_ROOT;
	void **worlds = sim ? AT(sim, 0xc, void **) : NULL;
	return worlds ? worlds[0] : NULL;
}

static void sim_state(void)
{
	void *w = world(), *sg = *(void **)SCENE_ROOT;
	if (!w || !sg)
		return;
	if (period > 0 && AT(w, 0xa3c, float) != period) {
		AT(w, 0xa3c, float) = period;
		AT(w, 0xa40, float) = 1 / period;
	}
	float *pos = &AT(sg, 0x800, float);
	fprintf(out, "[sim] n=%ld tick=%u time=%.4f period=%.5f x=%.3f y=%.3f z=%.3f\n", frames,
		AT(w, 0xa28, unsigned), AT(w, 0xa2c, double), AT(w, 0xa3c, float), pos[0], pos[1], pos[2]);
	void *cm = *(void **)CAMERA_ROOT, *ent = NULL, *cam = NULL;
	if (cm && frames % 60 == 0)
		ent = ((void *(*)(void *))PLAYER_CAMERA_FN)(cm);
	if (ent)
		cam = ((void *(*)(void *, void *))COMPONENT_FN)(ent, *(void **)CAMERA_TYPE);
	if (cam) {
		float *m = &AT(cam, 0xb0, float), *s = &AT(cam, 0x130, float);
		fprintf(out, "[camera] n=%ld w=%d h=%d fov=%.4f m00=%.5f m11=%.5f sim_m00=%.5f sim_m11=%.5f\n", frames,
			AT(cam, 0x78, int), AT(cam, 0x7c, int), AT(cam, 0x74, float), m[0], m[5], s[0], s[5]);
	}
}

void SDL_GL_SwapWindow(SDL_Window *win)
{
	NEXT(SDL_GL_SwapWindow);
	log_file();
	if (frames == dump_at)
		dump(getenv("CQ_PROBE_PPM"));
	request();
	sim_state();
	real(win);
	double t = now();
	if (frames > 0)
		fprintf(out, "[frame] n=%ld t=%.6f dt_ms=%.3f\n", frames, t - t0, (t - last) * 1e3);
	last = t;
	frames++;
}
