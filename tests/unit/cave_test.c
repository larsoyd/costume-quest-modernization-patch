#define _GNU_SOURCE
#include <elf.h>
#include <fcntl.h>
#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct target {
	const char *name;
	uint32_t gfx_ptr, window_field, size_field;
	uint32_t flash, mouse, sim[2], stage[2];
	int flash_in_ecx, mouse_in_ebx, stage_in_xmm;
	uint32_t battle, cutscenes, cutscene_fn, border, set_viewport, set_scissor, clear;
	int pe;
};

static const struct target targets[] = {
	{"cq1-81338-linux", 0x09192980, 0xcc, 0x20, 0x0853290c, 0x0853039f,
	 {0x086e7ce1, 0x086e7df0}, {0x08b36ab8, 0}, 0, 0, 0,
	 0x091a5710, 0x091863c0, 0x08662730, 0, 0x08926c90, 0x08926d20, 0x08926020, 0},
	{"cq2-444696-linux", 0x08c87300, 0xe0, 0x24, 0x080d8e59, 0x080d826f,
	 {0x0811117d, 0x081111d7}, {0x08490a7b, 0x084be12d}, 1, 1, 1,
	 0x08c7df18, 0x08c63398, 0x081581c8, 0x08c58ac4, 0x084fadb0, 0x084fae44, 0x084fa00a, 0},
	{"cq1-81338-windows", 0x00a8fc84, 0xdc, 0x20, 0x006e2cb1, 0x006e2e60,
	 {0x00596ae3, 0x00596b15}, {0x00423c9b, 0}, 0, 0, 1,
	 0x00a8f879, 0x00a8fd08, 0x005ae400, 0, 0, 0, 0, 1},
};
static const struct target *tg;
static struct target moved;
static uint32_t delta;

static int failures, checks;
static const char *running = "load";

static void on_crash(int sig, siginfo_t *info, void *ctx)
{
	(void)ctx;
	printf("[unit] crash test=%s signal=%d addr=%p\n", running, sig, info->si_addr);
	fflush(stdout);
	_exit(1);
}

