#define COBJMACROS
#include <winsock2.h>
#include <windows.h>
#include <d3d9.h>
#include <xinput.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define API __declspec(dllexport) __cdecl
#define METHOD __attribute__((thiscall))

static HMODULE self_module;
static HANDLE log_handle = INVALID_HANDLE_VALUE;
static char saves[MAX_PATH];

static void plog(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n > (int)sizeof buf - 2)
		n = sizeof buf - 2;
	buf[n++] = '\n';
	if (log_handle == INVALID_HANDLE_VALUE) {
		char path[MAX_PATH];
		if (!GetEnvironmentVariableA("CQ_PROBE_LOG", path, sizeof path))
			return;
		log_handle = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
					 OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	}
	DWORD done;
	if (log_handle != INVALID_HANDLE_VALUE)
		WriteFile(log_handle, buf, n, &done, NULL);
	WriteFile(GetStdHandle(STD_ERROR_HANDLE), buf, n, &done, NULL);
}

static void __attribute__((noreturn)) refuse(const char *what)
{
	plog("refused: %s", what);
	TerminateProcess(GetCurrentProcess(), 3);
	for (;;)
		;
}

struct iface {
	void **vtable;
	const char *name;
};

// an unwritten slot stops the game, a callee pops its own arguments
static void METHOD unknown_slot(struct iface *self, int slot)
{
	char msg[96];
	snprintf(msg, sizeof msg, "unhandled steam slot iface=%s slot=%d", self->name, slot);
	refuse(msg);
}

#define SLOT(a, b) static void METHOD slot_##a##b(struct iface *self) { unknown_slot(self, a * 8 + b); }
#define SLOTS8(a) SLOT(a, 0) SLOT(a, 1) SLOT(a, 2) SLOT(a, 3) SLOT(a, 4) SLOT(a, 5) SLOT(a, 6) SLOT(a, 7)
SLOTS8(0) SLOTS8(1) SLOTS8(2) SLOTS8(3) SLOTS8(4) SLOTS8(5) SLOTS8(6) SLOTS8(7)
#define REF8(a) (void *)slot_##a##0, (void *)slot_##a##1, (void *)slot_##a##2, (void *)slot_##a##3, \
	(void *)slot_##a##4, (void *)slot_##a##5, (void *)slot_##a##6, (void *)slot_##a##7
static void *const unknown_slots[64] = {REF8(0), REF8(1), REF8(2), REF8(3), REF8(4), REF8(5), REF8(6), REF8(7)};

#define NSLOTS 64
#define IFACE(var, label) \
	static void *var##_vt[NSLOTS]; \
	static struct iface var = {var##_vt, label}

IFACE(storage, "remote_storage");
IFACE(apps, "apps");
IFACE(friends, "friends");
IFACE(user, "user");
IFACE(stats, "user_stats");
IFACE(utils, "utils");

static void fill_unknown(struct iface *i)
{
	for (int s = 0; s < NSLOTS; s++)
		if (!i->vtable[s])
			i->vtable[s] = unknown_slots[s];
}

static const char *save_path(const char *name)
{
	static char path[MAX_PATH * 2];
	if (strpbrk(name, "\\/:") || !name[0])
		refuse("save name with a path");
	snprintf(path, sizeof path, "%s\\%s", saves, name);
	return path;
}

static int file_size(const char *name)
{
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExA(save_path(name), GetFileExInfoStandard, &a))
		return -1;
	return (int)a.nFileSizeLow;
}

