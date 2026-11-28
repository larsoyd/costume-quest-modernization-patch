#define _GNU_SOURCE
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct target {
	const char *name;
	uint32_t flash, size_rule, sim[2], mouse, stage[3], dll_flags;
	uint32_t gfx_ptr, override_ptr;
};

static const struct target targets[] = {
	{"cq2-444696-windows", 0x00486681, 0x0048ce9f, {0x005030e6, 0x00503125}, 0x0047e200,
	 {0x0073bfb4, 0x007f3fb7, 0x007f40d3}, 0x00400186, 0x00c8a744, 0x00c89b88},
	{"cq2-444696-windows-dx9", 0x004863a1, 0x0048cbfd, {0x00502e26, 0x00502e65}, 0x0047e130,
	 {0x0073c974, 0x007f51c7, 0x007f52e3}, 0x00400176, 0x00c8d6c4, 0x00c8cb08},
};
static const struct target *tg;
static int failures, checks;

static void expect(const char *name, int ok, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void expect(const char *name, int ok, const char *fmt, ...)
{
	va_list ap;
	checks++;
	failures += !ok;
	printf("[unit] %s %s result=%s ", tg ? tg->name : "-", name, ok ? "PASS" : "FAIL");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
}

// maps headers and every section at its virtual address, zero filling the tail
static void map_pe(const char *path)
{
	int fd = open(path, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st)) {
		printf("[unit] refused: cannot open %s\n", path);
		exit(2);
	}
	uint8_t *f = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (f == MAP_FAILED || f[0] != 'M' || f[1] != 'Z') {
		printf("[unit] refused: %s is not a windows executable\n", path);
		exit(2);
	}
	uint32_t pe = *(uint32_t *)(f + 0x3c), base = *(uint32_t *)(f + pe + 24 + 28);
	uint32_t image = *(uint32_t *)(f + pe + 24 + 56), headers = *(uint32_t *)(f + pe + 24 + 60);
	uint16_t count = *(uint16_t *)(f + pe + 6), opt = *(uint16_t *)(f + pe + 20);
	void *at = mmap((void *)base, (image + 0xfff) & ~0xfffu, PROT_READ | PROT_WRITE | PROT_EXEC,
			MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	if (at != (void *)base) {
		printf("[unit] refused: cannot map image at 0x%08x\n", base);
		exit(2);
	}
	memcpy((void *)base, f, headers);
	for (int i = 0; i < count; i++) {
		uint8_t *s = f + pe + 24 + opt + i * 40;
		uint32_t rva = *(uint32_t *)(s + 12), raw = *(uint32_t *)(s + 16), off = *(uint32_t *)(s + 20);
		memcpy((void *)(base + rva), f + off, raw);
	}
	munmap(f, st.st_size);
	close(fd);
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

static const struct target *find_target(void)
{
	for (unsigned i = 0; i < sizeof targets / sizeof *targets; i++) {
		const struct target *t = &targets[i];
		if (*(uint8_t *)t->flash == 0xe8 && *(uint8_t *)t->mouse == 0xe8 && *(uint8_t *)t->sim[0] == 0xe8)
			return t;
	}
	printf("[unit] refused: no known patched build at the expected addresses\n");
	exit(1);
}

static uint32_t no_override;
static uint32_t window[0x20];
static uint32_t gfx[0x80];

static void set_window(int w, int h)
{
	((uint16_t *)window)[0x24 / 2] = w;
	((uint16_t *)window)[0x26 / 2] = h;
	gfx[0xec / 4] = (uint32_t)window;
	*(uint32_t *)tg->gfx_ptr = (uint32_t)gfx;
	*(uint32_t *)tg->override_ptr = (uint32_t)&no_override;
}

float call_st0(uint32_t fn, float x);
float call_sim(uint32_t fn, void *camera);
int call_mouse(uint32_t fn, int x, void *frame, uint32_t *out);
uint32_t call_flash(uint32_t fn, void *movie);
__asm__(".text\n"
	"call_st0:\n\tflds 8(%esp)\n\tcall *4(%esp)\n\tret\n"
	"call_sim:\n\tpush %ebx\n\tmov 12(%esp), %ebx\n\tcall *8(%esp)\n\tpop %ebx\n\tret\n"
	"call_mouse:\n\tpush %ebp\n\tpush %ebx\n\tmov 16(%esp), %ebx\n\tmov 20(%esp), %ebp\n"
	"\tcall *12(%esp)\n\tmov 24(%esp), %ecx\n\tmov %eax, (%ecx)\n\tfstps 4(%ecx)\n"
	"\tmov %ebx, %eax\n\tpop %ebx\n\tpop %ebp\n\tret\n"
	"call_flash:\n\tpush %esi\n\tpush %edi\n\tpush %ebx\n\tmov 20(%esp), %esi\n\tmov $0x5eed5eed, %edi\n"
	"\tmov $0x0bb0bb0b, %ebx\n\tcall *16(%esp)\n\tmov %edi, %eax\n\txor %ebx, %eax\n"
	"\tpop %ebx\n\tpop %edi\n\tpop %esi\n\tret\n");

static float expected_stage(float x, int w, int h)
{
	if (w * 9 <= h * 16)
		return x * 1280;
	return ((x - 0.5f) * (9.0f * w / (16.0f * h)) + 0.5f) * 1280;
}

static void test_stage_x(void)
{
	static const int sizes[][2] = {{1920, 1080}, {2560, 1440}, {1024, 768}, {3440, 1440}, {2560, 1080}, {5120, 1440}};
	static const float xs[] = {0, 0.25f, 0.5f, 0.9f, 1, -1};
	for (int s = 0; s < 3; s++)
		for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++)
			for (unsigned j = 0; j < sizeof xs / sizeof *xs; j++) {
				set_window(sizes[i][0], sizes[i][1]);
				float got = call_st0(call_target(tg->stage[s]), xs[j]), want = expected_stage(xs[j], sizes[i][0], sizes[i][1]);
				char name[80];
				snprintf(name, sizeof name, "stage_x_site%d_%dx%d_%.2f", s, sizes[i][0], sizes[i][1], xs[j]);
				expect(name, fabsf(got - want) < 0.01f, "want=%.3f got=%.3f", want, got);
			}
}

static void test_mouse_x(void)
{
	static const int cases[][4] = {
		{1920, 1080, 700, 700}, {2560, 1440, 1000, 1000}, {1280, 1024, 50, 50},
		{3440, 1440, 1720, 1280}, {2560, 1080, 1280, 960}, {5120, 1440, 2560, 1280}, {3440, 1440, 100, -340},
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		uint32_t frame[16] = {0}, out[2] = {0};
		frame[8 - 2] = 0x7357;
		set_window(cases[i][0], cases[i][1]);
		int got = call_mouse(call_target(tg->mouse), cases[i][2], &frame[8], out);
		float st0;
		memcpy(&st0, &out[1], 4);
		char name[64];
		snprintf(name, sizeof name, "mouse_x_%dx%d_%d", cases[i][0], cases[i][1], cases[i][2]);
		expect(name, got == cases[i][3], "want=%d got=%d", cases[i][3], got);
		expect(strcat(name, "_replaced_code"), out[0] == 0x7357 && st0 == 0.0f, "eax=0x%x st0=%f", out[0], st0);
	}
}

static void test_sim(void)
{
	static const int sizes[][2] = {{1920, 1080}, {1024, 768}, {2560, 1440}, {3440, 1440}, {5120, 1440}};
	for (int s = 0; s < 2; s++)
		for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
			uint32_t camera[0x40] = {0};
			int w = sizes[i][0], h = sizes[i][1];
			camera[0x94 / 4] = w;
			camera[0x98 / 4] = h;
			float got = call_sim(call_target(tg->sim[s]), camera), want = w * 9 <= h * 16 ? 16.0f / 9 : (float)w / h;
			uint32_t bits;
			memcpy(&bits, &got, 4);
			char name[64];
			snprintf(name, sizeof name, "sim_aspect_site%d_%dx%d", s, w, h);
			if (w * 9 <= h * 16)
				expect(name, bits == 0x3fe38e39u, "want_bits=0x3fe38e39 got_bits=0x%08x", bits);
			else
				expect(name, fabsf(got - want) < 1e-5f, "want=%.6f got=%.6f", want, got);
		}
}