static void expect(const char *name, int ok, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

#include <stdarg.h>
static void expect(const char *name, int ok, const char *fmt, ...)
{
	va_list ap;
	checks++;
	failures += !ok;
	printf("[unit] %s result=%s ", name, ok ? "PASS" : "FAIL");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
}

static void map_at(uint32_t vaddr, uint32_t memsz, const uint8_t *data, uint32_t filesz)
{
	uint32_t start = vaddr & ~0xfffu, end = (vaddr + memsz + 0xfff) & ~0xfffu;
	void *at = mmap((void *)start, end - start, PROT_READ | PROT_WRITE | PROT_EXEC,
			MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	if (at != (void *)start) {
		printf("[unit] refused: cannot map segment at 0x%08x\n", start);
		exit(2);
	}
	memcpy((void *)vaddr, data, filesz < memsz ? filesz : memsz);
}

static void apply_relocs(uint32_t base, uint8_t *nt)
{
	uint32_t rva = *(uint32_t *)(nt + 24 + 96 + 5 * 8), size = *(uint32_t *)(nt + 24 + 96 + 5 * 8 + 4);
	int fixed = 0;
	for (uint8_t *b = (uint8_t *)(base + rva); b < (uint8_t *)(base + rva + size); b += *(uint32_t *)(b + 4)) {
		uint32_t page = *(uint32_t *)b, n = (*(uint32_t *)(b + 4) - 8) / 2;
		for (uint32_t i = 0; i < n; i++) {
			uint16_t e = ((uint16_t *)(b + 8))[i];
			if (e >> 12 == 3)
				*(uint32_t *)(base + page + (e & 0xfff)) += delta, fixed++;
			else if (e >> 12) {
				printf("[unit] refused: relocation type %d at rva 0x%08x\n", e >> 12, page + (e & 0xfff));
				exit(2);
			}
		}
	}
	printf("[unit] relocated base=0x%08x delta=0x%08x fixups=%d\n", base, delta, fixed);
}

// returns 1 for a windows image, mapped at base when it is not 0
static int map_exe(const char *path, uint32_t at)
{
	int fd = open(path, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st)) {
		printf("[unit] refused: cannot open %s\n", path);
		exit(2);
	}
	uint8_t *file = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	int pe = file[0] == 'M' && file[1] == 'Z';
	if (pe) {
		uint8_t *nt = file + *(uint32_t *)(file + 0x3c);
		uint16_t count = *(uint16_t *)(nt + 6), opt = *(uint16_t *)(nt + 20);
		uint32_t base = *(uint32_t *)(nt + 24 + 28), headers = *(uint32_t *)(nt + 24 + 60);
		if (at)
			delta = at - base, base = at;
		map_at(base, headers, file, headers);
		for (int i = 0; i < count; i++) {
			uint8_t *sec = nt + 24 + opt + i * 40;
			uint32_t vsize = *(uint32_t *)(sec + 8), rva = *(uint32_t *)(sec + 12);
			uint32_t raw = *(uint32_t *)(sec + 16), off = *(uint32_t *)(sec + 20);
			map_at(base + rva, vsize > raw ? vsize : raw, file + off, raw < vsize ? raw : vsize);
		}
		if (at)
			apply_relocs(base, nt);
	} else {
		Elf32_Ehdr *eh = (Elf32_Ehdr *)file;
		for (int i = 0; i < eh->e_phnum; i++) {
			Elf32_Phdr *ph = (Elf32_Phdr *)(file + eh->e_phoff + i * eh->e_phentsize);
			if (ph->p_type == PT_LOAD)
				map_at(ph->p_vaddr, ph->p_memsz, file + ph->p_offset, ph->p_filesz);
		}
	}
	munmap(file, st.st_size);
	close(fd);
	return pe;
}

static uint32_t call_target(uint32_t site)
{
	uint8_t *p = (uint8_t *)site;
	if (p[0] != 0xe8) {
		printf("[unit] refused: no call at site 0x%08x (byte 0x%02x)\n", site, p[0]);
		exit(1);
	}
	return site + 5 + *(int32_t *)(p + 1);
}

static int is_call(uint32_t site)
{
	return *(uint8_t *)site == 0xe8;
}

static const struct target *find_target(int pe)
{
	for (unsigned i = 0; i < sizeof targets / sizeof *targets; i++) {
		moved = targets[i];
		uint32_t *moves[] = {&moved.gfx_ptr, &moved.flash, &moved.mouse, &moved.sim[0], &moved.sim[1],
				     &moved.stage[0], &moved.stage[1], &moved.battle, &moved.cutscenes, &moved.cutscene_fn};
		for (unsigned j = 0; j < sizeof moves / sizeof *moves; j++)
			*moves[j] += *moves[j] ? delta : 0;
		if (moved.pe == pe && is_call(moved.flash) && is_call(moved.mouse) && is_call(moved.sim[0]))
			return &moved;
	}
	printf("[unit] refused: no known patched build at the expected addresses\n");
	exit(1);
}

static uint32_t window[0x30];
static uint32_t gfx[0x40];

static void set_window(int w, int h)
{
	((uint16_t *)window)[tg->size_field / 2] = w;
	((uint16_t *)window)[tg->size_field / 2 + 1] = h;
	gfx[tg->window_field / 4] = (uint32_t)window;
	*(uint32_t *)tg->gfx_ptr = (uint32_t)gfx;
}

static float stage_x(uint32_t fn, float x, int reg)
{
	float r;
	if (!tg->stage_in_xmm)
		__asm__ volatile("flds %1\n\tcall *%2\n\tfstps %0" : "=m"(r) : "m"(x), "r"(fn) : "memory", "cc");
	else if (reg == 0)
		__asm__ volatile("movss %1, %%xmm0\n\tcall *%2\n\tmovss %%xmm0, %0"
				 : "=m"(r) : "m"(x), "r"(fn) : "xmm0", "memory", "cc");
	else
		__asm__ volatile("movss %1, %%xmm1\n\tcall *%2\n\tmovss %%xmm1, %0"
				 : "=m"(r) : "m"(x), "r"(fn) : "xmm1", "memory", "cc");
	return r;
}

static int frame_kept;

static int mouse_x(uint32_t fn, int x)
{
	int out = x;
	if (tg->pe) {
		__asm__ volatile("call *%1" : "+S"(out) : "r"(fn) : "eax", "ecx", "edx", "memory", "cc");
		frame_kept = 1;
		return out;
	}
	if (!tg->mouse_in_ebx) {
		__asm__ volatile("sub $0x40, %%esp\n\t"
				 "movl %2, 0x14(%%esp)\n\t"
				 "call *%1\n\t"
				 "add $0x40, %%esp"
				 : "=&d"(out) : "r"(fn), "r"(x) : "memory", "cc");
		frame_kept = 1;
		return out;
	}
	uint8_t frame[0x40];
	memset(frame, 0xff, sizeof frame);
	__asm__ volatile("push %%ebp\n\t"
			 "lea 0x40(%2), %%ebp\n\t"
			 "call *%1\n\t"
			 "pop %%ebp"
			 : "+b"(out) : "S"(fn), "D"(frame) : "memory", "cc");
	int32_t flag;
	memcpy(&flag, frame + 0x40 - 0x38, 4);
	frame_kept = frame[0x40 - 0x34] == 0 && flag == 1;
	return out;
}

static uint32_t sim_aspect(uint32_t fn, int w, int h)
{
	int32_t cam[0x40] = {0};
	uint32_t bits;
	if (tg->pe) {
		float r;
		cam[0x84 / 4] = w;
		cam[0x88 / 4] = h;
		__asm__ volatile("call *%1\n\tfstps %0" : "=m"(r) : "r"(fn), "b"(cam) : "memory", "cc");
		memcpy(&bits, &r, 4);
		return bits;
	}
	cam[0x78 / 4] = w;
	cam[0x7c / 4] = h;
	__asm__ volatile("sub $0x20, %%esp\n\t"
			 "call *%1\n\t"
			 "movl 8(%%esp), %0\n\t"
			 "add $0x20, %%esp"
			 : "=&r"(bits) : "r"(fn), "S"(cam) : "memory", "cc");
	return bits;
}

static int32_t seen[11];

static void capture(void *root, int32_t *vp)
{
	(void)root;
	memcpy(seen, vp, sizeof seen);
}

static void __attribute__((thiscall)) capture_this(void *root, int32_t *vp)
{
	(void)root;
	memcpy(seen, vp, sizeof seen);
}

struct call {
	int kind;
	uint32_t a[5];
	float colour[4];
	uint32_t entry_esp;
};
static volatile struct call calls[16];
static volatile int ncalls, cutscene_playing;

#define ENTRY_ESP ((uint32_t)__builtin_frame_address(0) + 4)
#define STUB __attribute__((noinline, optimize("no-omit-frame-pointer")))

static void record(int kind, uint32_t esp, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e)
{
	if (ncalls == 16)
		return;
	volatile struct call *k = &calls[ncalls++];
	k->kind = kind, k->entry_esp = esp;
	k->a[0] = a, k->a[1] = b, k->a[2] = c, k->a[3] = d, k->a[4] = e;
	if (kind == 'c')
		for (int i = 0; i < 4; i++)
			k->colour[i] = ((float *)b)[i];
	// a callee owns its argument slots, so scribble over them like real code may
	volatile uint32_t *slots = (uint32_t *)(esp + 4);
	for (int i = 0; i < 5; i++)
		slots[i] = 0xdead0000u | i;
}

STUB static void stub_viewport(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) { record('v', ENTRY_ESP, a, b, c, d, e); }
STUB static void stub_scissor(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) { record('s', ENTRY_ESP, a, b, c, d, e); }
STUB static void stub_clear(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) { record('c', ENTRY_ESP, a, b, c, d, e); }
STUB static int stub_cutscene(uint32_t mgr) { record('p', ENTRY_ESP, mgr, 0, 0, 0, 0); return cutscene_playing; }

// the windows build passes no arguments, so no stack slot here is ours
static int stub_cutscene_global(void)
{
	if (ncalls < 16)
		calls[ncalls++].kind = 'p';
	return cutscene_playing;
}

static void redirect(uint32_t at, void *to)
{
	uint8_t *p = (uint8_t *)at;
	p[0] = 0xb8;
	memcpy(p + 1, &to, 4);
	p[5] = 0xff, p[6] = 0xe0;
}

static uint32_t d3d_vp[6], d3d_rects[8], d3d_clear[5], d3d_state[2];
static int d3d_calls[3];

// d3d9 methods pop their own arguments, and may reuse the slots meanwhile
static void __attribute__((stdcall)) dev_viewport(void *dev, uint32_t *vp)
{
	(void)dev;
	memcpy(d3d_vp, vp, sizeof d3d_vp);
	ncalls++, d3d_calls[0]++;
	memset(vp, 0xee, sizeof d3d_vp);
}

static void __attribute__((stdcall)) dev_state(void *dev, uint32_t state, uint32_t value)
{
	(void)dev;
	d3d_state[0] = state, d3d_state[1] = value;
	ncalls++, d3d_calls[1]++;
}

static void __attribute__((stdcall)) dev_clear(void *dev, uint32_t count, uint32_t *rects, uint32_t flags,
					       uint32_t colour, float z, uint32_t stencil)
{
	(void)dev;
	memcpy(d3d_rects, rects, sizeof d3d_rects);
	d3d_clear[0] = count, d3d_clear[1] = flags, d3d_clear[2] = colour, d3d_clear[4] = stencil;
	memcpy(&d3d_clear[3], &z, 4);
	ncalls++, d3d_calls[2]++;
}

static uint32_t d3d_rs[256], d3d_tss[2][32], d3d_fvf, d3d_draw[4], d3d_verts[60];
static int d3d_blocks, d3d_applied, d3d_released, d3d_live, d3d_texture_set, d3d_shaders_off;

static uint32_t __attribute__((stdcall)) block_apply(void *b) { (void)b; d3d_applied += d3d_live; return 0; }
static uint32_t __attribute__((stdcall)) block_release(void *b) { (void)b; d3d_released++, d3d_live = 0; return 0; }
static void *block_vtable[8] = {0, 0, (void *)block_release, 0, 0, (void *)block_apply};
static void *state_block[1] = {block_vtable};

static uint32_t __attribute__((stdcall)) dev_block(void *dev, uint32_t type, void **out)
{
	(void)dev;
	ncalls++, d3d_blocks++, d3d_live = type == 1;
	*out = state_block;
	return 0;
}

static uint32_t __attribute__((stdcall)) dev_state_any(void *dev, uint32_t state, uint32_t value)
{
	dev_state(dev, state, value);
	if (state < 256)
		d3d_rs[state] = value;
	return 0;
}

static uint32_t __attribute__((stdcall)) dev_tss(void *dev, uint32_t stage, uint32_t type, uint32_t value)
{
	(void)dev;
	ncalls++;
	if (stage < 2 && type < 32)
		d3d_tss[stage][type] = value;
	return 0;
}

static uint32_t __attribute__((stdcall)) dev_texture(void *dev, uint32_t stage, void *tex)
{
	(void)dev;
	ncalls++, d3d_texture_set += stage == 0 && !tex;
	return 0;
}

static uint32_t __attribute__((stdcall)) dev_shader(void *dev, void *shader)
{
	(void)dev;
	ncalls++, d3d_shaders_off += !shader;
	return 0;
}

static uint32_t __attribute__((stdcall)) dev_fvf(void *dev, uint32_t fvf)
{
	(void)dev;
	ncalls++, d3d_fvf = fvf;
	return 0;
}

static uint32_t __attribute__((stdcall)) dev_draw_up(void *dev, uint32_t type, uint32_t count, uint32_t *verts, uint32_t stride)
{
	(void)dev;
	ncalls++;
	d3d_draw[0] = type, d3d_draw[1] = count, d3d_draw[2] = stride, d3d_draw[3] = d3d_live;
	memcpy(d3d_verts, verts, sizeof d3d_verts);
	memset(verts, 0xee, sizeof d3d_verts);
	return 0;
}

static void *dev_vtable[0x80];
static void *device[1] = {dev_vtable};
static uint32_t gfx_holder[0x80];

static void win_in_game_session(void);

static void stub_render_calls(void)
{
	if (tg->pe) {
		dev_vtable[0xbc / 4] = (void *)dev_viewport;
		dev_vtable[0xe4 / 4] = (void *)dev_state_any;
		dev_vtable[0xac / 4] = (void *)dev_clear;
		dev_vtable[0xec / 4] = (void *)dev_block;
		dev_vtable[0x104 / 4] = (void *)dev_texture;
		dev_vtable[0x10c / 4] = (void *)dev_tss;
		dev_vtable[0x14c / 4] = (void *)dev_draw_up;
		dev_vtable[0x164 / 4] = (void *)dev_fvf;
		dev_vtable[0x170 / 4] = (void *)dev_shader;
		dev_vtable[0x1ac / 4] = (void *)dev_shader;
		gfx_holder[0xa4 / 4] = (uint32_t)device;
		gfx[8 / 4] = (uint32_t)gfx_holder;
		redirect(tg->cutscene_fn, stub_cutscene_global);
		win_in_game_session();
		return;
	}
	redirect(tg->set_viewport, stub_viewport);
	redirect(tg->set_scissor, stub_scissor);
	redirect(tg->clear, stub_clear);
	redirect(tg->cutscene_fn, stub_cutscene);
}

#define RENDER_CONTEXT 0x5eed0000u

static uint32_t *owner_slot;
static uint32_t render_ctx = RENDER_CONTEXT;


// call the cave the way the game does, from a 16 byte aligned stack
static void flash_viewport(uint32_t fn, int32_t *view)
{
	static void *vtable[0x20];
	static void *root[1];
	uint32_t owner[0x20] = {0}, frame[8] = {0};
	vtable[0x54 / 4] = (void *)capture;
	vtable[0x50 / 4] = (void *)capture_this;
	root[0] = vtable;
	view[0] = (int32_t)root;
	owner[0x44 / 4] = (uint32_t)view;
	if (owner_slot)
		*owner_slot = (uint32_t)owner;
	if (tg->pe) {
		__asm__ volatile("call *%0" : : "r"(fn), "S"(owner) : "eax", "ecx", "edx", "memory", "cc");
		return;
	}
	frame[3] = RENDER_CONTEXT;
	int32_t *v = view;
	uint32_t rc = render_ctx, *o = owner;
	__asm__ volatile("push %%ebp\n\t"
			 "mov %%esp, %%eax\n\t"
			 "and $-16, %%esp\n\t"
			 "sub $0x70, %%esp\n\t"
			 "mov %%eax, 0x6c(%%esp)\n\t"
			 "mov %%edx, 0x54(%%esp)\n\t"
			 "mov %%edi, %%ebp\n\t"
			 "call *%%esi\n\t"
			 "mov 0x6c(%%esp), %%esp\n\t"
			 "pop %%ebp"
			 : "+c"(v), "+b"(o), "+d"(rc)
			 : "S"(fn), "D"(frame)
			 : "eax", "memory", "cc");
}

static float expected_stage(float x, int w, int h)
{
	if (w * 9 <= h * 16)
		return x * 1280;
	return ((x - 0.5f) * (9.0f * w / (16.0f * h)) + 0.5f) * 1280;
}

static void test_stage_x(uint32_t fn, int reg)
{
	static const int sizes[][2] = {{1920, 1080}, {2560, 1440}, {1024, 768}, {3440, 1440}, {2560, 1080}, {5120, 1440}};
	static const float xs[] = {0, 0.25f, 0.5f, 0.9f, 1};
	for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++)
		for (unsigned j = 0; j < sizeof xs / sizeof *xs; j++) {
			set_window(sizes[i][0], sizes[i][1]);
			float got = stage_x(fn, xs[j], reg), want = expected_stage(xs[j], sizes[i][0], sizes[i][1]);
			char name[64];
			snprintf(name, sizeof name, "stage_x%d_%dx%d_%.2f", reg, sizes[i][0], sizes[i][1], xs[j]);
			expect(name, fabsf(got - want) < 0.01f, "want=%.3f got=%.3f", want, got);
		}
}