static int METHOD st_write(struct iface *s, const char *name, const void *data, int32_t size)
{
	(void)s;
	HANDLE f = CreateFileA(save_path(name), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	DWORD done = 0;
	int ok = f != INVALID_HANDLE_VALUE && WriteFile(f, data, size, &done, NULL) && done == (DWORD)size;
	if (f != INVALID_HANDLE_VALUE)
		CloseHandle(f);
	plog("[save] write name=%s size=%d ok=%d", name, size, ok);
	return ok;
}

static int32_t METHOD st_read(struct iface *s, const char *name, void *data, int32_t size)
{
	(void)s;
	HANDLE f = CreateFileA(save_path(name), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	DWORD got = 0;
	if (f != INVALID_HANDLE_VALUE) {
		ReadFile(f, data, size, &got, NULL);
		CloseHandle(f);
	}
	plog("[save] read name=%s size=%d got=%lu", name, size, got);
	return (int32_t)got;
}

static int METHOD st_name_only(struct iface *s, const char *name)
{
	(void)s;
	return file_size(name) >= 0;
}

static int METHOD st_delete(struct iface *s, const char *name)
{
	(void)s;
	int ok = DeleteFileA(save_path(name)) != 0;
	plog("[save] delete name=%s ok=%d", name, ok);
	return ok;
}

static int METHOD st_forget(struct iface *s, const char *name)
{
	(void)s, (void)name;
	return 1;
}

static int32_t METHOD st_size(struct iface *s, const char *name)
{
	(void)s;
	int n = file_size(name);
	return n < 0 ? 0 : n;
}

static int64_t METHOD st_time(struct iface *s, const char *name)
{
	(void)s;
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExA(save_path(name), GetFileExInfoStandard, &a))
		return 0;
	uint64_t t = (uint64_t)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
	return (int64_t)(t / 10000000 - 11644473600ull);
}

static int32_t METHOD st_count(struct iface *s)
{
	(void)s;
	WIN32_FIND_DATAA d;
	char pattern[MAX_PATH * 2];
	snprintf(pattern, sizeof pattern, "%s\\*", saves);
	HANDLE h = FindFirstFileA(pattern, &d);
	int n = 0;
	if (h == INVALID_HANDLE_VALUE)
		return 0;
	do
		n += !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
	while (FindNextFileA(h, &d));
	FindClose(h);
	return n;
}

static const char *METHOD st_name_at(struct iface *s, int index, int32_t *size)
{
	(void)s;
	static char name[MAX_PATH];
	WIN32_FIND_DATAA d;
	char pattern[MAX_PATH * 2];
	snprintf(pattern, sizeof pattern, "%s\\*", saves);
	HANDLE h = FindFirstFileA(pattern, &d);
	int n = 0;
	*size = 0;
	name[0] = 0;
	if (h == INVALID_HANDLE_VALUE)
		return name;
	do {
		if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		if (n++ == index) {
			snprintf(name, sizeof name, "%s", d.cFileName);
			*size = (int32_t)d.nFileSizeLow;
			break;
		}
	} while (FindNextFileA(h, &d));
	FindClose(h);
	return name;
}

static int METHOD st_quota(struct iface *s, int32_t *total, int32_t *avail)
{
	(void)s;
	*total = *avail = 100 << 20;
	return 1;
}

static int METHOD st_true(struct iface *s)
{
	(void)s;
	return 1;
}

#define A0
#define A1 , uint32_t a1
#define A2 A1, uint32_t a2
#define A3 A2, uint32_t a3
#define A4 A3, uint32_t a4
#define A5 A4, uint32_t a5
#define A6 A5, uint32_t a6
#define A7 A6, uint32_t a7
#define A9 A7, uint32_t a8, uint32_t a9

// each stub takes the exact argument words of its method
#define STUB(fn, n, type, val) \
	static type METHOD fn(struct iface *self A##n) \
	{ \
		static int seen; \
		if (!seen++) \
			plog("[steam] call iface=%s fn=%s", self->name, #fn); \
		return val; \
	}

STUB(seconds_app, 0, uint32_t, 0)
STUB(seconds_pc, 0, uint32_t, 0)
STUB(universe, 0, int, 1)
STUB(server_time, 0, uint32_t, (uint32_t)time(NULL))
STUB(ip_country, 0, const char *, "US")
STUB(image_size, 3, int, 0)
STUB(image_rgba, 3, int, 0)
STUB(cser_ip, 2, int, 0)
STUB(battery, 0, int, 255)
STUB(app_id, 0, uint32_t, 115100)
STUB(overlay_pos, 1, int, 0)
STUB(call_done, 3, int, 0)
STUB(call_failure, 2, int, 0)
STUB(call_result, 6, int, 0)
STUB(run_frame, 0, int, 0)
STUB(ipc_count, 0, uint32_t, 0)
STUB(warning_hook, 1, int, 0)
STUB(overlay_on, 0, int, 0)
STUB(overlay_present, 0, int, 0)
STUB(check_signature, 1, uint64_t, 0)
STUB(gamepad_text, 4, int, 0)
STUB(gamepad_text_len, 0, uint32_t, 0)
STUB(gamepad_text_get, 2, int, 0)
STUB(request_stats, 0, int, 1)
STUB(get_stat_a, 2, int, 0)
STUB(get_stat_b, 2, int, 0)
STUB(set_stat_a, 2, int, 1)
STUB(set_stat_b, 2, int, 1)
STUB(avg_rate, 4, int, 1)
STUB(get_achievement, 2, int, 0)
STUB(set_achievement, 1, int, 1)
STUB(clear_achievement, 1, int, 1)
STUB(achievement_time, 3, int, 0)
STUB(store_stats, 0, int, 1)
STUB(achievement_icon, 1, int, 0)
STUB(achievement_attr, 2, const char *, "")
STUB(achievement_progress, 3, int, 1)
STUB(request_user_stats, 2, uint64_t, 0)
STUB(user_stat_a, 4, int, 0)
STUB(user_stat_b, 4, int, 0)
STUB(user_achievement, 4, int, 0)
STUB(user_achievement_time, 5, int, 0)
STUB(reset_stats, 1, int, 1)
STUB(find_or_create_board, 3, uint64_t, 0)
STUB(find_board, 1, uint64_t, 0)
STUB(board_name, 2, const char *, "")
STUB(board_count, 2, int, 0)
STUB(board_sort, 2, int, 0)
STUB(board_display, 2, int, 0)
STUB(board_download, 5, uint64_t, 0)
STUB(board_download_users, 4, uint64_t, 0)
STUB(board_entry, 6, int, 0)
STUB(board_upload, 6, uint64_t, 0)
STUB(board_ugc, 4, uint64_t, 0)
STUB(current_players, 0, uint64_t, 0)
STUB(global_percent, 0, uint64_t, 0)
STUB(most_achieved, 4, int, -1)
STUB(next_most_achieved, 5, int, -1)
STUB(achieved_percent, 2, int, 0)
STUB(global_stats, 1, uint64_t, 0)
STUB(global_stat_a, 2, int, 0)
STUB(global_stat_b, 2, int, 0)
STUB(global_history_a, 3, int, 0)
STUB(global_history_b, 3, int, 0)
STUB(subscribed, 0, int, 1)
STUB(low_violence, 0, int, 0)
STUB(cybercafe, 0, int, 0)
STUB(vac_banned, 0, int, 0)
STUB(game_language, 0, const char *, "english")
STUB(languages, 0, const char *, "english")
STUB(subscribed_app, 1, int, 1)
STUB(dlc_installed, 1, int, 1)
STUB(purchase_time, 1, uint32_t, 0)
STUB(free_weekend, 0, int, 0)
STUB(dlc_count, 0, int, 0)
STUB(dlc_by_index, 5, int, 0)
STUB(install_dlc, 1, int, 0)
STUB(uninstall_dlc, 1, int, 0)
STUB(activation_code, 1, uint64_t, 0)
STUB(hsteam_user, 0, int, 1)
STUB(logged_on, 0, int, 1)
STUB(game_connection, 7, int, 0)
STUB(end_game_connection, 2, int, 0)
STUB(usage_event, 4, int, 0)
STUB(user_data_folder, 2, int, 0)
STUB(voice_start, 0, int, 0)
STUB(voice_stop, 0, int, 0)
STUB(voice_available, 3, int, 2)
STUB(voice_get, 9, int, 2)
STUB(voice_decompress, 6, int, 2)
STUB(voice_rate, 0, uint32_t, 11025)
STUB(auth_ticket, 3, uint32_t, 0)
STUB(auth_begin, 4, int, 1)
STUB(auth_end, 2, int, 0)
STUB(auth_cancel, 1, int, 0)
STUB(has_license, 3, int, 0)
STUB(behind_nat, 0, int, 0)
STUB(advertise, 4, int, 0)
STUB(app_ticket_request, 2, uint64_t, 0)
STUB(app_ticket, 3, int, 0)
STUB(persona_name, 0, const char *, "Player")
STUB(set_persona, 1, int, 0)
STUB(persona_state, 0, int, 1)
STUB(friend_count, 1, int, 0)
STUB(friend_relation, 2, int, 0)
STUB(friend_state, 2, int, 0)
STUB(friend_name, 2, const char *, "")
STUB(friend_game, 3, int, 0)
STUB(friend_name_history, 3, const char *, "")
STUB(has_friend, 3, int, 0)
STUB(clan_count, 0, int, 0)
STUB(clan_name, 2, const char *, "")
STUB(clan_tag, 2, const char *, "")
STUB(source_count, 2, int, 0)
STUB(in_source, 4, int, 0)
STUB(voice_speaking, 3, int, 0)
STUB(overlay, 1, int, 0)
STUB(overlay_user, 3, int, 0)
STUB(overlay_web, 1, int, 0)
STUB(overlay_store, 1, int, 0)
STUB(played_with, 2, int, 0)
STUB(overlay_invite, 2, int, 0)
STUB(avatar_small, 2, int, 0)
STUB(avatar_medium, 2, int, 0)
STUB(avatar_large, 2, int, 0)
STUB(user_info, 3, int, 0)
STUB(clan_officers, 2, uint64_t, 0)
STUB(clan_officer_count, 2, int, 0)
STUB(restrictions, 0, int, 0)
STUB(rich_presence_set, 2, int, 1)
STUB(rich_presence_clear, 0, int, 0)
STUB(rich_presence, 3, const char *, "")
STUB(rich_key_count, 2, int, 0)
STUB(rich_key, 3, const char *, "")
STUB(invite, 3, int, 0)
STUB(coplay_count, 0, int, 0)
STUB(coplay_time, 2, int, 0)
STUB(coplay_game, 2, uint32_t, 0)
STUB(st_share, 1, uint64_t, 0)
STUB(st_sync_set, 2, int, 1)
STUB(st_sync_get, 1, int, 0)
STUB(st_cloud_set, 1, int, 0)
STUB(st_ugc_download, 2, uint64_t, 0)
STUB(st_ugc_details, 6, int, 0)
STUB(st_ugc_read, 4, int, 0)
STUB(st_ugc_count, 0, int, 0)
STUB(st_ugc_handle, 1, uint64_t, 0)

static void *METHOD steam_id(struct iface *self, uint32_t *out)
{
	(void)self;
	out[0] = 1, out[1] = 0x01100001;
	return out;
}

static void setup_stubs(void)
{
	utils_vt[0] = (void *)seconds_app;
	utils_vt[1] = (void *)seconds_pc;
	utils_vt[2] = (void *)universe;
	utils_vt[3] = (void *)server_time;
	utils_vt[4] = (void *)ip_country;
	utils_vt[5] = (void *)image_size;
	utils_vt[6] = (void *)image_rgba;
	utils_vt[7] = (void *)cser_ip;
	utils_vt[8] = (void *)battery;
	utils_vt[9] = (void *)app_id;
	utils_vt[10] = (void *)overlay_pos;
	utils_vt[11] = (void *)call_done;
	utils_vt[12] = (void *)call_failure;
	utils_vt[13] = (void *)call_result;
	utils_vt[14] = (void *)run_frame;
	utils_vt[15] = (void *)ipc_count;
	utils_vt[16] = (void *)warning_hook;
	utils_vt[17] = (void *)overlay_on;
	utils_vt[18] = (void *)overlay_present;
	utils_vt[19] = (void *)check_signature;
	utils_vt[20] = (void *)gamepad_text;
	utils_vt[21] = (void *)gamepad_text_len;
	utils_vt[22] = (void *)gamepad_text_get;
	stats_vt[0] = (void *)request_stats;
	stats_vt[1] = (void *)get_stat_a;
	stats_vt[2] = (void *)get_stat_b;
	stats_vt[3] = (void *)set_stat_a;
	stats_vt[4] = (void *)set_stat_b;
	stats_vt[5] = (void *)avg_rate;
	stats_vt[6] = (void *)get_achievement;
	stats_vt[7] = (void *)set_achievement;
	stats_vt[8] = (void *)clear_achievement;
	stats_vt[9] = (void *)achievement_time;
	stats_vt[10] = (void *)store_stats;
	stats_vt[11] = (void *)achievement_icon;
	stats_vt[12] = (void *)achievement_attr;
	stats_vt[13] = (void *)achievement_progress;
	stats_vt[14] = (void *)request_user_stats;
	stats_vt[15] = (void *)user_stat_a;
	stats_vt[16] = (void *)user_stat_b;
	stats_vt[17] = (void *)user_achievement;
	stats_vt[18] = (void *)user_achievement_time;
	stats_vt[19] = (void *)reset_stats;
	stats_vt[20] = (void *)find_or_create_board;
	stats_vt[21] = (void *)find_board;
	stats_vt[22] = (void *)board_name;
	stats_vt[23] = (void *)board_count;
	stats_vt[24] = (void *)board_sort;
	stats_vt[25] = (void *)board_display;
	stats_vt[26] = (void *)board_download;
	stats_vt[27] = (void *)board_download_users;
	stats_vt[28] = (void *)board_entry;
	stats_vt[29] = (void *)board_upload;
	stats_vt[30] = (void *)board_ugc;
	stats_vt[31] = (void *)current_players;
	stats_vt[32] = (void *)global_percent;
	stats_vt[33] = (void *)most_achieved;
	stats_vt[34] = (void *)next_most_achieved;
	stats_vt[35] = (void *)achieved_percent;
	stats_vt[36] = (void *)global_stats;
	stats_vt[37] = (void *)global_stat_a;
	stats_vt[38] = (void *)global_stat_b;
	stats_vt[39] = (void *)global_history_a;
	stats_vt[40] = (void *)global_history_b;
	apps_vt[0] = (void *)subscribed;
	apps_vt[1] = (void *)low_violence;
	apps_vt[2] = (void *)cybercafe;
	apps_vt[3] = (void *)vac_banned;
	apps_vt[4] = (void *)game_language;
	apps_vt[5] = (void *)languages;
	apps_vt[6] = (void *)subscribed_app;
	apps_vt[7] = (void *)dlc_installed;
	apps_vt[8] = (void *)purchase_time;
	apps_vt[9] = (void *)free_weekend;
	apps_vt[10] = (void *)dlc_count;
	apps_vt[11] = (void *)dlc_by_index;
	apps_vt[12] = (void *)install_dlc;
	apps_vt[13] = (void *)uninstall_dlc;
	apps_vt[14] = (void *)activation_code;
	user_vt[0] = (void *)hsteam_user;
	user_vt[1] = (void *)logged_on;
	user_vt[3] = (void *)game_connection;
	user_vt[4] = (void *)end_game_connection;
	user_vt[5] = (void *)usage_event;
	user_vt[6] = (void *)user_data_folder;
	user_vt[7] = (void *)voice_start;
	user_vt[8] = (void *)voice_stop;
	user_vt[9] = (void *)voice_available;
	user_vt[10] = (void *)voice_get;
	user_vt[11] = (void *)voice_decompress;
	user_vt[12] = (void *)voice_rate;
	user_vt[13] = (void *)auth_ticket;
	user_vt[14] = (void *)auth_begin;
	user_vt[15] = (void *)auth_end;
	user_vt[16] = (void *)auth_cancel;
	user_vt[17] = (void *)has_license;
	user_vt[18] = (void *)behind_nat;
	user_vt[19] = (void *)advertise;
	user_vt[20] = (void *)app_ticket_request;
	user_vt[21] = (void *)app_ticket;
	friends_vt[0] = (void *)persona_name;
	friends_vt[1] = (void *)set_persona;
	friends_vt[2] = (void *)persona_state;
	friends_vt[3] = (void *)friend_count;
	friends_vt[4] = (void *)friend_relation;
	friends_vt[5] = (void *)friend_state;
	friends_vt[6] = (void *)friend_name;
	friends_vt[7] = (void *)friend_game;
	friends_vt[8] = (void *)friend_name_history;
	friends_vt[9] = (void *)has_friend;
	friends_vt[10] = (void *)clan_count;
	friends_vt[11] = (void *)clan_name;
	friends_vt[12] = (void *)clan_tag;
	friends_vt[13] = (void *)source_count;
	friends_vt[14] = (void *)in_source;
	friends_vt[15] = (void *)voice_speaking;
	friends_vt[16] = (void *)overlay;
	friends_vt[17] = (void *)overlay_user;
	friends_vt[18] = (void *)overlay_web;
	friends_vt[19] = (void *)overlay_store;
	friends_vt[20] = (void *)played_with;
	friends_vt[21] = (void *)overlay_invite;
	friends_vt[22] = (void *)avatar_small;
	friends_vt[23] = (void *)avatar_medium;
	friends_vt[24] = (void *)avatar_large;
	friends_vt[25] = (void *)user_info;
	friends_vt[26] = (void *)clan_officers;
	friends_vt[27] = (void *)clan_officer_count;
	friends_vt[28] = (void *)restrictions;
	friends_vt[29] = (void *)rich_presence_set;
	friends_vt[30] = (void *)rich_presence_clear;
	friends_vt[31] = (void *)rich_presence;
	friends_vt[32] = (void *)rich_key_count;
	friends_vt[33] = (void *)rich_key;
	friends_vt[34] = (void *)invite;
	friends_vt[35] = (void *)coplay_count;
	friends_vt[36] = (void *)coplay_time;
	friends_vt[37] = (void *)coplay_game;
	storage_vt[4] = (void *)st_share;
	storage_vt[5] = (void *)st_sync_set;
	storage_vt[10] = (void *)st_sync_get;
	storage_vt[16] = (void *)st_cloud_set;
	storage_vt[17] = (void *)st_ugc_download;
	storage_vt[18] = (void *)st_ugc_details;
	storage_vt[19] = (void *)st_ugc_read;
	storage_vt[20] = (void *)st_ugc_count;
	storage_vt[21] = (void *)st_ugc_handle;
	user_vt[2] = (void *)steam_id;
}

static void setup_storage(void)
{
	void **v = storage.vtable;
	v[0] = (void *)st_write, v[1] = (void *)st_read, v[2] = (void *)st_forget, v[3] = (void *)st_delete;
	v[6] = (void *)st_name_only, v[7] = (void *)st_name_only, v[8] = (void *)st_size, v[9] = (void *)st_time;
	v[11] = (void *)st_count, v[12] = (void *)st_name_at, v[13] = (void *)st_quota;
	v[14] = (void *)st_true, v[15] = (void *)st_true;
}

// saves must go through this module, checked on the import table
static void check_storage_import(void)
{
	uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	int found = 0;
	for (IMAGE_IMPORT_DESCRIPTOR *d = (void *)(base + dir.VirtualAddress); d->Name; d++) {
		if (_stricmp((char *)base + d->Name, "steam_api.dll"))
			continue;
		IMAGE_THUNK_DATA32 *names = (void *)(base + d->OriginalFirstThunk), *slots = (void *)(base + d->FirstThunk);
		for (; names->u1.AddressOfData; names++, slots++) {
			if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG32)
				continue;
			char *fn = (char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name;
			if (strcmp(fn, "SteamRemoteStorage"))
				continue;
			HMODULE owner = NULL;
			GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					   (char *)slots->u1.Function, &owner);
			if (owner != self_module)
				refuse("SteamRemoteStorage import does not resolve to the probe");
			found = 1;
		}
	}
	if (!found)
		refuse("no SteamRemoteStorage import in the game");
}


#define AT(base, off, type) (*(type *)((char *)(base) + (off)))
#define SIM_ROOT 0x00a8fcc4
#define SCENE_ROOT 0x00a8f91c
#define CAMERA_ROOT 0x00a8fd00
#define CAMERA_CLASS 0x00a97098
#define CUTSCENES 0x00a8fd08
#define PLAYER_CAMERA_FN 0x005a1f10
#define COMPONENT_FN 0x00585170
#define CUTSCENE_FN 0x005ae400
#define APP_ROOT 0x00a8fcb0
#define LUA_LOADSTRING 0x00756920
#define LUA_PCALL 0x00755ba0
#define LUA_TOLSTRING 0x00755250
#define LUA_SETTOP 0x00754e90
#define PLAYER_POS 0x854

static long frames;
static double t0, last, last_dt_ms;
static LARGE_INTEGER qpf;

static double now(void)
{
	LARGE_INTEGER c;
	QueryPerformanceCounter(&c);
	return (double)c.QuadPart / qpf.QuadPart;
}

static void *world_at(unsigned idx)
{
	void *sim = *(void **)SIM_ROOT;
	if (!sim || idx >= AT(sim, 0x8, unsigned) >> 6)
		return NULL;
	void **list = AT(sim, 0x10, void **);
	return list ? list[idx] : NULL;
}

static void *player_camera(void)
{
	void *ent, *cam;
	if (!*(void **)CAMERA_ROOT || !*(void **)CAMERA_CLASS)
		return NULL;
	__asm__ volatile("call *%1" : "=a"(ent) : "r"(PLAYER_CAMERA_FN) : "ecx", "edx", "memory", "cc");
	if (!ent)
		return NULL;
	__asm__ volatile("call *%2" : "=a"(cam) : "a"(ent), "r"(COMPONENT_FN), "D"(*(void **)CAMERA_CLASS)
			 : "ecx", "edx", "memory", "cc");
	return cam;
}

static int cutscene_playing(void)
{
	void *m = *(void **)CUTSCENES;
	unsigned r;
	if (!m)
		return 0;
	__asm__ volatile("call *%1" : "=a"(r) : "r"(CUTSCENE_FN), "a"(m) : "ecx", "edx", "memory", "cc");
	return r & 0xff;
}

static void sim_state(void)
{
	void *w = world_at(0), *sg = *(void **)SCENE_ROOT;
	if (!w || !sg)
		return;
	float *pos = &AT(sg, PLAYER_POS, float);
	plog("[sim] n=%ld tick=%u time=%.4f period=%.5f x=%.3f y=%.3f z=%.3f", frames, AT(w, 0xa2c, unsigned),
	     AT(w, 0xa30, double), AT(w, 0xa40, float), pos[0], pos[1], pos[2]);
	if (frames % 60)
		return;
	void *cam = player_camera();
	if (!cam)
		return;
	float *m = &AT(cam, 0xb0, float), *s = &AT(cam, 0x130, float), *si = &AT(cam, 0x170, float);
	if (m[15] != 0.0f)
		return;
	plog("[camera] n=%ld w=%d h=%d fov=%.4f m00=%.5f m11=%.5f sim_m00=%.5f sim_m11=%.5f sim_inv_m00=%.5f", frames,
	     AT(cam, 0x84, int), AT(cam, 0x88, int), AT(cam, 0x80, float), m[0], m[5], s[0], s[5], si[0]);
}

typedef int(__cdecl *lua_loadstring_fn)(void *, const char *);
typedef int(__cdecl *lua_pcall_fn)(void *, int, int, int);
typedef const char *(__cdecl *lua_tolstring_fn)(void *, int, size_t *);
typedef void(__cdecl *lua_settop_fn)(void *, int);

static int lua_exec(const char *code, char *res, size_t res_sz)
{
	void *app = *(void **)APP_ROOT, *L = app ? AT(app, 0x48, void *) : NULL;
	if (!L)
		return snprintf(res, res_sz, "no lua state"), -1;
	int rc = ((lua_loadstring_fn)LUA_LOADSTRING)(L, code);
	if (!rc)
		rc = ((lua_pcall_fn)LUA_PCALL)(L, 0, 1, 0);
	const char *str = ((lua_tolstring_fn)LUA_TOLSTRING)(L, -1, NULL);
	snprintf(res, res_sz, "%s", str ? str : "");
	((lua_settop_fn)LUA_SETTOP)(L, -2);
	plog("[lua] frame=%ld rc=%d res=\"%s\" code=\"%s\"", frames, rc, res, code);
	return rc;
}

static IDirect3DDevice9 *device;
static int dump_window(const char *path, int *out_w, int *out_h)
{
	IDirect3DSurface9 *bb = NULL, *sys = NULL;
	D3DSURFACE_DESC d;
	D3DLOCKED_RECT lr;
	int ok = 0;
	if (FAILED(IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)))
		return 0;
	IDirect3DSurface9_GetDesc(bb, &d);
	if (SUCCEEDED(IDirect3DDevice9_CreateOffscreenPlainSurface(device, d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, NULL)) &&
	    SUCCEEDED(IDirect3DDevice9_GetRenderTargetData(device, bb, sys)) &&
	    SUCCEEDED(IDirect3DSurface9_LockRect(sys, &lr, NULL, D3DLOCK_READONLY))) {
		FILE *f = fopen(path, "wb");
		if (f) {
			fprintf(f, "P6\n%u %u\n255\n", d.Width, d.Height);
			unsigned char *row = malloc(d.Width * 3);
			for (unsigned y = 0; y < d.Height; y++) {
				unsigned char *src = (unsigned char *)lr.pBits + y * lr.Pitch;
				for (unsigned x = 0; x < d.Width; x++)
					row[x * 3] = src[x * 4 + 2], row[x * 3 + 1] = src[x * 4 + 1], row[x * 3 + 2] = src[x * 4];
				fwrite(row, 3, d.Width, f);
			}
			free(row);
			ok = fclose(f) == 0;
		}
		IDirect3DSurface9_UnlockRect(sys);
	}
	if (out_w)
		*out_w = d.Width, *out_h = d.Height;
	if (sys)
		IDirect3DSurface9_Release(sys);
	IDirect3DSurface9_Release(bb);
	plog("[dump] frame=%ld w=%u h=%u fmt=%d ok=%d path=%s", frames, d.Width, d.Height, d.Format, ok, path);
	return ok;
}

static int copy_saves(const char *to)
{
	char pat[MAX_PATH], from[MAX_PATH], dst[MAX_PATH];
	WIN32_FIND_DATAA fd;
	int files = 0;
	snprintf(pat, sizeof pat, "%s\\*", saves);
	HANDLE h = FindFirstFileA(pat, &fd);
	if (h == INVALID_HANDLE_VALUE)
		return 0;
	do {
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		snprintf(from, sizeof from, "%s\\%s", saves, fd.cFileName);
		snprintf(dst, sizeof dst, "%s\\%s", to, fd.cFileName);
		files += CopyFileA(from, dst, FALSE) != 0;
	} while (FindNextFileA(h, &fd));
	FindClose(h);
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
	char dir[MAX_PATH], path[MAX_PATH], info[512], line[1024];
	void *w = world_at(0), *sg = *(void **)SCENE_ROOT;
	DWORD n = GetEnvironmentVariableA("CQ_PROBE_MARKS", dir, sizeof dir);
	if (!n || n >= sizeof dir || !w || !sg)
		return plog("[mark] refused: dir=%s world=%p", n ? dir : "unset", w);
	float *pos = &AT(sg, PLAYER_POS, float);
	lua_exec(where_lua, info, sizeof info);
	snprintf(path, sizeof path, "%s\\mark-%d", dir, ++count);
	CreateDirectoryA(path, NULL);
	snprintf(path, sizeof path, "%s\\mark-%d\\saves", dir, count);
	CreateDirectoryA(path, NULL);
	int files = copy_saves(path);
	snprintf(path, sizeof path, "%s\\mark-%d\\where", dir, count);
	FILE *f = fopen(path, "w");
	if (f) {
		fprintf(f, "%.3f %.3f %.3f\n", pos[0], pos[1], pos[2]);
		fclose(f);
	}
	snprintf(line, sizeof line, "[mark] id=%d frame=%ld time=%.2f rate=%.0f x=%.3f y=%.3f z=%.3f saves=%d %s", count,
		 frames, AT(w, 0xa30, double), 1 / AT(w, 0xa40, float), pos[0], pos[1], pos[2], files, info);
	plog("%s", line);
	snprintf(path, sizeof path, "%s\\marks.txt", dir);
	if ((f = fopen(path, "a"))) {
		fprintf(f, "%s\n", line);
		fclose(f);
	}
	snprintf(path, sizeof path, "%s\\mark-%d\\frame.ppm", dir, count);
	dump_window(path, NULL, NULL);
}

// F10 puts the player back at the mark this session started from
static void go_to_mark(void)
{
	char at[128], code[256], res[256];
	float x, y, z;
	DWORD n = GetEnvironmentVariableA("CQ_PROBE_GOTO", at, sizeof at);
	if (!n || n >= sizeof at || sscanf(at, "%f %f %f", &x, &y, &z) != 3)
		return plog("[mark] refused: goto=%s", n ? at : "unset");
	snprintf(code, sizeof code, "game.TeleportPlayer(game.GetLocalPlayer(), nil, %.3f, %.3f, %.3f)", x, y, z);
	lua_exec(code, res, sizeof res);
}

static HWND game_window(void);

static void poll_mark_keys(void)
{
	static int held[2];
	static const int keys[2] = {VK_F9, VK_F10};
	for (int i = 0; i < 2; i++) {
		int down = (GetAsyncKeyState(keys[i]) & 0x8000) && GetForegroundWindow() == game_window();
		if (down && !held[i])
			i ? go_to_mark() : mark();
		held[i] = down;
	}
}

static XINPUT_STATE vpad;
static int vpad_enabled, vpad_attached;
static DWORD (WINAPI *real_xinput_state)(DWORD, XINPUT_STATE *);
static DWORD (WINAPI *real_xinput_caps)(DWORD, DWORD, XINPUT_CAPABILITIES *);

static DWORD WINAPI hook_xinput_state(DWORD idx, XINPUT_STATE *st)
{
	if (!vpad_enabled)
		return real_xinput_state(idx, st);
	if (idx != 0 || !vpad_attached)
		return ERROR_DEVICE_NOT_CONNECTED;
	*st = vpad;
	return ERROR_SUCCESS;
}

static DWORD WINAPI hook_xinput_caps(DWORD idx, DWORD flags, XINPUT_CAPABILITIES *caps)
{
	if (!vpad_enabled)
		return real_xinput_caps(idx, flags, caps);
	if (idx != 0 || !vpad_attached)
		return ERROR_DEVICE_NOT_CONNECTED;
	memset(caps, 0, sizeof *caps);
	caps->Type = XINPUT_DEVTYPE_GAMEPAD;
	caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
	return ERROR_SUCCESS;
}

static const WORD pad_bits[15] = {XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_BACK, 0,
	XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_LEFT_SHOULDER,
	XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT,
	XINPUT_GAMEPAD_DPAD_RIGHT};

static void pad_button(int btn, int down)
{
	if (btn < 0 || btn >= 15)
		return;
	vpad.Gamepad.wButtons = down ? vpad.Gamepad.wButtons | pad_bits[btn] : vpad.Gamepad.wButtons & ~pad_bits[btn];
	vpad.dwPacketNumber++;
}

static void pad_axis(int axis, int val)
{
	SHORT v = val > 32767 ? 32767 : val < -32768 ? -32768 : val;
	SHORT up = v == -32768 ? 32767 : -v;
	switch (axis) {
	case 0: vpad.Gamepad.sThumbLX = v; break;
	case 1: vpad.Gamepad.sThumbLY = up; break;
	case 2: vpad.Gamepad.sThumbRX = v; break;
	case 3: vpad.Gamepad.sThumbRY = up; break;
	case 4: vpad.Gamepad.bLeftTrigger = v > 0 ? v >> 7 : 0; break;
	case 5: vpad.Gamepad.bRightTrigger = v > 0 ? v >> 7 : 0; break;
	}
	vpad.dwPacketNumber++;
}

static HWND game_window(void)
{
	return device ? ({
		D3DDEVICE_CREATION_PARAMETERS cp;
		IDirect3DDevice9_GetCreationParameters(device, &cp);
		cp.hFocusWindow;
	}) : NULL;
}

static void send_key(int sym, int down)
{
	static const int arrows[4] = {VK_RIGHT, VK_LEFT, VK_DOWN, VK_UP};
	int vk = sym >= 'a' && sym <= 'z' ? sym - 32 : sym >= 0x4000004f && sym <= 0x40000052 ? arrows[sym - 0x4000004f] : sym;
	INPUT in = {.type = INPUT_KEYBOARD};
	in.ki.wVk = vk;
	in.ki.wScan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
	in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
	SendInput(1, &in, sizeof in);
}

static void send_mouse_move(int x, int y)
{
	POINT p = {x, y};
	HWND w = game_window();
	if (w)
		ClientToScreen(w, &p);
	INPUT in = {.type = INPUT_MOUSE};
	in.mi.dx = MulDiv(p.x, 65535, GetSystemMetrics(SM_CXSCREEN) - 1);
	in.mi.dy = MulDiv(p.y, 65535, GetSystemMetrics(SM_CYSCREEN) - 1);
	in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
	SendInput(1, &in, sizeof in);
}

static void send_mouse_btn(int btn, int down)
{
	static const DWORD flags[2][3] = {{MOUSEEVENTF_LEFTUP, MOUSEEVENTF_MIDDLEUP, MOUSEEVENTF_RIGHTUP},
					  {MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_MIDDLEDOWN, MOUSEEVENTF_RIGHTDOWN}};
	if (btn < 1 || btn > 3)
		return;
	INPUT in = {.type = INPUT_MOUSE};
	in.mi.dwFlags = flags[!!down][btn - 1];
	SendInput(1, &in, sizeof in);
}

// one command at a time, the frame hook runs what the socket thread hands over
static CRITICAL_SECTION rpc_mu;
static HANDLE rpc_done;
static char rpc_line[2304], rpc_reply_buf[2048];
static volatile LONG rpc_pending;
static long wait_until = -1;

// the game reads the assigned pad, or the fallback one while none is assigned
static int vg_status(char *buf, size_t sz)
{
	uint8_t *mgr = (uint8_t *)0x00a96288, *vg = mgr + 0xc;
	int idx = AT(mgr, 0x514, int);
	if (idx != -1 && AT(mgr, 8, uint8_t *))
		vg = AT(mgr, 8, uint8_t *) + idx * 0x2ec + 0x30;
	unsigned vp = 0, vd = 0;
	for (int i = 0; i < 4; i++)
		vp |= (vg[0xa2 + i] ? 1u : 0) << i, vd |= (vg[0xf8 + i] ? 1u : 0) << i;
	return snprintf(buf, sz, " vg_p=%u vg_d=%u", vp, vd);
}

static int pad_status(char *buf, size_t sz)
{
	void *pim = *(void **)0x00a9e2b4;
	if (!pim)
		return snprintf(buf, sz, " pads=0");
	int pads = AT(pim, 0x1c, int), off = snprintf(buf, sz, " pads=%d", pads);
	for (int i = 0; i < pads && i < 4; i++) {
		void *dev, *mgr = pim;
		int user = -1, on = 0;
		__asm__ volatile("pushl %2\n\tpushl $2\n\tcall *%3" : "=a"(dev), "+d"(mgr) : "r"(i), "r"(0x00529d30) : "ecx", "memory", "cc");
		if (dev) {
			void *fn = (*(void ***)dev)[7], *self = dev;
			__asm__ volatile("call *%2" : "=a"(user), "+c"(self) : "r"(fn) : "edx", "memory", "cc");
			int who = user;
			mgr = pim;
			__asm__ volatile("call *%3" : "=a"(on), "+d"(mgr), "+D"(who) : "r"(0x0052ca60) : "ecx", "memory", "cc");
		}
		off += snprintf(buf + off, sz - off, " pad%d_idx=%d pad%d_on=%u", i, user, i, on & 0xff);
	}
	return off;
}

static void rpc_status(char *buf, size_t sz)
{
	int off = snprintf(buf, sz, "ok frame=%ld t=%.4f dt_ms=%.3f", frames, now() - t0, last_dt_ms);
	for (unsigned i = 0; i < 4; i++) {
		void *w = world_at(i);
		if (w)
			off += snprintf(buf + off, sz - off, " w%u_tick=%u w%u_time=%.4f w%u_period=%.6f", i,
					AT(w, 0xa2c, unsigned), i, AT(w, 0xa30, double), i, AT(w, 0xa40, float));
	}
	void *sg = *(void **)SCENE_ROOT, *w0 = world_at(0);
	int in_world = 0;
	if (sg && w0) {
		float *pos = &AT(sg, PLAYER_POS, float);
		off += snprintf(buf + off, sz - off, " x=%.3f y=%.3f z=%.3f", pos[0], pos[1], pos[2]);
		in_world = AT(w0, 0xa2c, unsigned) > 5 && (pos[0] != 0.0f || pos[1] != 0.0f || pos[2] != 0.0f);
	}
	off += snprintf(buf + off, sz - off, " b_state=%d b_mg=%d b_timer=%.3f b_dur=%.3f b_ok=%u b_fail=%u",
			*(int *)0x00a8f8c0, *(int *)0x00a269d4, *(float *)0x00a8f8c4, *(float *)0x00a8f8c8,
			*(uint8_t *)0x00a8f8d0, *(uint8_t *)0x00a8f8d1);
	void *sm = *(void **)0x00a8fc98, *sess = NULL, *rules = NULL;
	if (sm)
		__asm__ volatile("call *%1" : "=a"(sess) : "r"(0x0054f650), "0"(sm) : "ecx", "edx", "memory", "cc");
	rules = sess ? AT(sess, 0x14, void *) : NULL;
	int paused = rules && (AT(rules, 0x154, void *) || AT(rules, 0x158, void *));
	off += snprintf(buf + off, sz - off, " paused=%d", paused);
	off += vg_status(buf + off, sz - off);
	off += pad_status(buf + off, sz - off);
	snprintf(buf + off, sz - off, " in_world=%d cutscene=%d vpad=%d\n", in_world, cutscene_playing(), vpad_attached);
}

static int rpc_run(const char *line, char *reply, size_t sz)
{
	int a = 0, b = 0, c = 0;
	reply[0] = 0;
	if (!strcmp(line, "ping"))
		snprintf(reply, sz, "ok pong frame=%ld\n", frames);
	else if (!strcmp(line, "status"))
		rpc_status(reply, sz);
	else if (sscanf(line, "wait_frames %d", &a) == 1) {
		if (a > 0) {
			wait_until = frames + a;
			return 0;
		}
		snprintf(reply, sz, "ok frame=%ld\n", frames);
	} else if (!strncmp(line, "dump ", 5)) {
		int w = 0, h = 0, ok = dump_window(line + 5, &w, &h);
		snprintf(reply, sz, "%s frame=%ld w=%d h=%d\n", ok ? "ok" : "err", frames, w, h);
	} else if (!strncmp(line, "lua ", 4)) {
		char res[1024];
		int rc = lua_exec(line + 4, res, sizeof res);
		for (char *p = res; *p; p++)
			if (*p == '\n' || *p == '\r')
				*p = ' ';
		snprintf(reply, sz, "%s rc=%d res=%.1000s\n", rc == 0 ? "ok" : "err", rc, res);
	} else if (sscanf(line, "key %d %d %d", &a, &b, &c) == 3) {
		send_key(b, c);
		snprintf(reply, sz, "ok\n");
	} else if (sscanf(line, "mouse_move %d %d", &a, &b) == 2) {
		send_mouse_move(a, b);
		snprintf(reply, sz, "ok\n");
	} else if (sscanf(line, "mouse_btn %d %d", &a, &b) == 2) {
		send_mouse_btn(a, b);
		snprintf(reply, sz, "ok\n");
	} else if (sscanf(line, "pad_attach %d", &a) == 1) {
		vpad_attached = a != 0;
		snprintf(reply, sz, "ok inst=0 attached=%d\n", vpad_attached);
	} else if (sscanf(line, "pad_btn %d %d", &a, &b) == 2) {
		pad_button(a, b);
		snprintf(reply, sz, "ok\n");
	} else if (sscanf(line, "pad_axis %d %d", &a, &b) == 2) {
		pad_axis(a, b);
		snprintf(reply, sz, "ok\n");
	} else if (!strcmp(line, "quit")) {
		HWND w = game_window();
		if (w)
			PostMessageA(w, WM_CLOSE, 0, 0);
		snprintf(reply, sz, "ok\n");
	} else
		snprintf(reply, sz, "err unknown\n");
	return 1;
}

// grabs need the frame before it is presented, everything else runs between frames
// in the main loop where game scripts may load, like the linux event pump
static void rpc_frame(int in_present)
{
	static int busy;
	// a command can make the game run its callbacks again before it returns
	if (!rpc_pending || busy)
		return;
	busy = 1;
	EnterCriticalSection(&rpc_mu);
	int done = 1, grab = !strncmp(rpc_line, "dump ", 5);
	if (wait_until < 0 && grab != in_present)
		done = 0;
	else if (wait_until >= 0) {
		done = frames >= wait_until;
		if (done) {
			snprintf(rpc_reply_buf, sizeof rpc_reply_buf, "ok frame=%ld\n", frames);
			wait_until = -1;
		}
	} else
		done = rpc_run(rpc_line, rpc_reply_buf, sizeof rpc_reply_buf);
	if (done) {
		rpc_pending = 0;
		SetEvent(rpc_done);
	}
	LeaveCriticalSection(&rpc_mu);
	busy = 0;
}

static DWORD WINAPI rpc_thread(void *arg)
{
	(void)arg;
	char path[MAX_PATH];
	if (!GetEnvironmentVariableA("CQ_PROBE_PORT_FILE", path, sizeof path))
		return 0;
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	struct sockaddr_in sa = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	int len = sizeof sa;
	if (ls == INVALID_SOCKET || bind(ls, (struct sockaddr *)&sa, sizeof sa) || listen(ls, 1) ||
	    getsockname(ls, (struct sockaddr *)&sa, &len)) {
		plog("[rpc] refused: listen err=%d", WSAGetLastError());
		return 0;
	}
	FILE *pf = fopen(path, "w");
	if (pf)
		fprintf(pf, "%u\n", ntohs(sa.sin_port)), fclose(pf);
	plog("[rpc] listen port=%u", ntohs(sa.sin_port));
	for (;;) {
		SOCKET cs = accept(ls, NULL, NULL);
		if (cs == INVALID_SOCKET)
			continue;
		char buf[2304];
		int len = 0;
		for (;;) {
			int n = recv(cs, buf + len, sizeof buf - 1 - len, 0);
			if (n <= 0)
				break;
			len += n;
			buf[len] = 0;
			char *nl;
			while ((nl = strchr(buf, '\n'))) {
				*nl = 0;
				if (nl > buf && nl[-1] == '\r')
					nl[-1] = 0;
				EnterCriticalSection(&rpc_mu);
				snprintf(rpc_line, sizeof rpc_line, "%s", buf);
				ResetEvent(rpc_done);
				rpc_pending = 1;
				LeaveCriticalSection(&rpc_mu);
				WaitForSingleObject(rpc_done, INFINITE);
				send(cs, rpc_reply_buf, (int)strlen(rpc_reply_buf), 0);
				len -= (int)(nl + 1 - buf);
				memmove(buf, nl + 1, len + 1);
			}
			if (len >= (int)sizeof buf - 1)
				len = 0;
		}
		closesocket(cs);
		EnterCriticalSection(&rpc_mu);
		wait_until = -1;
		rpc_pending = 0;
		LeaveCriticalSection(&rpc_mu);
	}
}

static HRESULT (WINAPI *real_present)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
static HRESULT (WINAPI *real_viewport)(IDirect3DDevice9 *, const D3DVIEWPORT9 *);
static HRESULT (WINAPI *real_reset)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
static HRESULT (WINAPI *real_create_device)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);

