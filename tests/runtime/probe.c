#define _GNU_SOURCE
#include <dlfcn.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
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
static float period;

#define AT(base, off, type) (*(type *)((char *)(base) + (off)))
struct game {
	const char *name;
	uintptr_t sim_root, scene_root, camera_root, camera_type;
	uintptr_t player_camera_fn, component_fn, script_state_fn;
	uintptr_t load_string_fn, pcall_fn, to_string_fn, set_top_fn;
	unsigned player_pos;
};

static const struct game games[] = {
	{"cq1", 0x0918ac44, 0x091984e0, 0x09186240, 0x091883c0, 0x0864fb50, 0x085e2f20, 0x08739940,
	 0x08dec200, 0x08df54d0, 0x08df3ae0, 0x08df2900, 0x800},
	{"cq2", 0x08c6a5b0, 0x08c77510, 0x08c61958, 0x08c61d70, 0x080f6e50, 0x08180ea4, 0x0818beec,
	 0x088681c0, 0x0885b420, 0x0885a920, 0x0885a3e0, 0x930},
};
static const struct game *G;

#define SIM_ROOT (G->sim_root)
#define SCENE_ROOT (G->scene_root)
#define CAMERA_ROOT (G->camera_root)
#define CAMERA_TYPE (G->camera_type)
#define PLAYER_CAMERA_FN (G->player_camera_fn)
#define COMPONENT_FN (G->component_fn)
#define SCRIPT_STATE_FN (G->script_state_fn)
#define LOAD_STRING_FN (G->load_string_fn)
#define PCALL_FN (G->pcall_fn)
#define TO_STRING_FN (G->to_string_fn)
#define SET_TOP_FN (G->set_top_fn)

// unset means the first game so older runs behave as before
static void pick_game(void)
{
	const char *want = getenv("CQ_PROBE_GAME");
	for (unsigned i = 0; i < sizeof games / sizeof *games; i++)
		if (!want || !strcmp(want, games[i].name)) {
			G = &games[i];
			break;
		}
	fprintf(out, G ? "[probe] game=%s\n" : "[probe] refused: unknown game=%s, game hooks off\n", G ? G->name : want);
}

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void on_crash(int sig, siginfo_t *info, void *ctx)
{
	greg_t *r = ((ucontext_t *)ctx)->uc_mcontext.gregs;
	uint32_t *sp = (uint32_t *)r[REG_ESP];
	if (out) {
		fprintf(out, "[crash] signal=%d addr=%p eip=0x%08x esp=0x%08x eax=0x%08x ebx=0x%08x ecx=0x%08x edx=0x%08x esi=0x%08x edi=0x%08x ebp=0x%08x\n",
			sig, info->si_addr, r[REG_EIP], r[REG_ESP], r[REG_EAX], r[REG_EBX], r[REG_ECX], r[REG_EDX], r[REG_ESI], r[REG_EDI], r[REG_EBP]);
		for (int i = 0; i < 48; i++)
			if (sp[i] >= 0x08048000 && sp[i] < 0x09174000)
				fprintf(out, "[crash] stack+0x%02x=0x%08x\n", i * 4, sp[i]);
		fflush(out);
	}
	signal(sig, SIG_DFL);
	raise(sig);
}

static FILE *log_file(void)
{
	if (!out) {
		const char *p = getenv("CQ_PROBE_LOG");
		out = p ? fopen(p, "a") : stderr;
		setvbuf(out, NULL, _IOLBF, 0);
		struct sigaction sa = {0};
		sa.sa_sigaction = on_crash;
		sa.sa_flags = SA_SIGINFO;
		sigaction(SIGSEGV, &sa, NULL);
		const char *d = getenv("CQ_PROBE_DUMP_FRAME");
		dump_at = d ? atol(d) : -1;
		const char *per = getenv("CQ_PROBE_PERIOD");
		period = per ? atof(per) : 0;
		t0 = now();
		pick_game();
	}
	return out;
}

#define NEXT(name) static __typeof__(name) *real; if (!real) real = dlsym(RTLD_NEXT, #name)

static void log_sdl(void)
{
	void (*version)(uint8_t *) = dlsym(RTLD_DEFAULT, "SDL_GetVersion");
	uint8_t v[3] = {0};
	char line[512], path[512] = "?";
	FILE *maps = fopen("/proc/self/maps", "r");
	while (maps && fgets(line, sizeof line, maps))
		if (strstr(line, "libSDL2") && sscanf(line, "%*s %*s %*s %*s %*s %511s", path) == 1)
			break;
	if (maps)
		fclose(maps);
	if (version)
		version(v);
	fprintf(log_file(), "[sdl] version=%d.%d.%d path=%s\n", v[0], v[1], v[2], path);
}

SDL_Window *SDL_CreateWindow(const char *title, int x, int y, int w, int h, uint32_t flags)
{
	NEXT(SDL_CreateWindow);
	static int logged;
	if (!logged++)
		log_sdl();
	fprintf(log_file(), "[window] w=%d h=%d flags=0x%x\n", w, h, flags);
	return real(title, x, y, w, h, flags);
}

typedef struct { uint32_t format; int w, h, refresh_rate; void *driverdata; } DisplayMode;

DisplayMode *SDL_GetClosestDisplayMode(int display, const DisplayMode *want, DisplayMode *got)
{
	NEXT(SDL_GetClosestDisplayMode);
	DisplayMode *r = real(display, want, got);
	fprintf(log_file(), "[mode] closest want=%dx%d@%d got=%dx%d@%d ok=%d\n", want->w, want->h, want->refresh_rate,
		r ? r->w : 0, r ? r->h : 0, r ? r->refresh_rate : 0, r != NULL);
	return r;
}