static void test_mouse_x(uint32_t fn)
{
	static const int cases[][4] = {
		{1920, 1080, 700, 700}, {2560, 1440, 1000, 1000}, {1280, 1024, 50, 50},
		{3440, 1440, 1720, 1280}, {2560, 1080, 1280, 960}, {5120, 1440, 2560, 1280}, {3440, 1440, 100, -340},
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		set_window(cases[i][0], cases[i][1]);
		int got = mouse_x(fn, cases[i][2]);
		char name[64];
		snprintf(name, sizeof name, "mouse_x_%dx%d_%d", cases[i][0], cases[i][1], cases[i][2]);
		expect(name, got == cases[i][3] && frame_kept, "want=%d got=%d frame_kept=%d", cases[i][3], got, frame_kept);
	}
}

static void test_sim_aspect(uint32_t fn)
{
	static const int sizes[][2] = {{1920, 1080}, {1024, 768}, {2560, 1440}, {3440, 1440}, {5120, 1440}};
	for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
		int w = sizes[i][0], h = sizes[i][1];
		uint32_t bits = sim_aspect(fn, w, h);
		float got;
		memcpy(&got, &bits, 4);
		char name[64];
		snprintf(name, sizeof name, "sim_aspect_%dx%d", w, h);
		if (w * 9 <= h * 16)
			expect(name, bits == 0x3fe38e39u, "want_bits=0x3fe38e39 got_bits=0x%08x", bits);
		else
			expect(name, fabsf(got - (float)w / h) < 1e-5f, "want=%.6f got=%.6f", (float)w / h, got);
	}
}

static void test_flash_viewport(uint32_t fn)
{
	static const int cases[][6] = {
		{1920, 1080, 1920, 1080, 1920, 0}, {2560, 1440, 2560, 1440, 2560, 0},
		{3440, 1440, 3440, 1440, 2560, 440}, {5120, 1440, 5120, 1440, 2560, 1280},
		{2560, 1080, 2560, 1080, 1920, 320}, {3440, 1440, 3000, 1440, 3000, 0},
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		int32_t view[0x20] = {0};
		view[0x10 / 4] = 1280, view[0x14 / 4] = 720;
		view[0x2c / 4] = cases[i][0], view[0x30 / 4] = cases[i][1];
		view[0x3c / 4] = cases[i][2], view[0x40 / 4] = cases[i][3];
		memset(seen, 0, sizeof seen);
		set_window(cases[i][0], cases[i][1]);
		flash_viewport(fn, view);
		char name[64];
		snprintf(name, sizeof name, "flash_viewport_%dx%d_w%d", cases[i][0], cases[i][1], cases[i][2]);
		int ok = seen[0] == cases[i][0] && seen[1] == cases[i][1] && seen[4] == cases[i][4] &&
			 seen[2] == cases[i][5] && seen[5] == cases[i][3];
		expect(name, ok, "want=%d,%d+%d got=%d,%d+%d", cases[i][5], cases[i][4], cases[i][3], seen[2], seen[4], seen[5]);
		int restored = view[0x3c / 4] == cases[i][2] && view[0x34 / 4] == 0;
		expect(strcat(name, "_restored"), restored, "width=%d left=%d", view[0x3c / 4], view[0x34 / 4]);
	}
}

static int bars_drawn(uint32_t fn, int w, int h)
{
	int32_t view[0x20] = {0};
	view[0x10 / 4] = 1280, view[0x14 / 4] = 720;
	view[0x2c / 4] = w, view[0x30 / 4] = h, view[0x3c / 4] = w, view[0x40 / 4] = h;
	set_window(w, h);
	ncalls = 0;
	flash_viewport(fn, view);
	int render = 0;
	for (int i = 0; i < ncalls; i++)
		render += calls[i].kind != 'p';
	return render;
}

struct blit {
	float box[4], colour[4];
};
static volatile struct blit blits[4];
static volatile int nblits;

STUB static void stub_blit(uint32_t ctx, uint32_t src, uint32_t dst, uint32_t shader, uint32_t sbox,
			   float *box, float *colour, uint32_t flag)
{
	(void)ctx, (void)src, (void)dst, (void)shader, (void)sbox, (void)flag;
	if (nblits < 4) {
		for (int i = 0; i < 4; i++)
			blits[nblits].box[i] = box ? box[i] : -1, blits[nblits].colour[i] = colour[i];
	}
	nblits++;
}

static uint8_t menu_session[0x40], menu_gui[0x200];

static volatile int no_session;

static void *stub_session(void *mgr)
{
	(void)mgr;
	return no_session ? NULL : menu_session;
}

static uint8_t hud[0x100];
static volatile int hud_asked;

static void *stub_hud(void)
{
	hud_asked++;
	return hud;
}

// a running game with no menu open
static void in_game_session(void)
{
	static uint8_t mgr[0x40];
	memset(menu_gui, 0, sizeof menu_gui);
	*(uint32_t *)0x09182dd0 = (uint32_t)mgr;
	*(uint32_t *)(menu_session + 0x14) = (uint32_t)menu_gui;
	redirect(0x086041d0, stub_session);
	redirect(0x085e8920, stub_hud);
	redirect(0x088ff7b0, stub_blit);
}

#define WIN_SESSIONS 0x00a8fc98u
#define WIN_ACTIVE_SESSION 0x0054f650u
#define WIN_LOCAL_HUD 0x005802a0u

static void win_in_game_session(void)
{
	static uint8_t mgr[0x40];
	memset(menu_gui, 0, sizeof menu_gui);
	*(uint32_t *)(WIN_SESSIONS + delta) = (uint32_t)mgr;
	*(uint32_t *)(menu_session + 0x14) = (uint32_t)menu_gui;
	redirect(WIN_ACTIVE_SESSION + delta, stub_session);
	redirect(WIN_LOCAL_HUD + delta, stub_hud);
}