static HRESULT WINAPI hook_present(IDirect3DDevice9 *dev, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
	double t = now();
	last_dt_ms = frames ? (t - last) * 1000 : 0;
	last = t;
	frames++;
	if (frames == 1)
		plog("[thread] present=%lu", GetCurrentThreadId());
	if (frames % 30 == 0 || frames < 3)
		plog("[frame] n=%ld t=%.6f dt_ms=%.3f", frames, t - t0, last_dt_ms);
	sim_state();
	poll_mark_keys();
	rpc_frame(1);
	return real_present(dev, a, b, w, r);
}

static HRESULT WINAPI hook_viewport(IDirect3DDevice9 *dev, const D3DVIEWPORT9 *vp)
{
	static D3DVIEWPORT9 seen[64];
	static int nseen;
	int known = 0;
	for (int i = 0; i < nseen && !known; i++)
		known = !memcmp(&seen[i], vp, sizeof *vp);
	if (!known) {
		if (nseen < 64)
			seen[nseen++] = *vp;
		plog("[viewport] frame=%ld x=%lu y=%lu w=%lu h=%lu", frames, vp->X, vp->Y, vp->Width, vp->Height);
	}
	return real_viewport(dev, vp);
}

static HRESULT WINAPI hook_reset(IDirect3DDevice9 *dev, D3DPRESENT_PARAMETERS *pp)
{
	plog("[reset] frame=%ld w=%u h=%u hz=%u windowed=%d", frames, pp->BackBufferWidth, pp->BackBufferHeight,
	     pp->FullScreen_RefreshRateInHz, pp->Windowed);
	HRESULT hr = real_reset(dev, pp);
	plog("[reset] frame=%ld hr=0x%08lx", frames, hr);
	return hr;
}

