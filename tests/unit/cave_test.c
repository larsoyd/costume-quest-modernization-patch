#define _GNU_SOURCE
#include <elf.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define GFX_PTR 0x09192980u
#define SITE_FLASH 0x0853290cu
#define SITE_MOUSE 0x0853039fu
#define SITE_SIM 0x086e7ce1u
#define SITE_ENTITY 0x08b36ab8u

static int failures, checks;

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

static void map_exe(const char *path)
{
	int fd = open(path, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st)) {
		printf("[unit] refused: cannot open %s\n", path);
		exit(2);
	}
	uint8_t *file = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	Elf32_Ehdr *eh = (Elf32_Ehdr *)file;
	for (int i = 0; i < eh->e_phnum; i++) {
		Elf32_Phdr *ph = (Elf32_Phdr *)(file + eh->e_phoff + i * eh->e_phentsize);
		if (ph->p_type != PT_LOAD)
			continue;
		uint32_t start = ph->p_vaddr & ~0xfffu, end = (ph->p_vaddr + ph->p_memsz + 0xfff) & ~0xfffu;
		void *at = mmap((void *)start, end - start, PROT_READ | PROT_WRITE | PROT_EXEC,
				MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
		if (at != (void *)start) {
			printf("[unit] refused: cannot map segment at 0x%08x\n", start);
			exit(2);
		}
		memcpy((void *)ph->p_vaddr, file + ph->p_offset, ph->p_filesz);
	}
	munmap(file, st.st_size);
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

static uint32_t window[0x30];
static uint32_t gfx[0x40];

static void set_window(int w, int h)
{
	((uint16_t *)window)[0x10] = w;
	((uint16_t *)window)[0x11] = h;
	gfx[0xcc / 4] = (uint32_t)window;
	*(uint32_t *)GFX_PTR = (uint32_t)gfx;
}

static float stage_x(uint32_t fn, float x)
{
	float r;
	__asm__ volatile("flds %1\n\tcall *%2\n\tfstps %0" : "=m"(r) : "m"(x), "r"(fn) : "memory", "cc");
	return r;
}

static int mouse_x(uint32_t fn, int x)
{
	int out;
	__asm__ volatile("sub $0x40, %%esp\n\t"
			 "movl %2, 0x14(%%esp)\n\t"
			 "call *%1\n\t"
			 "add $0x40, %%esp"
			 : "=&d"(out) : "r"(fn), "r"(x) : "memory", "cc");
	return out;
}

static uint32_t sim_aspect(uint32_t fn, int w, int h)
{
	int32_t cam[0x40] = {0};
	uint32_t bits;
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

static void flash_viewport(uint32_t fn, int32_t *view)
{
	static void *vtable[0x20];
	static void *root[1];
	uint32_t owner[0x20] = {0};
	vtable[0x54 / 4] = (void *)capture;
	root[0] = vtable;
	view[0] = (int32_t)root;
	owner[0x44 / 4] = (uint32_t)view;
	__asm__ volatile("call *%0" : : "r"(fn), "b"(owner) : "eax", "ecx", "edx", "memory", "cc");
}

static float expected_stage(float x, int w, int h)
{
	if (w * 9 <= h * 16)
		return x * 1280;
	return ((x - 0.5f) * (9.0f * w / (16.0f * h)) + 0.5f) * 1280;
}

static void test_stage_x(uint32_t fn)
{
	static const int sizes[][2] = {{1920, 1080}, {2560, 1440}, {1024, 768}, {3440, 1440}, {2560, 1080}, {5120, 1440}};
	static const float xs[] = {0, 0.25f, 0.5f, 0.9f, 1};
	for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++)
		for (unsigned j = 0; j < sizeof xs / sizeof *xs; j++) {
			set_window(sizes[i][0], sizes[i][1]);
			float got = stage_x(fn, xs[j]), want = expected_stage(xs[j], sizes[i][0], sizes[i][1]);
			char name[64];
			snprintf(name, sizeof name, "stage_x_%dx%d_%.2f", sizes[i][0], sizes[i][1], xs[j]);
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
		expect(name, got == cases[i][3], "want=%d got=%d", cases[i][3], got);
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

int main(int argc, char **argv)
{
	if (argc != 2) {
		printf("[unit] refused: usage cave_test PATCHED_EXE\n");
		return 2;
	}
	map_exe(argv[1]);
	test_stage_x(call_target(SITE_ENTITY));
	test_mouse_x(call_target(SITE_MOUSE));
	test_sim_aspect(call_target(SITE_SIM));
	test_flash_viewport(call_target(SITE_FLASH));
	printf("[unit] checks=%d failures=%d\n", checks, failures);
	return failures != 0;
}