static void test_battle_bars_d3d(uint32_t fn)
{
	uint8_t *battle = (uint8_t *)tg->battle;
	uint32_t *cutscenes = (uint32_t *)tg->cutscenes;
	static const uint32_t vp[6] = {0, 0, 3440, 1440, 0, 0x3f800000};
	static const uint32_t rects[8] = {0, 0, 440, 1440, 3000, 0, 3440, 1440};
	static const uint32_t clear[5] = {2, 1, 0xff000000, 0x3f800000, 0};
	*battle = 0, *cutscenes = 0;
	int n = bars_drawn(fn, 3440, 1440);
	expect("battle_bars_off_outside_battle", n == 0, "render_calls=%d", n);
	*battle = 1;
	n = bars_drawn(fn, 2560, 1440);
	expect("battle_bars_none_at_16x9", n == 0, "render_calls=%d", n);
	memset(d3d_calls, 0, sizeof d3d_calls);
	n = bars_drawn(fn, 3440, 1440);
	int ok = n == 3 && d3d_calls[0] == 1 && d3d_calls[1] == 1 && d3d_calls[2] == 1 &&
		 !memcmp(d3d_vp, vp, sizeof vp) && d3d_state[0] == 0xae && d3d_state[1] == 0 &&
		 !memcmp(d3d_rects, rects, sizeof rects) && !memcmp(d3d_clear, clear, sizeof clear);
	expect("battle_bars_sequence", ok, "render_calls=%d vp=%u,%u rect1_x2=%u rect2_x1=%u clear_count=%u colour=0x%08x",
	       n, d3d_vp[2], d3d_vp[3], d3d_rects[2], d3d_rects[4], d3d_clear[0], d3d_clear[2]);
	*cutscenes = 0x1234, cutscene_playing = 0;
	n = bars_drawn(fn, 3440, 1440);
	expect("battle_bars_no_cutscene", n == 3, "render_calls=%d", n);
	cutscene_playing = 1;
	n = bars_drawn(fn, 3440, 1440);
	expect("battle_bars_hidden_in_cutscene", n == 0, "render_calls=%d", n);
	*battle = 0, *cutscenes = 0, cutscene_playing = 0;
}

static void test_battle_bars(uint32_t fn)
{
	if (tg->pe) {
		test_battle_bars_d3d(fn);
		return;
	}
	in_game_session();
	uint8_t *battle = (uint8_t *)tg->battle;
	uint32_t *cutscenes = (uint32_t *)tg->cutscenes;
	static const uint32_t want[6][5] = {
		{RENDER_CONTEXT, 0, 0, 3440, 1440}, {RENDER_CONTEXT, 0, 0, 440, 1440}, {RENDER_CONTEXT, 0, 1, 0, 0},
		{RENDER_CONTEXT, 3000, 0, 440, 1440}, {RENDER_CONTEXT, 0, 1, 0, 0}, {RENDER_CONTEXT, 0, 0, 3440, 1440},
	};
	static const int kinds[6] = {'v', 's', 'c', 's', 'c', 's'};
	*battle = 0, *cutscenes = 0;
	int n = bars_drawn(fn, 3440, 1440);
	expect("battle_bars_off_outside_battle", n == 0, "render_calls=%d", n);
	*battle = 1;
	n = bars_drawn(fn, 2560, 1440);
	expect("battle_bars_none_at_16x9", n == 0, "render_calls=%d", n);
	n = bars_drawn(fn, 3440, 1440);
	int ok = n == 6;
	for (int i = 0; ok && i < 6; i++) {
		ok = calls[i].kind == kinds[i] && calls[i].entry_esp % 16 == 12;
		for (int j = 0; ok && j < 5; j++)
			ok = j == 1 && kinds[i] == 'c' ? 1 : calls[i].a[j] == want[i][j];
		if (ok && kinds[i] == 'c')
			ok = calls[i].colour[0] == 0 && calls[i].colour[1] == 0 && calls[i].colour[2] == 0 && calls[i].colour[3] == 1;
	}
	expect("battle_bars_sequence", ok, "render_calls=%d first_kind=%c first_x=%u esp_mod16=%u", n,
	       n ? calls[0].kind : '-', n ? calls[0].a[1] : 0, n ? calls[0].entry_esp % 16 : 0);
	*cutscenes = 0x1234, cutscene_playing = 0;
	n = bars_drawn(fn, 3440, 1440);
	expect("battle_bars_no_cutscene", n == 6 && calls[0].kind == 'p' && calls[0].a[0] == 0x1234,
	       "render_calls=%d asked=%d", n, calls[0].kind == 'p');
	cutscene_playing = 1;
	if (tg->border)
		*(uint8_t *)tg->border = 0;
	n = bars_drawn(fn, 3440, 1440);
	expect("battle_bars_hidden_in_cutscene", n == 0, "render_calls=%d", n);
	if (tg->border) {
		*(uint8_t *)tg->border = 1;
		n = bars_drawn(fn, 3440, 1440);
		expect("battle_bars_cutscene_with_border", n == 6, "render_calls=%d", n);
	}
	*battle = 0, *cutscenes = 0, cutscene_playing = 0;
}

static uint32_t jmp_target(uint32_t site)
{
	uint8_t *p = (uint8_t *)site;
	if (p[0] != 0xe9) {
		printf("[unit] refused: no jmp at site 0x%08x (byte 0x%02x)\n", site, p[0]);
		exit(1);
	}
	return site + 5 + *(int32_t *)(p + 1);
}

static int stair_mode, stair_calls;
static void *stair_world;
static float stair_dt;

static void stub_player_step(uint8_t *ch, void *world, float dt)
{
	stair_world = world, stair_dt = dt;
	stair_calls++;
	(*(uint32_t *)(ch + 0x0c))++;
	(*(uint32_t *)(ch + 0xbc))++;
	float wx = *(float *)(ch + 0x20), wz = *(float *)(ch + 0x28);
	float *pos = (float *)(ch + 0x40);
	float *gpos = (float *)(*(uint8_t **)(ch + 4) + 0x40);
	float spd = hypotf(wx, wz);
	if (stair_mode == 1) {
		if (spd < 0.10f) {
			pos[0] -= 0.01f;
		} else {
			pos[0] += 0.21f;
			pos[1] += 0.12f;
		}
	} else if (stair_mode == 2) {
		if (spd < 0.10f) {
			pos[0] -= 0.02f;
			pos[2] += 0.04f;
		} else {
			pos[0] += 0.15f;
			pos[1] += 0.12f;
			pos[2] += 0.15f;
		}
	} else if (stair_mode == 3) {
		pos[0] += 0.001f;
	} else {
		pos[0] += wx;
		pos[2] += wz;
	}
	memcpy(gpos, pos, 12);
}

