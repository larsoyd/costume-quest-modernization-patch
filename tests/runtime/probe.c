#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

typedef void SDL_Window;
static FILE *out;
static long frames, dump_at = -1;
static double last, t0, last_dt_ms;
static float period;
static SDL_Window *last_win;

#define AT(base, off, type) (*(type *)((char *)(base) + (off)))
struct game {
	const char *name;
	uintptr_t sim_root, scene_root, camera_root, camera_type;
	uintptr_t player_camera_fn, component_fn, script_state_fn;
	uintptr_t load_string_fn, pcall_fn, to_string_fn, set_top_fn;
	uintptr_t flash_root, gamepad_flag;
	unsigned player_pos;
};

static const struct game games[] = {
	{"cq1", 0x0918ac44, 0x091984e0, 0x09186240, 0x091883c0, 0x0864fb50, 0x085e2f20, 0x08739940,
	 0x08dec200, 0x08df54d0, 0x08df3ae0, 0x08df2900, 0x09180430, 0x09193b75, 0x800},
	{"cq2", 0x08c6a5b0, 0x08c77510, 0x08c61958, 0x08c61d70, 0x080f6e50, 0x08180ea4, 0x0818beec,
	 0x088681c0, 0x0885b420, 0x0885a920, 0x0885a3e0, 0, 0, 0x930},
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

static pthread_mutex_t rpc_mu = PTHREAD_MUTEX_INITIALIZER;
static int rpc_listen_fd = -1, rpc_client_fd = -1;
static char rpc_buf[4096];
static size_t rpc_len;
static long wait_until_frame = -1;
static char rpc_dump_path[1024];
static int rpc_dump_pending;
static char rpc_lua_code[2048];
static int rpc_lua_pending;
static int rpc_skip_cutscenes;

struct ev_item {
	uint8_t raw[56];
};
static struct ev_item ev_q[128];
static unsigned ev_head, ev_tail;
static uint8_t vkey_state[512];
static int vmouse_active, vmouse_x, vmouse_y;
static uint32_t vmouse_mask;

static int vpad_enabled, vpad_attached;
static int vpad_inst_id = 100;
static uint8_t vpad_btn[16];
static int16_t vpad_axis[6];

static uint8_t real_btn_prev[16];
static int8_t real_axis_zone[6];

static void *vpad_gc_handle(void)
{
	return (void *)(uintptr_t)(0x10000 + vpad_inst_id);
}

static void *vpad_joy_handle(void)
{
	return (void *)(uintptr_t)(0x20000 + vpad_inst_id);
}

static int is_vpad_gc(const void *p)
{
	uintptr_t v = (uintptr_t)p;
	return vpad_enabled && v >= 0x10000 && v < 0x18000;
}

static int is_vpad_joy(const void *p)
{
	uintptr_t v = (uintptr_t)p;
	return vpad_enabled && v >= 0x20000 && v < 0x28000;
}

static void ev_push(const uint8_t raw[56])
{
	unsigned next = (ev_tail + 1) % 128;
	if (next == ev_head)
		return;
	memcpy(ev_q[ev_tail].raw, raw, 56);
	ev_tail = next;
}

static int ev_pop(void *dst)
{
	if (ev_head == ev_tail)
		return 0;
	if (dst)
		memcpy(dst, ev_q[ev_head].raw, 56);
	ev_head = (ev_head + 1) % 128;
	return 1;
}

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

static void rpc_init(void)
{
	const char *sock = getenv("CQ_PROBE_SOCK");
	if (!sock || !sock[0] || rpc_listen_fd >= 0)
		return;
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return;
	struct sockaddr_un sa = {0};
	sa.sun_family = AF_UNIX;
	snprintf(sa.sun_path, sizeof sa.sun_path, "%s", sock);
	unlink(sock);
	if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(fd, 4) < 0) {
		close(fd);
		return;
	}
	rpc_listen_fd = fd;
	fprintf(out, "[rpc] listen=%s\n", sock);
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
		const char *vp = getenv("CQ_PROBE_VPAD");
		// 1 boots with the virtual pad plugged in, 2 boots without it
		if (vp && atoi(vp) > 0) {
			vpad_enabled = 1;
			vpad_attached = atoi(vp) == 1;
			// sdl announces controllers present at startup with an added event
			if (vpad_attached) {
				uint8_t ev[56] = {0};
				AT(ev, 0, uint32_t) = 0x653;
				ev_push(ev);
			}
		}
		t0 = now();
		pick_game();
		rpc_init();
	}
	return out;
}