int SDL_GetDisplayMode(int display, int index, DisplayMode *mode)
{
	NEXT(SDL_GetDisplayMode);
	int r = real(display, index, mode);
	fprintf(log_file(), "[mode] list index=%d mode=%dx%d@%d ret=%d\n", index, mode->w, mode->h, mode->refresh_rate, r);
	return r;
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
	static int seen[256][4], nseen;
	NEXT(glViewport);
	int i = 0;
	while (i < nseen && (seen[i][0] != x || seen[i][1] != y || seen[i][2] != w || seen[i][3] != h))
		i++;
	if (i == nseen && nseen < 256) {
		seen[nseen][0] = x, seen[nseen][1] = y, seen[nseen][2] = w, seen[nseen][3] = h;
		nseen++;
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

static char *save_path(const char *name)
{
	static char path[1024];
	const char *dir = getenv("CQ_PROBE_SAVES");
	snprintf(path, sizeof path, "%s/%s", dir ? dir : "/nonexistent", name);
	return path;
}

static int store_write(void *self, const char *name, const void *data, int size)
{
	FILE *f = fopen(save_path(name), "wb");
	int ok = f && fwrite(data, 1, size, f) == (size_t)size;
	if (f)
		fclose(f);
	fprintf(log_file(), "[save] write name=%s size=%d ok=%d\n", name, size, ok);
	return ok;
}

static int store_read(void *self, const char *name, void *data, int size)
{
	FILE *f = fopen(save_path(name), "rb");
	int n = f ? (int)fread(data, 1, size, f) : 0;
	if (f)
		fclose(f);
	fprintf(log_file(), "[save] read name=%s size=%d got=%d\n", name, size, n);
	return n;
}

static int store_size(void *self, const char *name)
{
	struct stat st;
	return stat(save_path(name), &st) ? 0 : (int)st.st_size;
}

static long long store_time(void *self, const char *name)
{
	struct stat st;
	return stat(save_path(name), &st) ? 0 : st.st_mtime;
}

static int store_zero(void *self)
{
	return 0;
}

static int store_quota(void *self, int *total, int *avail)
{
	*total = *avail = 100 << 20;
	return 1;
}

static void *store_vtable[32];
static void *store = store_vtable;

// saves stay in the run folder instead of reaching the cloud
void *SteamRemoteStorage(void)
{
	for (int i = 0; i < 32; i++)
		store_vtable[i] = store_zero;
	store_vtable[0] = store_write;
	store_vtable[1] = store_read;
	store_vtable[12] = store_size;
	store_vtable[13] = store_time;
	store_vtable[17] = store_quota;
	fprintf(log_file(), "[save] storage=private dir=%s\n", save_path(""));
	return &store;
}

static void *world(void)
{
	if (!G)
		return NULL;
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
	float *pos = &AT(sg, G->player_pos, float);
	fprintf(out, "[sim] n=%ld tick=%u time=%.4f period=%.5f x=%.3f y=%.3f z=%.3f\n", frames,
		AT(w, 0xa28, unsigned), AT(w, 0xa2c, double), AT(w, 0xa3c, float), pos[0], pos[1], pos[2]);
	void *cm = *(void **)CAMERA_ROOT, *ent = NULL, *cam = NULL;
	if (cm && frames % 60 == 0)
		ent = ((void *(*)(void *))PLAYER_CAMERA_FN)(cm);
	if (ent)
		cam = ((void *(*)(void *, void *))COMPONENT_FN)(ent, *(void **)CAMERA_TYPE);
	if (cam) {
		float *m = &AT(cam, 0xb0, float), *s = &AT(cam, 0x130, float), *si = &AT(cam, 0x170, float);
		fprintf(out, "[camera] n=%ld w=%d h=%d fov=%.4f m00=%.5f m11=%.5f sim_m00=%.5f sim_m11=%.5f sim_inv_m00=%.5f\n",
			frames, AT(cam, 0x78, int), AT(cam, 0x7c, int), AT(cam, 0x74, float), m[0], m[5], s[0], s[5], si[0]);
	}
}

static void run_script(void)
{
	const char *req = getenv("CQ_PROBE_LUA");
	char code[1024];
	FILE *f;
	if (!G || !req || !(f = fopen(req, "r")))
		return;
	size_t n = fread(code, 1, sizeof code - 1, f);
	fclose(f);
	unlink(req);
	code[n] = 0;
	void *L = ((void *(*)(void))SCRIPT_STATE_FN)();
	if (!L) {
		fprintf(log_file(), "[lua] refused: no script state\n");
		return;
	}
	int rc = ((int (*)(void *, const char *))LOAD_STRING_FN)(L, code);
	if (!rc)
		rc = ((int (*)(void *, int, int, int))PCALL_FN)(L, 0, 0, 0);
	const char *err = rc ? ((const char *(*)(void *, int, size_t *))TO_STRING_FN)(L, -1, NULL) : "";
	fprintf(log_file(), "[lua] frame=%ld rc=%d err=\"%s\" code=\"%s\"\n", frames, rc, err ? err : "?", code);
	if (rc)
		((void (*)(void *, int))SET_TOP_FN)(L, -2);
}

int SDL_PollEvent(void *event)
{
	static long calls;
	NEXT(SDL_PollEvent);
	if (++calls % 50 == 0)
		run_script();
	return real(event);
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