static void test_cq1_high_fps(void)
{
	if (strcmp(tg->name, "cq1-81338-linux") != 0)
		return;
	static uint32_t dev[0x600 / 4];
	static uint32_t modes[6];
	dev[0x588 / 4] = 0;
	dev[0x57c / 4] = 1 << 6;
	dev[0x584 / 4] = (uint32_t)modes;
	gfx[1] = (uint32_t)dev;
	*(uint32_t *)tg->gfx_ptr = (uint32_t)gfx;

	uint32_t apply_rate = call_target(0x0872b71e);
	static uint8_t simw[0xb00];
	static const int rates[] = {30, 120, 180};
	for (unsigned i = 0; i < 3; i++) {
		memset(simw, 0, sizeof simw);
		*(float *)(simw + 0xa4c) = 1.0f;
		*(float *)(simw + 0xa50) = 0.25f;
		modes[5] = (uint32_t)rates[i];
		((void (*)(void *))apply_rate)(simw);
		float period = *(float *)(simw + 0xa3c);
		float flash_dt = *(float *)0x09175f6c;
		float want = 1.0f / rates[i];
		char name[64];
		snprintf(name, sizeof name, "rate_all_worlds_%dhz", rates[i]);
		expect(name, fabsf(period - want) < 1e-6f && fabsf(flash_dt - want) < 1e-6f,
		       "want=%.6f period=%.6f flash=%.6f", want, period, flash_dt);
	}

	modes[5] = 180;
	uint32_t p14 = call_target(0x088185de);
	uint8_t nav[0x100] = {0};
	*(uint32_t *)(nav + 0x78) = 13;
	uint32_t fl = 0;
	__asm__ volatile("call *%1\n\tpushfl\n\tpopl %0" : "=r"(fl) : "r"(p14), "b"(nav) : "eax", "memory", "cc");
	int le14 = ((fl >> 6) & 1) || (((fl >> 7) & 1) != ((fl >> 11) & 1));
	expect("path_tick14_180hz_under", *(uint32_t *)(nav + 0x78) == 14 && le14, "val=%u le=%d", *(uint32_t *)(nav + 0x78), le14);
	*(uint32_t *)(nav + 0x78) = 84;
	__asm__ volatile("call *%1\n\tpushfl\n\tpopl %0" : "=r"(fl) : "r"(p14), "b"(nav) : "eax", "memory", "cc");
	int gt84 = !(((fl >> 6) & 1) || (((fl >> 7) & 1) != ((fl >> 11) & 1)));
	expect("path_tick14_180hz_over", *(uint32_t *)(nav + 0x78) == 85 && gt84, "val=%u gt=%d", *(uint32_t *)(nav + 0x78), gt84);

	uint32_t due_fn = call_target(0x0870ce2d);
	static const int due_rates[2] = {30, 180}, due_want[2] = {12, 2};
	for (int r = 0; r < 2; r++) {
		modes[5] = (uint32_t)due_rates[r];
		int due = 0;
		for (uint32_t tick = 1; tick <= 13; tick++) {
			*(uint32_t *)(simw + 0xa28) = tick;
			__asm__ volatile("call *%1\n\tpushfl\n\tpopl %0" : "=r"(fl) : "r"(due_fn), "a"(simw) : "memory", "cc");
			due += (fl >> 6) & 1;
		}
		char name[64];
		snprintf(name, sizeof name, "trigger_due_%dhz", due_rates[r]);
		expect(name, due == due_want[r], "due=%d want=%d of ticks 1..13", due, due_want[r]);
	}
	modes[5] = 180;

	redirect(0x08a03670, stub_player_step);
	uint32_t stair_fn = jmp_target(0x08a03a3f);
	uint8_t ch[0x100], ghost[0x80];

	memset(ch, 0, sizeof ch);
	memset(ghost, 0, sizeof ghost);
	*(void **)(ch + 4) = ghost;
	*(float *)(ch + 0x40) = -12.0f;
	*(float *)(ch + 0x44) = 2.9f;
	*(float *)(ch + 0x48) = 27.0f;
	memcpy(ghost + 0x40, ch + 0x40, 12);
	*(float *)(ch + 0x20) = 0.035f;
	stair_mode = 1;
	stair_calls = 0;
	((void (*)(void *, void *, float))stair_fn)(ch, NULL, 1.0f / 180.0f);
	expect("stair_90deg_smooth_180hz",
	       stair_calls == 2 && fabsf(*(float *)(ch + 0x40) - (-11.965f)) < 0.002f &&
	       fabsf(*(float *)(ch + 0x44) - 3.020f) < 0.002f && fabsf(*(float *)(ch + 0x48) - 27.0f) < 0.002f,
	       "calls=%d x=%.4f y=%.4f z=%.4f", stair_calls, *(float *)(ch + 0x40), *(float *)(ch + 0x44), *(float *)(ch + 0x48));

	memset(ch, 0, sizeof ch);
	memset(ghost, 0, sizeof ghost);
	*(void **)(ch + 4) = ghost;
	*(float *)(ch + 0x40) = -12.0f;
	*(float *)(ch + 0x44) = 2.9f;
	*(float *)(ch + 0x48) = 27.0f;
	memcpy(ghost + 0x40, ch + 0x40, 12);
	*(float *)(ch + 0x20) = 0.025f;
	*(float *)(ch + 0x28) = 0.025f;
	stair_mode = 2;
	stair_calls = 0;
	((void (*)(void *, void *, float))stair_fn)(ch, NULL, 1.0f / 180.0f);
	expect("stair_45deg_smooth_180hz",
	       stair_calls == 2 && fabsf(*(float *)(ch + 0x40) - (-11.975f)) < 0.002f &&
	       fabsf(*(float *)(ch + 0x44) - 3.020f) < 0.002f && fabsf(*(float *)(ch + 0x48) - 27.025f) < 0.002f,
	       "calls=%d x=%.4f y=%.4f z=%.4f", stair_calls, *(float *)(ch + 0x40), *(float *)(ch + 0x44), *(float *)(ch + 0x48));

	memset(ch, 0, sizeof ch);
	memset(ghost, 0, sizeof ghost);
	*(void **)(ch + 4) = ghost;
	*(float *)(ch + 0x20) = 0.035f;
	stair_mode = 3;
	stair_calls = 0;
	((void (*)(void *, void *, float))stair_fn)(ch, NULL, 1.0f / 180.0f);
	expect("stair_flat_wall_blocked",
	       stair_calls == 2 && fabsf(*(float *)(ch + 0x40) - 0.001f) < 0.0005f && fabsf(*(float *)(ch + 0x44)) < 0.0005f,
	       "calls=%d x=%.4f y=%.4f", stair_calls, *(float *)(ch + 0x40), *(float *)(ch + 0x44));

	memset(ch, 0, sizeof ch);
	memset(ghost, 0, sizeof ghost);
	*(void **)(ch + 4) = ghost;
	*(float *)(ch + 0x20) = 0.21f;
	stair_mode = 0;
	stair_calls = 0;
	((void (*)(void *, void *, float))stair_fn)(ch, NULL, 1.0f / 30.0f);
	expect("stair_30hz_passthrough",
	       stair_calls == 1 && fabsf(*(float *)(ch + 0x40) - 0.21f) < 0.001f,
	       "calls=%d x=%.4f", stair_calls, *(float *)(ch + 0x40));
}

// the windows player step takes the character in eax, the world in edi and pops dt
void win_step_thunk(void);
__asm__(".text\n"
	"win_step_thunk:\n\t"
	"pushl %ebp\n\t"
	"movl %esp, %ebp\n\t"
	"andl $-16, %esp\n\t"
	"subl $4, %esp\n\t"
	"pushl 8(%ebp)\n\t"
	"pushl %edi\n\t"
	"pushl %eax\n\t"
	"call stub_player_step\n\t"
	"movl %ebp, %esp\n\t"
	"popl %ebp\n\t"
	"ret $4\n");

static uint32_t win_modes[14];

// the applied mode is the second one, the pending first one runs at 50 Hz
static void set_rate(int hz)
{
	win_modes[6] = 50;
	win_modes[13] = (uint32_t)hz;
	gfx_holder[0x164 / 4] = 2;
	gfx_holder[0x168 / 4] = (uint32_t)win_modes;
	gfx_holder[0x16c / 4] = 0;
	gfx_holder[0x170 / 4] = 1;
	gfx[8 / 4] = (uint32_t)gfx_holder;
	*(uint32_t *)tg->gfx_ptr = (uint32_t)gfx;
}

static uint32_t bits(float f)
{
	uint32_t b;
	memcpy(&b, &f, 4);
	return b;
}

static float st0_helper(uint32_t fn)
{
	float got;
	__asm__ volatile("call *%1\n\tfstps %0" : "=m"(got) : "r"(fn) : "eax", "ecx", "edx", "memory", "cc");
	return got;
}

// counter helpers bump edi+off, then the original branch means count > n
static int tick_over(uint32_t fn, uint8_t *obj, int off, uint32_t start, int add_esi, int sign)
{
	uint32_t fl, sentinel = 0x5eed;
	*(uint32_t *)(obj + off) = start;
	if (add_esi)
		__asm__ volatile("call *%2\n\tpushfl\n\tpopl %0" : "=r"(fl), "+c"(sentinel) : "r"(fn), "D"(obj), "S"(1) : "eax", "edx", "memory", "cc");
	else
		__asm__ volatile("call *%2\n\tpushfl\n\tpopl %0" : "=r"(fl), "+c"(sentinel) : "r"(fn), "D"(obj) : "eax", "edx", "memory", "cc");
	if (sentinel != 0x5eed || *(uint32_t *)(obj + off) != start + 1)
		return -1;
	return sign ? (((fl >> 7) & 1) == ((fl >> 11) & 1)) : !(fl & 1);
}