#define NEXT(name) static __typeof__(name) *real; if (!real) real = dlsym(RTLD_NEXT, #name)

static void rpc_reply(const char *msg)
{
	if (rpc_client_fd < 0)
		return;
	size_t n = strlen(msg);
	ssize_t r = send(rpc_client_fd, msg, n, MSG_NOSIGNAL);
	(void)r;
}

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
	SDL_Window *win = real(title, x, y, w, h, flags);
	last_win = win;
	return win;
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

// read the full window backbuffer rather than the last viewport rectangle
static int dump_window(SDL_Window *win, const char *path, int *out_w, int *out_h)
{
	void (*rp)(int, int, int, int, unsigned, unsigned, void *) = dlsym(RTLD_DEFAULT, "glReadPixels");
	void (*gi)(unsigned, int *) = dlsym(RTLD_DEFAULT, "glGetIntegerv");
	void (*ps)(unsigned, int) = dlsym(RTLD_DEFAULT, "glPixelStorei");
	void (*bf)(unsigned, unsigned) = dlsym(RTLD_DEFAULT, "glBindFramebuffer");
	void (*ds)(SDL_Window *, int *, int *) = dlsym(RTLD_DEFAULT, "SDL_GL_GetDrawableSize");
	int w = 0, h = 0;
	if (!rp || !gi || !path)
		return 0;
	if (win && ds)
		ds(win, &w, &h);
	if (w <= 0 || h <= 0) {
		int vp[4] = {0};
		gi(0x0BA2, vp);
		w = vp[2];
		h = vp[3];
	}
	if (w <= 0 || h <= 0)
		return 0;
	int prev_fb = 0, prev_align = 4, prev_row = 0;
	gi(0x8CAA, &prev_fb);
	gi(0x0D05, &prev_align);
	gi(0x0CF2, &prev_row);
	if (bf && prev_fb != 0)
		bf(0x8CA8, 0);
	if (ps) {
		ps(0x0D05, 1);
		ps(0x0CF2, 0);
	}
	size_t n = (size_t)w * h * 3;
	unsigned char *px = malloc(n);
	if (!px)
		return 0;
	rp(0, 0, w, h, 0x1907, 0x1401, px);
	if (ps) {
		ps(0x0D05, prev_align);
		ps(0x0CF2, prev_row);
	}
	if (bf && prev_fb != 0)
		bf(0x8CA8, (unsigned)prev_fb);
	char tmp[1088];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	int ok = 0;
	if (f) {
		fprintf(f, "P6 %d %d 255\n", w, h);
		for (int row = h - 1; row >= 0; row--)
			fwrite(px + (size_t)row * w * 3, 1, (size_t)w * 3, f);
		ok = fflush(f) == 0;
		fclose(f);
		if (ok)
			ok = rename(tmp, path) == 0;
	}
	free(px);
	if (out_w)
		*out_w = w;
	if (out_h)
		*out_h = h;
	fprintf(log_file(), "[dump] frame=%ld w=%d h=%d ok=%d path=%s\n", frames, w, h, ok, path);
	return ok;
}

static void request(SDL_Window *win)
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
		dump_window(win, name, NULL, NULL);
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

static void *world_at(unsigned idx)
{
	if (!G)
		return NULL;
	void *sim = *(void **)SIM_ROOT;
	if (!sim)
		return NULL;
	unsigned count = AT(sim, 0x4, unsigned) >> 6;
	void **worlds = AT(sim, 0xc, void **);
	if (!worlds || idx >= count)
		return NULL;
	return worlds[idx];
}

static void *world(void)
{
	return world_at(0);
}