static int32_t seen[11];

__attribute__((thiscall)) static void capture(void *root, int32_t *vp)
{
	(void)root;
	memcpy(seen, vp, sizeof seen);
}

static void test_flash(void)
{
	static const int cases[][6] = {
		{1920, 1080, 1920, 1080, 1920, 0}, {2560, 1440, 2560, 1440, 2560, 0},
		{3440, 1440, 3440, 1440, 2560, 440}, {5120, 1440, 5120, 1440, 2560, 1280},
		{2560, 1080, 2560, 1080, 1920, 320}, {3440, 1440, 1280, 720, 1280, 1080},
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		static void *vtable[0x20];
		static void *root[1];
		int32_t view[0x20] = {0};
		uint32_t movie[0x20] = {0};
		vtable[0x50 / 4] = (void *)capture;
		root[0] = vtable;
		view[0] = (int32_t)root;
		view[0x2c / 4] = cases[i][0], view[0x30 / 4] = cases[i][1];
		view[0x3c / 4] = cases[i][2], view[0x40 / 4] = cases[i][3];
		view[0x34 / 4] = i == 5 ? 1080 : 0;
		movie[0x50 / 4] = (uint32_t)view;
		memset(seen, 0, sizeof seen);
		uint32_t kept = call_flash(call_target(tg->flash), movie);
		char name[64];
		snprintf(name, sizeof name, "flash_viewport_%dx%d_w%d", cases[i][0], cases[i][1], cases[i][2]);
		int ok = seen[0] == cases[i][0] && seen[1] == cases[i][1] && seen[4] == cases[i][4] && seen[2] == cases[i][5];
		expect(name, ok, "want=%d,%d got=%d,%d", cases[i][5], cases[i][4], seen[2], seen[4]);
		int restored = view[0x3c / 4] == cases[i][2] && view[0x34 / 4] == (i == 5 ? 1080 : 0);
		expect(strcat(name, "_restored"), restored && kept == (0x5eed5eedu ^ 0x0bb0bb0bu),
		       "width=%d left=%d saved_regs=%s", view[0x3c / 4], view[0x34 / 4], kept == (0x5eed5eedu ^ 0x0bb0bb0bu) ? "yes" : "no");
	}
}

static void test_fixed_bytes(void)
{
	uint8_t *p = (uint8_t *)tg->size_rule;
	expect("size_rule_height_only", p[0] == 0x66 && p[1] == 0x90, "bytes=%02x%02x", p[0], p[1]);
	uint16_t flags = *(uint16_t *)tg->dll_flags;
	expect("fixed_base", !(flags & 0x40) && (flags & 0x8100) == 0x8100, "dll_characteristics=0x%04x", flags);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		printf("[unit] refused: usage cq2_windows_test PATCHED_EXE\n");
		return 2;
	}
	map_pe(argv[1]);
	tg = find_target();
	test_stage_x();
	test_mouse_x();
	test_sim();
	test_flash();
	test_fixed_bytes();
	printf("[unit] target=%s checks=%d failures=%d\n", tg->name, checks, failures);
	return failures != 0;
}