static void test_win_high_fps(void)
{
	if (!tg->pe)
		return;
	static const int rates[] = {30, 60, 75, 120, 144, 165, 180, 240};
	uint32_t apply = call_target(0x005d318d + delta), check = call_target(0x005d1ec0 + delta);
	static uint8_t w[0xb00];
	for (unsigned i = 0; i < sizeof rates / sizeof *rates; i++) {
		int r = rates[i];
		char name[64];
		set_rate(r);
		for (int fast = 0; fast < 2; fast++) {
			memset(w, 0, sizeof w);
			*(float *)(w + 0xa50) = fast ? 2.0f : 1.0f;
			*(float *)(w + 0xa54) = fast ? 2.0f : 1.0f;
			w[0xa58] = 1;
			uint32_t keep = 0x1234;
			__asm__ volatile("call *%1" : "+S"(keep) : "r"(apply), "a"(w) : "ecx", "edx", "memory", "cc");
			float ts = *(float *)(w + 0xa50);
			float step = *(float *)(w + 0xa40), freq = *(float *)(w + 0xa44);
			float want_step = ts * (1.0f / r), want_freq = r / ts;
			uint32_t ticks = *(uint32_t *)(w + 0xa38), want_ticks = (fast ? 8 : 2) * (r / 30);
			int ok = bits(step) == bits(want_step) && bits(freq) == bits(want_freq) && ticks == want_ticks &&
				 w[0xa58] == 0 && *(float *)(w + 0xa48) == ts * ts && keep == 0x1234;
			if (r == 30)
				ok = ok && bits(step) == bits(ts * 0x1.111112p-5f) && bits(freq) == bits(30.0f / ts);
			snprintf(name, sizeof name, "win_rate_apply_%dhz%s", r, fast ? "_fast" : "");
			expect(name, ok, "step=%.7f/%.7f freq=%.3f/%.3f ticks=%u/%u flag=%d", step, want_step, freq, want_freq,
			       ticks, want_ticks, w[0xa58]);
		}
		memset(w, 0, sizeof w);
		*(float *)(w + 0xa50) = 1.0f;
		*(float *)(w + 0xa44) = 30.0f;
		*(float *)(w + 0xa40) = 0.25f;
		float x0;
		uint8_t *ecx_out;
		__asm__ volatile("call *%2\n\tmovss %%xmm0, %0" : "=m"(x0), "=c"(ecx_out) : "r"(check), "1"(w) : "eax", "edx", "xmm0", "xmm1", "xmm2", "memory", "cc");
		snprintf(name, sizeof name, "win_rate_check_%dhz", r);
		expect(name, w[0xa58] == (r != 30) && x0 == 0.25f && ecx_out == w, "flag=%d xmm0=%g ecx_kept=%d", w[0xa58], x0, ecx_out == w);

		float want_dt = 1.0f / r;
		static const uint32_t dt_sites[3] = {0x007407a9, 0x006e1f6d, 0x006e2097};
		static const char *dt_names[3] = {"bullet", "gamepad", "movie"};
		for (int k = 0; k < 3; k++) {
			float got = st0_helper(call_target(dt_sites[k] + delta));
			snprintf(name, sizeof name, "win_dt_%s_%dhz", dt_names[k], r);
			expect(name, bits(got) == bits(want_dt), "got=%.8f want=%.8f", got, want_dt);
		}
		float timer = 0.5f, timer_want = 0.5f + want_dt;
		uint32_t keep_all = 0xabcd;
		__asm__ volatile("movss %0, %%xmm0\n\tcall *%2\n\tmovss %%xmm0, %0"
				 : "+m"(timer), "+a"(keep_all) : "r"(call_target(0x006e1f3d + delta)) : "ecx", "edx", "xmm0", "memory", "cc");
		snprintf(name, sizeof name, "win_dt_flash_timer_%dhz", r);
		expect(name, bits(timer) == bits(timer_want) && keep_all == 0xabcd, "got=%.8f want=%.8f", timer, timer_want);

		float loco = st0_helper(call_target(0x0043bbb0 + delta)), loco_want = r == 30 ? 8.0f : 8.0f * r / 30;
		snprintf(name, sizeof name, "win_loco_ticks_%dhz", r);
		expect(name, fabsf(loco - loco_want) < 1e-4f && (r != 30 || loco == 8.0f), "got=%.5f want=%.5f", loco, loco_want);

		float m, keep4[4] = {1, 2, 3, 4}, out4[4];
		uint32_t keep_ax = 0x1101, keep_dx = 0x2202;
		__asm__ volatile("movups %3, %%xmm1\n\tmovaps %%xmm1, %%xmm2\n\tmovaps %%xmm1, %%xmm3\n\tmovaps %%xmm1, %%xmm4\n\t"
				 "call *%4\n\tmovss %%xmm0, %0\n\taddps %%xmm2, %%xmm1\n\taddps %%xmm3, %%xmm1\n\taddps %%xmm4, %%xmm1\n\tmovups %%xmm1, %1"
				 : "=m"(m), "=m"(out4), "+a"(keep_ax), "+m"(keep4) : "r"(call_target(0x00749b74 + delta)), "d"(keep_dx)
				 : "ecx", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "memory", "cc");
		uint32_t f0, f1;
		__asm__ volatile("stc\n\tpushfl\n\tpopl %0\n\tstc\n\tcall *%2\n\tpushfl\n\tpopl %1"
				 : "=&r"(f0), "=&r"(f1) : "r"(call_target(0x00749b74 + delta)) : "eax", "ecx", "edx", "xmm0", "memory", "cc");
		float m_want = 6.25e-6f * (30.0f / r) * (30.0f / r);
		snprintf(name, sizeof name, "win_min_step_%dhz", r);
		expect(name, fabsf(m - m_want) < m_want * 1e-3f && (r != 30 || bits(m) == bits(6.25e-6f)) && keep_ax == 0x1101 && f0 == f1 &&
		       out4[0] == 4 && out4[3] == 16, "got=%.4g want=%.4g ax=0x%x xmm=%g,%g", m, m_want, keep_ax, out4[0], out4[3]);

		uint8_t obj[0x100] = {0};
		struct { uint32_t site; int off, n, esi, sign; const char *name; } ticks[4] = {
			{0x00674521, 0x74, 4, 0, 0, "path_tick4"}, {0x006745cf, 0x78, 14, 0, 1, "path_tick14"},
			{0x005a8c6c, 0x14, 2, 1, 0, "fall_tick2_a"}, {0x005a8bfd, 0x14, 2, 1, 0, "fall_tick2_b"},
		};
		for (int k = 0; k < 4; k++) {
			uint32_t fn = call_target(ticks[k].site + delta), n = ticks[k].n * r / 30;
			int under = tick_over(fn, obj, ticks[k].off, n - 1, ticks[k].esi, ticks[k].sign);
			int over = tick_over(fn, obj, ticks[k].off, n, ticks[k].esi, ticks[k].sign);
			snprintf(name, sizeof name, "win_%s_%dhz", ticks[k].name, r);
			expect(name, under == 0 && over == 1, "limit=%u at_limit_over=%d past_limit_over=%d", n, under, over);
		}

		uint32_t counter = 0, *cp = &counter;
		__asm__ volatile("call *%1" : "+a"(cp) : "r"(call_target(0x0059a32a + delta)) : "ecx", "edx", "memory", "cc");
		snprintf(name, sizeof name, "win_conav_tick_%dhz", r);
		expect(name, counter == (uint32_t)r && cp == &counter, "got=%u", counter);

		uint32_t due_fn = call_target(0x0060fe2f + delta);
		int due = 0;
		for (uint32_t tick = 1; tick <= 13; tick++) {
			uint32_t fl, ce = 0x77;
			*(uint32_t *)(w + 0xa2c) = tick;
			__asm__ volatile("call *%2\n\tpushfl\n\tpopl %0" : "=r"(fl), "+c"(ce) : "r"(due_fn), "d"(w) : "eax", "memory", "cc");
			due += ((fl >> 6) & 1) && ce == 0x77;
		}
		int due_want = 0;
		for (int tick = 2; tick <= 13; tick++)
			due_want += tick % (r / 30) == 0;
		snprintf(name, sizeof name, "win_trigger_due_%dhz", r);
		expect(name, due == due_want, "due=%d want=%d of ticks 1..13", due, due_want);
	}

	static const int clamp[4][2] = {{24, 30}, {360, 240}, {0, 30}, {220, 220}};
	for (int k = 0; k < 4; k++) {
		set_rate(clamp[k][0]);
		float got = st0_helper(call_target(0x007407a9 + delta));
		char name[64];
		snprintf(name, sizeof name, "win_rate_clamp_%dhz", clamp[k][0]);
		expect(name, bits(got) == bits(1.0f / clamp[k][1]), "got=%.6f want=%.6f", got, 1.0f / clamp[k][1]);
	}
	gfx_holder[0x170 / 4] = 2;
	float none = st0_helper(call_target(0x007407a9 + delta));
	expect("win_rate_bad_mode_index", bits(none) == bits(1.0f / 30), "got=%.6f", none);

	set_rate(180);
	uint8_t *step = (uint8_t *)(0x00749a70 + delta);
	int32_t rel = (int32_t)((uint32_t)win_step_thunk - (uint32_t)(step + 5));
	step[0] = 0xe9;
	memcpy(step + 1, &rel, 4);
	uint32_t stair_fn = call_target(0x007436fe + delta);
	static const struct { int mode; float wx, wz, dt; int calls; float x, y, z, tol; const char *name; } st[4] = {
		{1, 0.035f, 0, 1.0f / 180, 2, -11.965f, 3.020f, 27.0f, 0.002f, "win_stair_90deg_smooth_180hz"},
		{2, 0.025f, 0.025f, 1.0f / 180, 2, -11.975f, 3.020f, 27.025f, 0.002f, "win_stair_45deg_smooth_180hz"},
		{3, 0.035f, 0, 1.0f / 180, 2, -11.999f, 2.9f, 27.0f, 0.0005f, "win_stair_flat_wall_blocked"},
		{0, 0.21f, 0, 1.0f / 30, 1, -11.79f, 2.9f, 27.0f, 0.001f, "win_stair_30hz_passthrough"},
	};
	for (int k = 0; k < 4; k++) {
		uint8_t ch[0x100] = {0}, ghost[0x80] = {0};
		*(void **)(ch + 4) = ghost;
		*(float *)(ch + 0x40) = -12.0f, *(float *)(ch + 0x44) = 2.9f, *(float *)(ch + 0x48) = 27.0f;
		memcpy(ghost + 0x40, ch + 0x40, 12);
		*(float *)(ch + 0x20) = st[k].wx, *(float *)(ch + 0x28) = st[k].wz;
		stair_mode = st[k].mode, stair_calls = 0;
		float dt = st[k].dt;
		uint32_t keep = 0x600d, world = 0x3000, sp0, sp1;
		void *chp = ch;
		stair_world = NULL, stair_dt = 0;
		__asm__ volatile("movl %%esp, %2\n\tpushl %5\n\tcall *%4\n\tmovl %%esp, %3"
				 : "+a"(chp), "+S"(keep), "=m"(sp0), "=m"(sp1) : "r"(stair_fn), "m"(dt), "D"(world) : "ecx", "edx", "memory", "cc");
		float *p = (float *)(ch + 0x40);
		// every path leaves the state of exactly one step behind
		uint32_t want_count = 1;
		int ok = stair_calls == st[k].calls && fabsf(p[0] - st[k].x) < st[k].tol && fabsf(p[1] - st[k].y) < st[k].tol &&
			 fabsf(p[2] - st[k].z) < st[k].tol && keep == 0x600d && sp0 == sp1 && stair_world == (void *)world &&
			 *(uint32_t *)(ch + 0x0c) == want_count && *(uint32_t *)(ch + 0xbc) == want_count;
		if (k < 2)
			ok = ok && stair_dt == dt;
		expect(st[k].name, ok, "calls=%d x=%.4f y=%.4f z=%.4f esi_kept=%d stack=%d world=%p dt=%.5f counts=%u,%u", stair_calls,
		       p[0], p[1], p[2], keep == 0x600d, (int)(sp1 - sp0), stair_world, stair_dt, *(uint32_t *)(ch + 0x0c),
		       *(uint32_t *)(ch + 0xbc));
	}
	set_rate(30);
}