static void sim_state(void)
{
	void *w = world(), *sg = G ? *(void **)SCENE_ROOT : NULL;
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

static int lua_exec(const char *code, char *res, size_t res_sz)
{
	if (!G)
		return snprintf(res, res_sz, "no game"), -1;
	void *L = ((void *(*)(void))SCRIPT_STATE_FN)();
	if (!L)
		return snprintf(res, res_sz, "no script state"), -1;
	int rc = ((int (*)(void *, const char *))LOAD_STRING_FN)(L, code);
	if (!rc)
		rc = ((int (*)(void *, int, int, int))PCALL_FN)(L, 0, 1, 0);
	const char *str = ((const char *(*)(void *, int, size_t *))TO_STRING_FN)(L, -1, NULL);
	snprintf(res, res_sz, "%s", str ? str : "");
	((void (*)(void *, int))SET_TOP_FN)(L, -2);
	fprintf(log_file(), "[lua] frame=%ld rc=%d res=\"%s\" code=\"%s\"\n", frames, rc, res, code);
	return rc;
}

static void run_script(void)
{
	const char *req = getenv("CQ_PROBE_LUA");
	char code[1024], res[512];
	FILE *f;
	if (!G || !req || !(f = fopen(req, "r")))
		return;
	size_t n = fread(code, 1, sizeof code - 1, f);
	fclose(f);
	unlink(req);
	code[n] = 0;
	lua_exec(code, res, sizeof res);
}

static char *pending_dump;

static int copy_dir(const char *from, const char *to)
{
	DIR *d = opendir(from);
	struct dirent *e;
	char a[1024], b[1024], buf[65536];
	int files = 0;
	if (!d || mkdir(to, 0755))
		return d ? closedir(d), -1 : -1;
	while ((e = readdir(d))) {
		snprintf(a, sizeof a, "%s/%s", from, e->d_name);
		snprintf(b, sizeof b, "%s/%s", to, e->d_name);
		struct stat st;
		if (stat(a, &st) || !S_ISREG(st.st_mode))
			continue;
		FILE *in = fopen(a, "rb"), *outf = fopen(b, "wb");
		size_t n;
		while (in && outf && (n = fread(buf, 1, sizeof buf, in)) > 0)
			fwrite(buf, 1, n, outf);
		files += in && outf;
		if (in)
			fclose(in);
		if (outf)
			fclose(outf);
	}
	closedir(d);
	return files;
}

static const char *where_lua =
	"local p = game.GetLocalPlayer() "
	"local function s(f) local ok, v = pcall(f) return ok and tostring(v) or '?' end "
	"return 'domain=' .. s(function() return domain.GetName(domain.GetDomainFromEntity(p)) end) .. "
	"' mission=' .. s(function() return game.GetMissionName(game.GetActiveMission()) end)";

// F9 keeps where the player is, what the game was doing, a frame and the saves
static void mark(void)
{
	static int count;
	const char *dir = getenv("CQ_PROBE_MARKS");
	void *w = world(), *sg = G ? *(void **)SCENE_ROOT : NULL;
	char path[1024], info[512];
	if (!dir || !w || !sg)
		return (void)fprintf(log_file(), "[mark] refused: dir=%s world=%p\n", dir ? dir : "unset", w);
	float *pos = &AT(sg, G->player_pos, float);
	lua_exec(where_lua, info, sizeof info);
	snprintf(path, sizeof path, "%s/mark-%d", dir, ++count);
	mkdir(path, 0755);
	snprintf(path, sizeof path, "%s/mark-%d/saves", dir, count);
	int saves = copy_dir(getenv("CQ_PROBE_SAVES"), path);
	snprintf(path, sizeof path, "%s/mark-%d/where", dir, count);
	FILE *f = fopen(path, "w");
	if (f) {
		fprintf(f, "%.3f %.3f %.3f\n", pos[0], pos[1], pos[2]);
		fclose(f);
	}
	char line[1024];
	snprintf(line, sizeof line, "[mark] id=%d frame=%ld time=%.2f rate=%.0f x=%.3f y=%.3f z=%.3f saves=%d %s\n",
		count, frames, AT(w, 0xa2c, double), 1 / AT(w, 0xa3c, float), pos[0], pos[1], pos[2], saves, info);
	fputs(line, log_file());
	snprintf(path, sizeof path, "%s/marks.txt", dir);
	if ((f = fopen(path, "a"))) {
		fputs(line, f);
		fclose(f);
	}
	static char shot[1024];
	snprintf(shot, sizeof shot, "%s/mark-%d/frame.ppm", dir, count);
	pending_dump = shot;
}

// F10 puts the player back at the mark this session started from
static void go_to_mark(void)
{
	const char *at = getenv("CQ_PROBE_GOTO");
	float x, y, z;
	char code[256], res[256];
	if (!at || sscanf(at, "%f %f %f", &x, &y, &z) != 3)
		return (void)fprintf(log_file(), "[mark] refused: goto=%s\n", at ? at : "unset");
	snprintf(code, sizeof code, "game.TeleportPlayer(game.GetLocalPlayer(), nil, %.3f, %.3f, %.3f)", x, y, z);
	lua_exec(code, res, sizeof res);
}

static uint32_t sdl_ticks(void)
{
	uint32_t (*fn)(void) = dlsym(RTLD_DEFAULT, "SDL_GetTicks");
	return fn ? fn() : (uint32_t)((now() - t0) * 1000.0);
}

static uint32_t win_id(void)
{
	uint32_t (*fn)(SDL_Window *) = dlsym(RTLD_DEFAULT, "SDL_GetWindowID");
	return (last_win && fn) ? fn(last_win) : 1;
}

static void push_key(int scancode, int sym, int down)
{
	uint8_t ev[56] = {0};
	if (scancode >= 0 && scancode < 512)
		vkey_state[scancode] = down ? 1 : 0;
	AT(ev, 0, uint32_t) = down ? 0x300 : 0x301;
	AT(ev, 4, uint32_t) = sdl_ticks();
	AT(ev, 8, uint32_t) = win_id();
	AT(ev, 12, uint8_t) = down ? 1 : 0;
	AT(ev, 13, uint8_t) = 0;
	AT(ev, 16, int32_t) = scancode;
	AT(ev, 20, int32_t) = sym;
	ev_push(ev);
}

static void push_mouse_move(int x, int y)
{
	uint8_t ev[56] = {0};
	int xrel = vmouse_active ? x - vmouse_x : 0;
	int yrel = vmouse_active ? y - vmouse_y : 0;
	vmouse_active = 1;
	vmouse_x = x;
	vmouse_y = y;
	AT(ev, 0, uint32_t) = 0x400;
	AT(ev, 4, uint32_t) = sdl_ticks();
	AT(ev, 8, uint32_t) = win_id();
	AT(ev, 16, uint32_t) = vmouse_mask;
	AT(ev, 20, int32_t) = x;
	AT(ev, 24, int32_t) = y;
	AT(ev, 28, int32_t) = xrel;
	AT(ev, 32, int32_t) = yrel;
	ev_push(ev);
}

static void push_mouse_btn(int btn, int down)
{
	uint8_t ev[56] = {0};
	uint32_t bit = btn > 0 && btn < 8 ? (1u << (btn - 1)) : 0;
	if (down)
		vmouse_mask |= bit;
	else
		vmouse_mask &= ~bit;
	AT(ev, 0, uint32_t) = down ? 0x401 : 0x402;
	AT(ev, 4, uint32_t) = sdl_ticks();
	AT(ev, 8, uint32_t) = win_id();
	AT(ev, 16, uint8_t) = (uint8_t)btn;
	AT(ev, 17, uint8_t) = down ? 1 : 0;
	AT(ev, 18, uint8_t) = 1;
	AT(ev, 20, int32_t) = vmouse_x;
	AT(ev, 24, int32_t) = vmouse_y;
	ev_push(ev);
}

static void push_pad_attach(int attach)
{
	uint8_t ev[56] = {0};
	vpad_enabled = 1;
	if (attach) {
		vpad_inst_id++;
		vpad_attached = 1;
		memset(vpad_btn, 0, sizeof vpad_btn);
		memset(vpad_axis, 0, sizeof vpad_axis);
		AT(ev, 0, uint32_t) = 0x653;
		AT(ev, 4, uint32_t) = sdl_ticks();
		AT(ev, 8, int32_t) = 0;
	} else {
		vpad_attached = 0;
		memset(vpad_btn, 0, sizeof vpad_btn);
		memset(vpad_axis, 0, sizeof vpad_axis);
		AT(ev, 0, uint32_t) = 0x654;
		AT(ev, 4, uint32_t) = sdl_ticks();
		AT(ev, 8, int32_t) = vpad_inst_id;
	}
	ev_push(ev);
}

static void push_pad_btn(int btn, int down)
{
	uint8_t ev[56] = {0};
	if (btn >= 0 && btn < 16)
		vpad_btn[btn] = down ? 1 : 0;
	AT(ev, 0, uint32_t) = down ? 0x651 : 0x652;
	AT(ev, 4, uint32_t) = sdl_ticks();
	AT(ev, 8, int32_t) = vpad_inst_id;
	AT(ev, 12, uint8_t) = (uint8_t)btn;
	AT(ev, 13, uint8_t) = down ? 1 : 0;
	ev_push(ev);
}

static void push_pad_axis(int axis, int val)
{
	uint8_t ev[56] = {0};
	if (val < -32768)
		val = -32768;
	if (val > 32767)
		val = 32767;
	if (axis >= 0 && axis < 6)
		vpad_axis[axis] = (int16_t)val;
	AT(ev, 0, uint32_t) = 0x650;
	AT(ev, 4, uint32_t) = sdl_ticks();
	AT(ev, 8, int32_t) = vpad_inst_id;
	AT(ev, 12, uint8_t) = (uint8_t)axis;
	AT(ev, 16, int16_t) = (int16_t)val;
	ev_push(ev);
}

static void rpc_status(char *buf, size_t sz)
{
	int off = snprintf(buf, sz, "ok frame=%ld t=%.4f dt_ms=%.3f", frames, now() - t0, last_dt_ms);
	for (unsigned i = 0; i < 4; i++) {
		void *w = world_at(i);
		if (w)
			off += snprintf(buf + off, sz - off, " w%u_tick=%u w%u_time=%.4f w%u_period=%.6f",
				i, AT(w, 0xa28, unsigned), i, AT(w, 0xa2c, double), i, AT(w, 0xa3c, float));
	}
	void *sg = G ? *(void **)SCENE_ROOT : NULL;
	void *w0 = world_at(0);
	int in_world = 0;
	if (sg && w0) {
		float *pos = &AT(sg, G->player_pos, float);
		off += snprintf(buf + off, sz - off, " x=%.3f y=%.3f z=%.3f", pos[0], pos[1], pos[2]);
		in_world = AT(w0, 0xa28, unsigned) > 5 && (pos[0] != 0.0f || pos[1] != 0.0f || pos[2] != 0.0f);
	}
	off += snprintf(buf + off, sz - off, " in_world=%d", in_world);
	if (G && G->gamepad_flag)
		off += snprintf(buf + off, sz - off, " is_gamepad=%u", *(uint8_t *)G->gamepad_flag);
	if (G && G->flash_root) {
		void *fm = *(void **)G->flash_root;
		unsigned mc = fm ? (AT(fm, 0xb18, unsigned) >> 6) : 0;
		off += snprintf(buf + off, sz - off, " movies=%u", mc);
	}
	int paused = 0, cutscene = 0;
	if (G && !strcmp(G->name, "cq1")) {
		void *sm = *(void **)0x09182dd0;
		if (sm) {
			void *sess = ((void *(*)(void *))0x086041d0)(sm);
			void *gr = sess ? AT(sess, 0x14, void *) : NULL;
			if (gr) {
				void *gui = (char *)gr + 0x140;
				paused = (AT(gui, 0x14, void *) != NULL) || (AT(gui, 0x18, void *) != NULL);
			}
		}
		void *cm = *(void **)0x091863c0;
		if (cm)
			cutscene = ((uint8_t (*)(void *))0x08662730)(cm) ? 1 : 0;
		off += snprintf(buf + off, sz - off, " b_state=%d b_mg=%d b_timer=%.3f b_dur=%.3f b_ok=%u b_fail=%u",
			*(int *)0x091a51e0, *(int *)0x091792c0, *(float *)0x091a51d0, *(float *)0x091a51c0,
			*(uint8_t *)0x091a51a0, *(uint8_t *)0x091a5190);
		uint8_t *vg = (uint8_t *)0x09193b8c;
		unsigned vp = (vg[0xa2] ? 1u : 0) | (vg[0xa3] ? 2u : 0) | (vg[0xa4] ? 4u : 0) | (vg[0xa5] ? 8u : 0);
		unsigned vd = (vg[0xf8] ? 1u : 0) | (vg[0xf9] ? 2u : 0) | (vg[0xfa] ? 4u : 0) | (vg[0xfb] ? 8u : 0);
		off += snprintf(buf + off, sz - off, " vg_p=%u vg_d=%u", vp, vd);
		void *pim = *(void **)0x0917b4d8;
		int pads = pim ? ((int (*)(void *, int))0x08955480)(pim, 2) : 0;
		off += snprintf(buf + off, sz - off, " pads=%d", pads);
		for (int i = 0; i < pads && i < 4; i++) {
			void *d = ((void *(*)(void *, int, int))0x08955300)(pim, 2, i);
			off += snprintf(buf + off, sz - off, " pad%d_idx=%d pad%d_on=%u", i, AT(d, 0x118, int), i, AT(d, 0x110, uint8_t));
		}
	}
	off += snprintf(buf + off, sz - off, " paused=%d cutscene=%d vpad=%d\n", paused, cutscene, vpad_attached);
}

static void rpc_handle_line(char *line)
{
	char reply[2048];
	int a = 0, b = 0, c = 0;
	if (!strcmp(line, "ping")) {
		snprintf(reply, sizeof reply, "ok pong frame=%ld\n", frames);
		rpc_reply(reply);
	} else if (!strcmp(line, "status")) {
		rpc_status(reply, sizeof reply);
		rpc_reply(reply);
	} else if (sscanf(line, "wait_frames %d", &a) == 1) {
		if (a <= 0) {
			snprintf(reply, sizeof reply, "ok frame=%ld\n", frames);
			rpc_reply(reply);
		} else {
			wait_until_frame = frames + a;
		}
	} else if (!strncmp(line, "dump ", 5)) {
		snprintf(rpc_dump_path, sizeof rpc_dump_path, "%.1023s", line + 5);
		rpc_dump_pending = 1;
	} else if (!strncmp(line, "lua ", 4)) {
		snprintf(rpc_lua_code, sizeof rpc_lua_code, "%.2047s", line + 4);
		rpc_lua_pending = 1;
	} else if (!strcmp(line, "skip_cutscenes")) {
		rpc_skip_cutscenes = 1;
	} else if (sscanf(line, "key %d %d %d", &a, &b, &c) == 3) {
		push_key(a, b, c);
		rpc_reply("ok\n");
	} else if (sscanf(line, "mouse_move %d %d", &a, &b) == 2) {
		push_mouse_move(a, b);
		rpc_reply("ok\n");
	} else if (sscanf(line, "mouse_btn %d %d", &a, &b) == 2) {
		push_mouse_btn(a, b);
		rpc_reply("ok\n");
	} else if (sscanf(line, "pad_attach %d", &a) == 1) {
		push_pad_attach(a);
		snprintf(reply, sizeof reply, "ok inst=%d attached=%d\n", vpad_inst_id, vpad_attached);
		rpc_reply(reply);
	} else if (sscanf(line, "pad_btn %d %d", &a, &b) == 2) {
		push_pad_btn(a, b);
		rpc_reply("ok\n");
	} else if (sscanf(line, "pad_axis %d %d", &a, &b) == 2) {
		push_pad_axis(a, b);
		rpc_reply("ok\n");
	} else if (!strcmp(line, "quit")) {
		uint8_t ev[56] = {0};
		AT(ev, 0, uint32_t) = 0x100;
		ev_push(ev);
		rpc_reply("ok\n");
	} else {
		rpc_reply("err unknown\n");
	}
}

static void rpc_poll(int on_main_thread)
{
	pthread_mutex_lock(&rpc_mu);
	if (rpc_listen_fd < 0) {
		pthread_mutex_unlock(&rpc_mu);
		return;
	}
	if (rpc_client_fd < 0) {
		int cfd = accept4(rpc_listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
		if (cfd >= 0) {
			rpc_client_fd = cfd;
			rpc_len = 0;
		}
	}
	if (rpc_client_fd < 0) {
		pthread_mutex_unlock(&rpc_mu);
		return;
	}
	if (wait_until_frame >= 0 && frames >= wait_until_frame) {
		char reply[128];
		wait_until_frame = -1;
		snprintf(reply, sizeof reply, "ok frame=%ld\n", frames);
		rpc_reply(reply);
	}
	if (on_main_thread && rpc_lua_pending) {
		char code[2048], res[1024], reply[1280];
		snprintf(code, sizeof code, "%.2047s", rpc_lua_code);
		rpc_lua_pending = 0;
		pthread_mutex_unlock(&rpc_mu);
		int rc = lua_exec(code, res, sizeof res);
		for (char *p = res; *p; p++)
			if (*p == '\n' || *p == '\r')
				*p = ' ';
		snprintf(reply, sizeof reply, "%s rc=%d res=%.1000s\n", rc == 0 ? "ok" : "err", rc, res);
		pthread_mutex_lock(&rpc_mu);
		rpc_reply(reply);
	}
	if (on_main_thread && rpc_skip_cutscenes) {
		rpc_skip_cutscenes = 0;
		pthread_mutex_unlock(&rpc_mu);
		if (G && !strcmp(G->name, "cq1")) {
			void *cm = *(void **)0x091863c0;
			if (cm)
				((void (*)(void *))0x08662370)(cm);
		}
		pthread_mutex_lock(&rpc_mu);
		rpc_reply("ok\n");
	}
	if (wait_until_frame >= 0 || rpc_dump_pending || rpc_lua_pending || rpc_skip_cutscenes) {
		pthread_mutex_unlock(&rpc_mu);
		return;
	}
	for (;;) {
		if (rpc_len >= sizeof rpc_buf - 1)
			rpc_len = 0;
		ssize_t n = recv(rpc_client_fd, rpc_buf + rpc_len, sizeof rpc_buf - 1 - rpc_len, 0);
		if (n == 0) {
			close(rpc_client_fd);
			rpc_client_fd = -1;
			rpc_len = 0;
			wait_until_frame = -1;
			rpc_dump_pending = 0;
			rpc_lua_pending = 0;
			pthread_mutex_unlock(&rpc_mu);
			return;
		}
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				break;
			close(rpc_client_fd);
			rpc_client_fd = -1;
			pthread_mutex_unlock(&rpc_mu);
			return;
		}
		rpc_len += (size_t)n;
		rpc_buf[rpc_len] = 0;
		char *nl;
		while ((nl = strchr(rpc_buf, '\n')) != NULL) {
			*nl = 0;
			rpc_handle_line(rpc_buf);
			size_t used = (size_t)(nl - rpc_buf) + 1;
			memmove(rpc_buf, nl + 1, rpc_len - used);
			rpc_len -= used;
			rpc_buf[rpc_len] = 0;
			if (wait_until_frame >= 0 || rpc_dump_pending || rpc_lua_pending) {
				pthread_mutex_unlock(&rpc_mu);
				return;
			}
		}
	}
	pthread_mutex_unlock(&rpc_mu);
}

// log key, pad button and pad hotplug transitions with the game clock
static void log_input(void *e)
{
	unsigned type = AT(e, 0, unsigned);
	void *w = world();
	double t = w ? AT(w, 0xa2c, double) : -1;
	if ((type == 0x300 || type == 0x301) && !AT(e, 13, unsigned char))
		fprintf(log_file(), "[input] frame=%ld time=%.3f key=%d down=%d\n", frames, t, AT(e, 16, int), type == 0x300);
	else if (type == 0x651 || type == 0x652 || type == 0x603 || type == 0x604)
		fprintf(log_file(), "[input] frame=%ld time=%.3f pad=%d button=%d down=%d\n", frames, t, AT(e, 8, int),
			AT(e, 12, unsigned char), type == 0x651 || type == 0x603);
	else if (type == 0x653 || type == 0x654 || type == 0x605 || type == 0x606)
		fprintf(log_file(), "[input] frame=%ld time=%.3f pad=%d %s\n", frames, t, AT(e, 8, int),
			type == 0x653 || type == 0x605 ? "added" : "removed");
}

int SDL_NumJoysticks(void)
{
	NEXT(SDL_NumJoysticks);
	log_file();
	if (vpad_enabled)
		return vpad_attached ? 1 : 0;
	return real();
}

int SDL_IsGameController(int idx)
{
	NEXT(SDL_IsGameController);
	log_file();
	if (vpad_enabled)
		return (vpad_attached && idx == 0) ? 1 : 0;
	return real(idx);
}

void *SDL_GameControllerOpen(int idx)
{
	NEXT(SDL_GameControllerOpen);
	log_file();
	if (vpad_enabled)
		return (vpad_attached && idx == 0) ? vpad_gc_handle() : NULL;
	return real(idx);
}

void SDL_GameControllerClose(void *gc)
{
	NEXT(SDL_GameControllerClose);
	if (is_vpad_gc(gc))
		return;
	real(gc);
}

int SDL_GameControllerGetAttached(void *gc)
{
	NEXT(SDL_GameControllerGetAttached);
	if (is_vpad_gc(gc))
		return (vpad_attached && gc == vpad_gc_handle()) ? 1 : 0;
	return real(gc);
}

void *SDL_GameControllerGetJoystick(void *gc)
{
	NEXT(SDL_GameControllerGetJoystick);
	if (is_vpad_gc(gc))
		return (gc == vpad_gc_handle()) ? vpad_joy_handle() : NULL;
	return real(gc);
}

int SDL_JoystickInstanceID(void *joy)
{
	NEXT(SDL_JoystickInstanceID);
	if (is_vpad_joy(joy))
		return (joy == vpad_joy_handle()) ? vpad_inst_id : -1;
	return real(joy);
}

int SDL_JoystickGetAttached(void *joy)
{
	NEXT(SDL_JoystickGetAttached);
	if (is_vpad_joy(joy))
		return (vpad_attached && joy == vpad_joy_handle()) ? 1 : 0;
	return real(joy);
}

const char *SDL_GameControllerName(void *gc)
{
	NEXT(SDL_GameControllerName);
	if (is_vpad_gc(gc))
		return "Virtual Gamepad";
	return real(gc);
}

const char *SDL_GameControllerNameForIndex(int idx)
{
	NEXT(SDL_GameControllerNameForIndex);
	if (vpad_enabled && vpad_attached && idx == 0)
		return "Virtual Gamepad";
	return real(idx);
}

uint8_t SDL_GameControllerGetButton(void *gc, int btn)
{
	NEXT(SDL_GameControllerGetButton);
	uint8_t val = 0;
	if (is_vpad_gc(gc))
		val = (vpad_attached && gc == vpad_gc_handle() && btn >= 0 && btn < 16) ? vpad_btn[btn] : 0;
	else
		val = real(gc, btn);
	if (btn >= 0 && btn < 16 && val != real_btn_prev[btn]) {
		real_btn_prev[btn] = val;
		void *w = world();
		double t = w ? AT(w, 0xa2c, double) : -1;
		fprintf(log_file(), "[input] frame=%ld time=%.3f pad_poll=1 button=%d down=%d\n", frames, t, btn, val);
	}
	return val;
}

int16_t SDL_GameControllerGetAxis(void *gc, int axis)
{
	NEXT(SDL_GameControllerGetAxis);
	int16_t val = 0;
	if (is_vpad_gc(gc))
		val = (vpad_attached && gc == vpad_gc_handle() && axis >= 0 && axis < 6) ? vpad_axis[axis] : 0;
	else
		val = real(gc, axis);
	if (axis >= 0 && axis < 6) {
		int8_t zone = val > 10000 ? 1 : (val < -10000 ? -1 : 0);
		if (zone != real_axis_zone[axis]) {
			real_axis_zone[axis] = zone;
			void *w = world();
			double t = w ? AT(w, 0xa2c, double) : -1;
			fprintf(log_file(), "[input] frame=%ld time=%.3f pad_poll=1 axis=%d zone=%d val=%d\n", frames, t, axis, zone, val);
		}
	}
	return val;
}

const uint8_t *SDL_GetKeyboardState(int *numkeys)
{
	NEXT(SDL_GetKeyboardState);
	static uint8_t merged[512];
	int n = 0;
	const uint8_t *src = real(&n);
	int lim = n > 512 ? 512 : n;
	for (int i = 0; i < lim; i++)
		merged[i] = (src && src[i]) || vkey_state[i];
	if (numkeys)
		*numkeys = lim;
	return merged;
}

uint32_t SDL_GetMouseState(int *x, int *y)
{
	NEXT(SDL_GetMouseState);
	if (vmouse_active) {
		if (x)
			*x = vmouse_x;
		if (y)
			*y = vmouse_y;
		return vmouse_mask;
	}
	return real(x, y);
}

int SDL_PollEvent(void *event)
{
	static long calls;
	NEXT(SDL_PollEvent);
	log_file();
	rpc_poll(1);
	if (++calls % 50 == 0)
		run_script();
	int got = ev_pop(event);
	// the virtual pad replaces host controllers, so their events never reach the game
	if (!got)
		while ((got = real(event)) && vpad_enabled && event && (AT(event, 0, unsigned) & 0xff00) == 0x600)
			;
	if (got && event)
		log_input(event);
	if (got && G && event && AT(event, 0, unsigned) == 0x300 && !AT(event, 13, unsigned char)) {
		int key = AT(event, 16, int);
		if (key == 66)
			mark();
		else if (key == 67)
			go_to_mark();
	}
	return got;
}

void SDL_GL_SwapWindow(SDL_Window *win)
{
	NEXT(SDL_GL_SwapWindow);
	log_file();
	last_win = win;
	rpc_poll(0);
	if (frames == dump_at)
		dump_window(win, getenv("CQ_PROBE_PPM"), NULL, NULL);
	request(win);
	if (pending_dump) {
		dump_window(win, pending_dump, NULL, NULL);
		pending_dump = NULL;
	}
	pthread_mutex_lock(&rpc_mu);
	int do_dump = rpc_dump_pending;
	char dpath[1024];
	if (do_dump) {
		snprintf(dpath, sizeof dpath, "%.1023s", rpc_dump_path);
		rpc_dump_pending = 0;
	}
	pthread_mutex_unlock(&rpc_mu);
	if (do_dump) {
		int w = 0, h = 0;
		int ok = dump_window(win, dpath, &w, &h);
		char reply[1280];
		snprintf(reply, sizeof reply, "%s frame=%ld w=%d h=%d path=%s\n",
			ok ? "ok" : "err", frames, w, h, dpath);
		pthread_mutex_lock(&rpc_mu);
		rpc_reply(reply);
		pthread_mutex_unlock(&rpc_mu);
	}
	sim_state();
	real(win);
	double t = now();
	if (frames > 0) {
		last_dt_ms = (t - last) * 1e3;
		fprintf(out, "[frame] n=%ld t=%.6f dt_ms=%.3f\n", frames, t - t0, last_dt_ms);
	}
	last = t;
	frames++;
	rpc_poll(0);
}