static void *swap_slot(void **vtable, int slot, void *fn)
{
	DWORD old;
	void *prev = vtable[slot];
	VirtualProtect(&vtable[slot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
	vtable[slot] = fn;
	VirtualProtect(&vtable[slot], sizeof(void *), old, &old);
	return prev;
}

static HRESULT WINAPI hook_create_device(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, HWND w, DWORD flags,
					 D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
	plog("[device] create w=%u h=%u hz=%u windowed=%d interval=0x%x fmt=%d", pp->BackBufferWidth, pp->BackBufferHeight,
	     pp->FullScreen_RefreshRateInHz, pp->Windowed, pp->PresentationInterval, pp->BackBufferFormat);
	HRESULT hr = real_create_device(d3d, adapter, type, w, flags, pp, out);
	if (SUCCEEDED(hr) && !device) {
		device = *out;
		void **vt = *(void ***)device;
		real_reset = swap_slot(vt, 16, (void *)hook_reset);
		real_present = swap_slot(vt, 17, (void *)hook_present);
		real_viewport = swap_slot(vt, 47, (void *)hook_viewport);
	}
	plog("[device] hr=0x%08lx", hr);
	return hr;
}

static IDirect3D9 *(WINAPI *real_create9)(UINT);

static IDirect3D9 *WINAPI hook_create9(UINT sdk)
{
	IDirect3D9 *d3d = real_create9(sdk);
	if (d3d && !real_create_device)
		real_create_device = swap_slot(*(void ***)d3d, 16, (void *)hook_create_device);
	plog("[d3d] create sdk=%u ok=%d", sdk, d3d != NULL);
	return d3d;
}

static void *patch_import(const char *dll, const char *name, WORD ordinal, void *fn)
{
	uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
	IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	for (IMAGE_IMPORT_DESCRIPTOR *d = (void *)(base + dir.VirtualAddress); d->Name; d++) {
		if (_stricmp((char *)base + d->Name, dll))
			continue;
		IMAGE_THUNK_DATA32 *names = (void *)(base + d->OriginalFirstThunk), *slots = (void *)(base + d->FirstThunk);
		for (; names->u1.AddressOfData; names++, slots++) {
			int hit = names->u1.Ordinal & IMAGE_ORDINAL_FLAG32
					  ? !name && IMAGE_ORDINAL32(names->u1.Ordinal) == ordinal
					  : name && !strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, name);
			if (!hit)
				continue;
			void *prev = (void *)slots->u1.Function;
			swap_slot((void **)&slots->u1.Function, 0, fn);
			plog("[hook] import=%s!%s%u", dll, name ? name : "#", name ? 0 : ordinal);
			return prev;
		}
	}
	refuse("import to hook not found");
}

static void setup_hooks(void)
{
	char v[16];
	QueryPerformanceFrequency(&qpf);
	t0 = last = now();
	if (GetEnvironmentVariableA("CQ_BARE", v, sizeof v) && v[0] == '1') {
		plog("[probe] bare=1");
		return;
	}
	uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
	plog("[probe] image_base=0x%08x", (unsigned)base);
	if (base != 0x400000)
		refuse("game image moved, the probe reads fixed addresses");
	vpad_enabled = GetEnvironmentVariableA("CQ_PROBE_VPAD", v, sizeof v) && v[0] != '0';
	vpad_attached = vpad_enabled && v[0] != '2';
	real_create9 = patch_import("d3d9.dll", "Direct3DCreate9", 0, (void *)hook_create9);
	real_xinput_state = patch_import("XINPUT1_3.dll", NULL, 2, (void *)hook_xinput_state);
	real_xinput_caps = patch_import("XINPUT1_3.dll", NULL, 4, (void *)hook_xinput_caps);
	InitializeCriticalSection(&rpc_mu);
	rpc_done = CreateEventA(NULL, TRUE, FALSE, NULL);
	CloseHandle(CreateThread(NULL, 0, rpc_thread, NULL, 0, NULL));
	plog("[probe] hooks=on vpad=%d", vpad_enabled);
}

static void setup(void)
{
	static int done;
	if (done)
		return;
	done = 1;
	DWORD n = GetEnvironmentVariableA("CQ_PROBE_SAVES", saves, sizeof saves);
	DWORD attr = n && n < sizeof saves ? GetFileAttributesA(saves) : INVALID_FILE_ATTRIBUTES;
	if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
		refuse("CQ_PROBE_SAVES is not a folder");
	check_storage_import();
	setup_storage();
	setup_stubs();
	struct iface *all[] = {&storage, &apps, &friends, &user, &stats, &utils};
	for (unsigned i = 0; i < sizeof all / sizeof *all; i++)
		fill_unknown(all[i]);
	plog("[save] storage=private dir=%s", saves);
	setup_hooks();
}

API int SteamAPI_RestartAppIfNecessary(uint32_t app)
{
	setup();
	plog("[steam] restart_check app=%u", app);
	return 0;
}

API int SteamAPI_Init(void)
{
	setup();
	plog("[steam] init");
	return 1;
}

API void SteamAPI_Shutdown(void) { plog("[steam] shutdown"); }
API void SteamAPI_RunCallbacks(void)
{
	static int seen;
	if (!seen++)
		plog("[thread] callbacks=%lu", GetCurrentThreadId());
	rpc_frame(0);
}
API void SteamAPI_RegisterCallback(void *cb, int id) { plog("[steam] register_callback id=%d cb=%p", id, cb); }
API void SteamAPI_UnregisterCallback(void *cb) { (void)cb; }
API void SteamAPI_WriteMiniDump(uint32_t code, void *info, uint32_t build) { (void)code, (void)info, (void)build; }
API void SteamAPI_SetMiniDumpComment(const char *msg) { (void)msg; }

#define GETTER(fn, var) API void *fn(void) { setup(); return &var; }
GETTER(SteamRemoteStorage, storage)
GETTER(SteamApps, apps)
GETTER(SteamFriends, friends)
GETTER(SteamUser, user)
GETTER(SteamUserStats, stats)
GETTER(SteamUtils, utils)

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
	(void)reserved;
	if (reason == DLL_PROCESS_ATTACH)
		self_module = inst;
	return TRUE;
}