static void test_min_step(void)
{
	if (strcmp(tg->name, "cq1-81338-linux") != 0)
		return;
	static const uint32_t sites[2] = {0x08a0375b, 0x08a03927};
	static const int rates[2] = {30, 180};
	float *dt = (float *)0x09175f6c;
	for (int s = 0; s < 2; s++)
		for (int r = 0; r < 2; r++) {
			uint32_t fn = call_target(sites[s]);
			float got, want = 6.25e-6f * (30.0f / rates[r]) * (30.0f / rates[r]);
			*dt = 1.0f / rates[r];
			__asm__ volatile("call *%1\n\tfstps %0" : "=m"(got) : "r"(fn) : "memory", "cc");
			char name[64];
			snprintf(name, sizeof name, "min_step_%d_%dhz", s, rates[r]);
			expect(name, fabsf(got - want) < want * 1e-3f, "got=%.4g want=%.4g", got, want);
		}
}

static sigjmp_buf warm_jb;

static void on_trap(int sig)
{
	(void)sig;
	siglongjmp(warm_jb, 1);
}

// warm time kept at the step loop, -1 when it returned early
static float warm_kept(uint32_t fn, uint32_t loop, float warm)
{
	static uint8_t inst[0x200], data[0x1000];
	uint8_t *at = (uint8_t *)loop, was = *at;
	*(float *)(inst + 0x108) = warm;
	*at = 0xcc;
	int trapped = sigsetjmp(warm_jb, 1);
	if (!trapped) {
		if (tg->pe)
			((void(__attribute__((thiscall)) *)(void *, void *, void *, void *, void *))fn)(data, inst, data, data, data);
		else
			((void (*)(void *, void *, void *, void *, void *))fn)(inst, data, data, data, data);
	}
	__asm__ volatile("fninit");
	*at = was;
	return trapped ? *(float *)(inst + 0x108) : -1;
}

static void test_warmup_clamp(void)
{
	static const uint32_t linux_sites[2][2] = {{0x08a96030, 0x08a96236}, {0x08a934d0, 0x08a936d6}};
	static const uint32_t win_sites[2][2] = {{0x004fe2a0, 0x004fe2de}, {0x004fe400, 0x004fe43e}};
	const uint32_t (*sites)[2] = !strcmp(tg->name, "cq1-81338-linux") ? linux_sites
				   : !strcmp(tg->name, "cq1-81338-windows") ? win_sites : NULL;
	if (!sites)
		return;
	signal(SIGTRAP, on_trap);
	static const float warms[] = {0.5f, 20.0f, 90.0f, 500.0f, 0.0f};
	static const float want[] = {0.5f, 20.0f, 90.0f, 90.0f, -1.0f};
	for (int s = 0; s < 2; s++)
		for (int i = 0; i < 5; i++) {
			float got = warm_kept(sites[s][0] + delta, sites[s][1] + delta, warms[i]);
			char name[64];
			snprintf(name, sizeof name, "warmup_clamp_%s_%g", s ? "ribbon" : "particle", warms[i]);
			expect(name, got == want[i], "warm=%g got=%g want=%g", warms[i], got, want[i]);
		}
	signal(SIGTRAP, SIG_DFL);
}

static int bar_vertex_ok(const uint32_t *v, float x, float y, uint32_t colour)
{
	float f[4];
	memcpy(f, v, sizeof f);
	return f[0] == x && f[1] == y && f[2] == 0 && f[3] == 1 && v[4] == colour;
}

static int bars_quads_ok(uint32_t colour)
{
	static const float xs[2][2] = {{-0.5f, 439.5f}, {2999.5f, 3439.5f}};
	static const int corners[6] = {0, 1, 2, 1, 3, 2};
	int ok = d3d_blocks == 1 && d3d_draw[0] == 4 && d3d_draw[1] == 4 && d3d_draw[2] == 20 && d3d_draw[3] == 1 &&
		 d3d_applied == 1 && d3d_released == 1 && d3d_fvf == 0x44 && d3d_texture_set == 1 && d3d_shaders_off == 2;
	ok = ok && d3d_vp[0] == 0 && d3d_vp[1] == 0 && d3d_vp[2] == 3440 && d3d_vp[3] == 1440 && d3d_vp[5] == 0x3f800000;
	ok = ok && d3d_rs[27] == 1 && d3d_rs[19] == 5 && d3d_rs[20] == 6 && d3d_rs[171] == 1 && d3d_rs[174] == 0 &&
	     d3d_rs[7] == 0 && d3d_rs[15] == 0 && d3d_rs[52] == 0 && d3d_rs[168] == 0xf && d3d_rs[22] == 1;
	ok = ok && d3d_tss[0][1] == 2 && d3d_tss[0][2] == 0 && d3d_tss[0][4] == 2 && d3d_tss[0][5] == 0 &&
	     d3d_tss[1][1] == 1 && d3d_tss[1][4] == 1;
	for (int b = 0; ok && b < 2; b++)
		for (int i = 0; ok && i < 6; i++)
			ok = bar_vertex_ok(d3d_verts + (b * 6 + i) * 5, xs[b][corners[i] & 1], corners[i] & 2 ? 1439.5f : -0.5f, colour);
	return ok;
}

static void reset_d3d_log(void)
{
	memset(d3d_rs, 0xcc, sizeof d3d_rs);
	memset(d3d_tss, 0xcc, sizeof d3d_tss);
	memset(d3d_vp, 0, sizeof d3d_vp);
	memset(d3d_draw, 0, sizeof d3d_draw);
	d3d_fvf = d3d_blocks = d3d_applied = d3d_released = d3d_live = d3d_texture_set = d3d_shaders_off = 0;
}

static int menu_drawn(uint32_t fn)
{
	reset_d3d_log();
	return bars_drawn(fn, 3440, 1440);
}

