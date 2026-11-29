#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

__declspec(dllimport) int __cdecl SteamAPI_Init(void);
__declspec(dllimport) void *__cdecl SteamRemoteStorage(void);
__declspec(dllimport) void *__cdecl SteamUtils(void);

#define METHOD __attribute__((thiscall))
typedef int(METHOD *write_fn)(void *, const char *, const void *, int32_t);
typedef int32_t(METHOD *read_fn)(void *, const char *, void *, int32_t);
typedef int32_t(METHOD *size_fn)(void *, const char *);
typedef int32_t(METHOD *count_fn)(void *);
typedef uint32_t(METHOD *app_fn)(void *);
typedef void(METHOD *any_fn)(void *);

static void *METHOD elsewhere(void) { return NULL; }

static void **slot_of(void *iface, int n) { return &(*(void ***)iface)[n]; }

// points this program's own import of SteamRemoteStorage away from the probe
static void redirect_import(void)
{
	uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	for (IMAGE_IMPORT_DESCRIPTOR *d = (void *)(base + dir.VirtualAddress); d->Name; d++) {
		IMAGE_THUNK_DATA32 *names = (void *)(base + d->OriginalFirstThunk), *slots = (void *)(base + d->FirstThunk);
		for (; names->u1.AddressOfData; names++, slots++) {
			if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG32)
				continue;
			if (strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, "SteamRemoteStorage"))
				continue;
			DWORD old;
			VirtualProtect(&slots->u1.Function, 4, PAGE_READWRITE, &old);
			slots->u1.Function = (DWORD)(uintptr_t)elsewhere;
		}
	}
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "";
	if (!strcmp(mode, "iat"))
		redirect_import();
	if (!SteamAPI_Init())
		return printf("[host] init failed\n"), 1;
	if (!strcmp(mode, "slot")) {
		((any_fn)*slot_of(SteamUtils(), 40))(SteamUtils());
		return printf("[host] unknown slot returned\n"), 1;
	}
	void *st = SteamRemoteStorage();
	char back[16] = {0};
	int wrote = ((write_fn)*slot_of(st, 0))(st, "CQ_save_9", "hello", 5);
	int32_t got = ((read_fn)*slot_of(st, 1))(st, "CQ_save_9", back, sizeof back);
	int32_t size = ((size_fn)*slot_of(st, 8))(st, "CQ_save_9");
	int32_t count = ((count_fn)*slot_of(st, 11))(st);
	uint32_t app = ((app_fn)*slot_of(SteamUtils(), 9))(SteamUtils());
	printf("[host] wrote=%d got=%d back=%s size=%d count=%d app=%u\n", wrote, got, back, size, count, app);
	return !(wrote == 1 && got == 5 && !strcmp(back, "hello") && size == 5 && count == 1 && app == 115100);
}