static void test_menu_bars_d3d(uint32_t fn)
{
	static const char *names[6] = {"stamp_shop", "notebook", "pause", "cutscene_pause", "char_select", "sell_screen"};
	static const uint32_t want[6] = {0xb9000000, 0xb9000000, 0, 0, 0xff000000, 0xff666666};
	win_in_game_session();
	*(uint8_t *)tg->battle = 0;
	for (int k = 0; k < 6; k++) {
		memset(menu_gui, 0, sizeof menu_gui);
		owner_slot = (uint32_t *)(menu_gui + 0x14c + 4 * k);
		int n = menu_drawn(fn);
		int ok = want[k] ? bars_quads_ok(want[k]) : n == 0;
		char name[64];
		snprintf(name, sizeof name, "menu_bars_%s", names[k]);
		expect(name, ok, "calls=%d blocks=%d draw=%u,%u,%u fvf=0x%x colour=0x%08x", n, d3d_blocks, d3d_draw[0],
		       d3d_draw[1], d3d_draw[2], d3d_fvf, d3d_verts[4]);
	}
	memset(menu_gui, 0, sizeof menu_gui);
	owner_slot = (uint32_t *)(menu_gui + 0x14c + 16);
	int n = bars_drawn(fn, 2560, 1440);
	expect("menu_bars_none_at_16x9", n == 0, "calls=%d", n);
	memset(menu_gui, 0, sizeof menu_gui);
	hud[0xdc] = 1;
	owner_slot = (uint32_t *)(hud + 0xd8);
	hud_asked = 0;
	n = menu_drawn(fn);
	expect("menu_bars_no_hud_lookup_without_players", hud_asked == 0 && n == 0, "asked=%d calls=%d", hud_asked, n);
	*(uint32_t *)(menu_gui + 0xdc) = (uint32_t)hud;
	owner_slot = (uint32_t *)(hud + 0xd8);
	menu_drawn(fn);
	expect("menu_bars_costume_chooser", bars_quads_ok(0xbd000000), "colour=0x%08x blocks=%d", d3d_verts[4], d3d_blocks);
	hud[0xdc] = 0;
	n = menu_drawn(fn);
	expect("menu_bars_none_with_chooser_closed", n == 0, "calls=%d", n);
	memset(hud, 0, sizeof hud);
	owner_slot = NULL;
	n = menu_drawn(fn);
	expect("menu_bars_none_without_menu", n == 0, "calls=%d", n);
	for (int c = 0; c < 3; c++) {
		if (c == 0)
			no_session = 1;
		else if (c == 1)
			*(uint32_t *)(menu_session + 0x14) = 0;
		else
			*(uint32_t *)(WIN_SESSIONS + delta) = 0;
		menu_drawn(fn);
		static const char *why[3] = {"menu_bars_black_without_session", "menu_bars_black_without_game",
					     "menu_bars_black_without_session_manager"};
		expect(why[c], bars_quads_ok(0xff000000), "colour=0x%08x blocks=%d", d3d_verts[4], d3d_blocks);
		no_session = 0;
		*(uint32_t *)(menu_session + 0x14) = (uint32_t)menu_gui;
	}
	gfx_holder[0xa4 / 4] = 0;
	n = menu_drawn(fn);
	expect("menu_bars_none_without_device", n == 0, "calls=%d", n);
	gfx_holder[0xa4 / 4] = (uint32_t)device;
	win_in_game_session();
}

static void test_menu_bars(uint32_t fn)
{
	if (tg->pe) {
		test_menu_bars_d3d(fn);
		return;
	}
	if (strcmp(tg->name, "cq1-81338-linux") != 0)
		return;
	static uint8_t ctx[0x1400];
	static const char *names[6] = {"stamp_shop", "notebook", "pause", "cutscene_pause", "char_select", "sell_screen"};
	static const float want[6][4] = {
		{0, 0, 0, 0.725f}, {0, 0, 0, 0.725f}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 1}, {0.4f, 0.4f, 0.4f, 1},
	};
	static const uint32_t scissors[3][2] = {{0, 440}, {3000, 440}, {0, 3440}};
	render_ctx = (uint32_t)ctx;
	in_game_session();
	*(uint8_t *)tg->battle = 0;
	for (int k = 0; k < 6; k++) {
		memset(menu_gui, 0, sizeof menu_gui);
		owner_slot = (uint32_t *)(menu_gui + 0x14c + 4 * k);
		nblits = 0;
		bars_drawn(fn, 3440, 1440);
		int opaque = want[k][3] == 1, none = want[k][3] == 0;
		int ok;
		if (none) {
			ok = ncalls == 0 && nblits == 0;
		} else {
			char kinds[6];
			int n = opaque ? 6 : 4;
			for (int i = 0; i < 6; i++)
				kinds[i] = "vscscs"[i];
			if (!opaque)
				kinds[2] = 's', kinds[3] = 's';
			ok = ncalls == n && nblits == (opaque ? 0 : 2) && calls[0].a[3] == 3440 && calls[0].a[4] == 1440;
			for (int i = 0; ok && i < n; i++)
				ok = calls[i].kind == kinds[i] && calls[i].entry_esp % 16 == 12;
			int s = 0;
			for (int i = 1; ok && i < n; i++) {
				if (calls[i].kind != 's')
					continue;
				ok = calls[i].a[1] == scissors[s][0] && calls[i].a[3] == scissors[s][1] && calls[i].a[4] == 1440;
				s++;
			}
			for (int i = 0; ok && i < 2; i++)
				for (int c = 0; c < 4; c++)
					ok = ok && (opaque ? calls[2 + 2 * i].colour[c] : blits[i].colour[c]) == want[k][c];
		}
		char name[64];
		snprintf(name, sizeof name, "menu_bars_%s", names[k]);
		expect(name, ok, "calls=%d blits=%d kinds=%c%c%c%c%c%c", ncalls, nblits, ncalls > 0 ? calls[0].kind : '-',
		       ncalls > 1 ? calls[1].kind : '-', ncalls > 2 ? calls[2].kind : '-', ncalls > 3 ? calls[3].kind : '-',
		       ncalls > 4 ? calls[4].kind : '-', ncalls > 5 ? calls[5].kind : '-');
	}
	memset(menu_gui, 0, sizeof menu_gui);
	hud[0xdc] = 1;
	owner_slot = (uint32_t *)(hud + 0xd8);
	hud_asked = nblits = 0;
	bars_drawn(fn, 3440, 1440);
	expect("menu_bars_no_hud_lookup_without_players", hud_asked == 0 && nblits == 0, "asked=%d blits=%d", hud_asked, nblits);
	*(uint32_t *)(menu_gui + 0xdc) = (uint32_t)hud;
	owner_slot = (uint32_t *)(hud + 0xd8);
	nblits = 0;
	bars_drawn(fn, 3440, 1440);
	int chooser = nblits == 2 && ncalls == 4 && fabsf(blits[0].colour[3] - 0.74f) < 1e-4f && blits[1].colour[3] == blits[0].colour[3];
	expect("menu_bars_costume_chooser", chooser, "blits=%d calls=%d alpha=%.3f", nblits, ncalls, blits[0].colour[3]);
	hud[0xdc] = 0;
	nblits = 0;
	int n = bars_drawn(fn, 3440, 1440);
	expect("menu_bars_none_with_chooser_closed", nblits == 0 && n == 0, "blits=%d calls=%d", nblits, n);
	memset(hud, 0, sizeof hud);
	owner_slot = NULL;
	nblits = 0;
	n = bars_drawn(fn, 3440, 1440);
	expect("menu_bars_none_without_menu", nblits == 0 && n == 0, "blits=%d calls=%d", nblits, n);
	for (int c = 0; c < 2; c++) {
		if (c == 0)
			no_session = 1;
		else
			*(uint32_t *)(menu_session + 0x14) = 0;
		nblits = 0;
		n = bars_drawn(fn, 3440, 1440);
		int black = n == 6 && nblits == 0 && calls[2].kind == 'c' && calls[4].kind == 'c';
		for (int i = 0; black && i < 4; i++)
			black = calls[2].colour[i] == (i == 3) && calls[4].colour[i] == (i == 3);
		expect(c == 0 ? "menu_bars_black_without_session" : "menu_bars_black_without_game", black, "calls=%d blits=%d", n, nblits);
		no_session = 0;
		*(uint32_t *)(menu_session + 0x14) = (uint32_t)menu_gui;
	}
	*(uint32_t *)0x09182dd0 = 0;
	render_ctx = RENDER_CONTEXT;
}

int main(int argc, char **argv)
{
	if (argc < 2 || argc > 3) {
		printf("[unit] refused: usage cave_test PATCHED_EXE [BASE]\n");
		return 2;
	}
	struct sigaction sa = {.sa_sigaction = on_crash, .sa_flags = SA_SIGINFO};
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGILL, &sa, NULL);
	int pe = map_exe(argv[1], argc == 3 ? strtoul(argv[2], NULL, 16) : 0);
	if (argc == 3 && !pe) {
		printf("[unit] refused: only a windows image can move\n");
		return 2;
	}
	tg = find_target(pe);
	printf("[unit] target=%s\n", tg->name);
	running = "stage_x";
	for (int i = 0; i < 2; i++)
		if (tg->stage[i])
			test_stage_x(call_target(tg->stage[i]), i);
	running = "mouse_x";
	test_mouse_x(call_target(tg->mouse));
	running = "sim_aspect";
	for (int i = 0; i < 2; i++)
		if (tg->sim[i])
			test_sim_aspect(call_target(tg->sim[i]));
	stub_render_calls();
	running = "flash_viewport";
	test_flash_viewport(call_target(tg->flash));
	running = "battle_bars";
	test_battle_bars(call_target(tg->flash));
	running = "menu_bars";
	test_menu_bars(call_target(tg->flash));
	running = "high_fps";
	test_cq1_high_fps();
	test_win_high_fps();
	test_min_step();
	running = "warmup_clamp";
	test_warmup_clamp();
	printf("[unit] checks=%d failures=%d\n", checks, failures);
	return failures != 0;
}
