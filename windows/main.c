/* main.c - the Windows player: window (GDI), sound (WASAPI), keyboard and gamepad (XInput). No dependencies.
   The game is appended to the .exe itself (pack.py): ROM, .nex and a 256-byte footer.

   Tests, without a window:  game.exe --test FRAMES out.bin [game.nxr]   (leaves the RGBA pixels of the last frame)
   Window at the back, without focus or pause:  game.exe --background
   Watching a recorded game:  game.exe game.nxr, or drop it on the window; F2 records one (Documents\NXED)
   CRT filters: right click or F7; the choice is kept in %LOCALAPPDATA%\NXED\filter.txt, and volume, mono and border in settings.txt
   A filtered frame, without a window:  game.exe --look FRAMES FILTER WIDTH HEIGHT out.bin [noborder]   (RGBA pixels, then the microseconds of the filter)
   --prueba and --fondo, the old names of --test and --background, still work. */
#define COBJMACROS
#define INITGUID
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <timeapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <xinput.h>
#include <stdio.h>
#include <math.h>
#include "../core/next.h"

/* WASAPI from C: these identifiers are not in any .lib */
static const GUID clsid_enumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID iid_enumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID iid_audio_client = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const GUID iid_render_client = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};

/* --- the package --- */
#pragma pack(push, 1)
typedef struct {
    char magic[16];                     /* "NXED-PACK-1" */
    uint32_t nex_len, rom_len, nex_crc;
    char id[32], title[64];             /* UTF-8 */
    uint8_t pad[8];                     /* left, right, up, down, fire, start, second button, second start key: row << 4 | bit; $FF = none */
    uint8_t spare[124];
} Package;
#pragma pack(pop)

static Package footer;
static uint8_t *package;                /* ROM and .nex */
static wchar_t title_w[80], save_path[MAX_PATH];
static HWND window;
static int fullscreen, background, paused, fill, help;
static int volume = 10, mono, border = 1;      /* volume 0..10; mono: both speakers the same; border: the 32 pixels round the screen */
static WINDOWPLACEMENT placement = {sizeof(WINDOWPLACEMENT)};
static wchar_t notice[64]; static DWORD notice_until;

static int load_package(void) {
    wchar_t path[MAX_PATH]; HANDLE f; LARGE_INTEGER n, o; DWORD r, total;
    GetModuleFileNameW(0, path, MAX_PATH);
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    GetFileSizeEx(f, &n);
    o.QuadPart = n.QuadPart - (LONGLONG)sizeof footer;
    SetFilePointerEx(f, o, 0, FILE_BEGIN);
    if (!ReadFile(f, &footer, sizeof footer, &r, 0) || r != sizeof footer || memcmp(footer.magic, "NXED-PACK-1", 12) || footer.rom_len != 16384 || footer.nex_len > 4u << 20) { CloseHandle(f); return 0; }
    total = footer.rom_len + footer.nex_len;
    package = HeapAlloc(GetProcessHeap(), 0, total);
    o.QuadPart -= total;
    SetFilePointerEx(f, o, 0, FILE_BEGIN);
    r = 0; ReadFile(f, package, total, &r, 0);
    CloseHandle(f);
    return r == total;
}
static int start_game(void) { nx_set_rom(package); return nx_load(package + footer.rom_len, footer.nex_len) == 0; }

/* --- saved game: one file per game in the user's folder --- */
static void say(const wchar_t *t) { lstrcpynW(notice, t, 64); notice_until = GetTickCount() + 1500; }
static void prepare_save(void) {
    wchar_t dir[MAX_PATH], id[40];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH - 80)) return;
    lstrcatW(dir, L"\\NXED"); CreateDirectoryW(dir, 0);
    MultiByteToWideChar(CP_UTF8, 0, footer.id, -1, id, 40);
    wsprintfW(save_path, L"%s\\%s.sav", dir, id);
}
static void save_game(void) {
    uint32_t head[4] = {0x3156534E, footer.nex_crc, nx_state_size(), 0}; DWORD w; BOOL ok;
    HANDLE f = CreateFileW(save_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { say(L"Could not save"); return; }
    ok = WriteFile(f, head, sizeof head, &w, 0) && WriteFile(f, nx_state(), head[2], &w, 0) && w == head[2];
    CloseHandle(f); say(ok ? L"Game saved" : L"Could not save");
}
static void load_game(void) {
    uint32_t head[4] = {0}; DWORD r = 0; uint8_t *tmp; uint32_t n = nx_state_size();
    HANDLE f = CreateFileW(save_path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { say(L"No saved game"); return; }
    tmp = HeapAlloc(GetProcessHeap(), 0, n);
    ReadFile(f, head, sizeof head, &r, 0);
    if (head[0] == 0x3156534E && head[1] == footer.nex_crc && head[2] == n && ReadFile(f, tmp, n, &r, 0) && r == n) { memcpy(nx_state(), tmp, n); say(L"Game loaded"); }
    else say(L"Saved with another version");
    HeapFree(GetProcessHeap(), 0, tmp); CloseHandle(f);
}

/* --- tracks: the input of every frame since the game started, which plays the same game again (Track in harness/harness.py) --- */
static uint8_t input[9];                        /* this frame's: 8 rows (bit set = pressed) and the Kempston joystick */
static uint8_t *track; static uint32_t track_len, track_cap, track_pos, rom_crc;
static int recording, watching;
static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFF; int k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320 & (0u - (c & 1))); }
    return ~c;
}
static int track_reserve(uint32_t n) {
    uint8_t *q;
    if (n <= track_cap) return 1;
    n = n < 3000 * 9 ? 3000 * 9 : n * 2;
    q = track ? HeapReAlloc(GetProcessHeap(), 0, track, n) : HeapAlloc(GetProcessHeap(), 0, n);
    if (!q) return 0;
    track = q; track_cap = n;
    return 1;
}
static void record_start(void) {                /* F2: from the start of the game */
    start_game(); watching = 0; recording = 1; track_len = 0;
    say(L"Recording from the start (F2 to stop)");
}
static void record_stop(void) {
    static const char magic[16] = "NXED-TRACK-1";
    wchar_t dir[MAX_PATH], path[MAX_PATH], id[40], *name; SYSTEMTIME t; HANDLE f; DWORD w; BOOL ok; uint32_t i, k, runs = 0, head[4];
    uint8_t run[11];
    recording = 0;
    if (!track_len) return;
    if (FAILED(SHGetFolderPathW(0, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, 0, 0, dir))) { say(L"Could not save the recording"); return; }
    lstrcatW(dir, L"\\NXED"); CreateDirectoryW(dir, 0);
    MultiByteToWideChar(CP_UTF8, 0, footer.id, -1, id, 40);
    GetLocalTime(&t);
    wsprintfW(path, L"%s\\%s-%04d%02d%02d-%02d%02d%02d.nxr", dir, id, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { say(L"Could not save the recording"); return; }
    for (i = 0; i < track_len; i += k, runs++)
        for (k = 1; i + k < track_len && k < 65535 && !memcmp(track + 9 * (i + k), track + 9 * i, 9); k++) ;
    head[0] = footer.nex_crc; head[1] = rom_crc; head[2] = track_len; head[3] = runs;
    ok = WriteFile(f, magic, 16, &w, 0) && WriteFile(f, head, sizeof head, &w, 0);
    for (i = 0; ok && i < track_len; i += k) {
        for (k = 1; i + k < track_len && k < 65535 && !memcmp(track + 9 * (i + k), track + 9 * i, 9); k++) ;
        run[0] = (uint8_t)k; run[1] = (uint8_t)(k >> 8); memcpy(run + 2, track + 9 * i, 9);
        ok = WriteFile(f, run, 11, &w, 0);
    }
    CloseHandle(f);
    name = path + lstrlenW(dir) + 1;
    if (ok) { wsprintfW(notice, L"Saved: Documents\\NXED\\%.40s", name); notice_until = GetTickCount() + 4000; } else say(L"Could not save the recording");
}
static int watch(const wchar_t *path) {         /* a recorded game, from the start of the game; saves the one being recorded */
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); LARGE_INTEGER n; DWORD r = 0;
    uint8_t *d; uint32_t head[4], i, k, at;
    if (recording) record_stop();               /* the recording and the track being watched share memory */
    if (f == INVALID_HANDLE_VALUE) { say(L"Cannot open the recording"); return 0; }
    GetFileSizeEx(f, &n);
    if (n.QuadPart < 32 || n.QuadPart > 64u << 20) { CloseHandle(f); say(L"This is not an NXED recording"); return 0; }
    d = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n.QuadPart);
    ReadFile(f, d, (DWORD)n.QuadPart, &r, 0); CloseHandle(f);
    memcpy(head, d + 16, sizeof head);
    if (r != n.QuadPart || memcmp(d, "NXED-TRACK-1\0\0\0\0", 16) || 32 + 11ull * head[3] > r) { HeapFree(GetProcessHeap(), 0, d); say(L"This is not an NXED recording"); return 0; }
    if (head[0] != footer.nex_crc || head[1] != rom_crc) { HeapFree(GetProcessHeap(), 0, d); say(L"Recorded with another version"); return 0; }
    if (!track_reserve(head[2] * 9)) { HeapFree(GetProcessHeap(), 0, d); return 0; }
    for (i = 0, at = 32, track_len = 0; i < head[3]; i++, at += 11)
        for (k = d[at] | d[at + 1] << 8; k-- && track_len < head[2]; track_len++) memcpy(track + 9 * track_len, d + at + 2, 9);
    HeapFree(GetProcessHeap(), 0, d);
    start_game(); watching = 1; track_pos = 0;
    say(L"Watching the recording: any key to take over");
    return 1;
}
static void track_frame(void) {                 /* after read_input(), before nx_frame() */
    int r, b;
    if (watching) {
        if (track_pos >= track_len) { watching = 0; say(L"End of the recording"); return; }
        memcpy(input, track + 9 * track_pos++, 9);
        nx_keys_clear();
        for (r = 0; r < 8; r++) for (b = 0; b < 5; b++) if (input[r] >> b & 1) nx_key(r, b, 1);
        nx_joy(input[8]);
    } else if (recording && track_reserve((track_len + 1) * 9)) memcpy(track + 9 * track_len++, input, 9);
}

/* --- keyboard and gamepad --- */
static uint8_t held[256], latched[256];         /* latched: pressed since the last frame, so short taps are not lost */
static void press(int r, int b) { input[r & 7] |= (uint8_t)(1 << b); nx_key(r, b, 1); }
static void press_code(int rb) { if (rb != 0xFF) press(rb >> 4, rb & 15); }
static DWORD (WINAPI *xinput)(DWORD, XINPUT_STATE *);
static void read_input(void) {
    static const char *rows[8] = {"\x10ZXCV", "ASDFG", "QWERT", "12345", "09876", "POIUY", "\x0DLKJH", " \x11MNB"};
    int r, b, k, joy = 0, fire2 = 0, start = 0; static int no_pad, start_seq = -1;
    nx_keys_clear(); ZeroMemory(input, sizeof input);
    for (r = 0; r < 8; r++) for (b = 0; b < 5; b++) { k = (uint8_t)rows[r][b]; if (held[k] || latched[k]) press(r, b); }
#define K(v) (held[v] || latched[v])
    if (K(VK_TAB)) press(7, 1);                             /* the original / Next switch, closer at hand */
    if (K(VK_BACK)) { press(0, 0); press(4, 0); }       /* CAPS + 0 = DELETE */
    if (K(VK_LEFT)) joy |= 2;
    if (K(VK_RIGHT)) joy |= 1;
    if (K(VK_UP)) joy |= 8;
    if (K(VK_DOWN)) joy |= 4;
    for (k = 0; k < 256; k++) latched[k] = 0;
    if (xinput && --no_pad < 0) {
        XINPUT_STATE s;
        if (xinput(0, &s) == ERROR_SUCCESS) {
            WORD w = s.Gamepad.wButtons;
            no_pad = 0;
            if ((w & XINPUT_GAMEPAD_DPAD_LEFT) || s.Gamepad.sThumbLX < -12000) joy |= 2;
            if ((w & XINPUT_GAMEPAD_DPAD_RIGHT) || s.Gamepad.sThumbLX > 12000) joy |= 1;
            if ((w & XINPUT_GAMEPAD_DPAD_UP) || s.Gamepad.sThumbLY > 16000) joy |= 8;
            if ((w & XINPUT_GAMEPAD_DPAD_DOWN) || s.Gamepad.sThumbLY < -16000) joy |= 4;
            if (w & (XINPUT_GAMEPAD_A | (footer.pad[6] == 0xFF ? XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X : 0))) joy |= 16;
            fire2 = w & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X);
            start = w & XINPUT_GAMEPAD_START;
            if (w & XINPUT_GAMEPAD_Y) press(7, 1);
        } else no_pad = 100;                    /* asking for a gamepad that is not there is slow */
    }
    if (joy & 2) press_code(footer.pad[0]);
    if (joy & 1) press_code(footer.pad[1]);
    if (joy & 8) press_code(footer.pad[2]);
    if (joy & 4) press_code(footer.pad[3]);
    if (joy & 16) press_code(footer.pad[4]);
    if (fire2) press_code(footer.pad[6]);
    if (start && footer.pad[7] == 0xFF) press_code(footer.pad[5]);
    else if (start && start_seq < 0) start_seq = 0;             /* two start keys: the second one twelve frames later */
    if (start_seq >= 0) {
        if (start_seq < 6) press_code(footer.pad[5]);
        if (start_seq >= 12) press_code(footer.pad[7]);
        if (start_seq < 17) start_seq++; else if (!start) start_seq = -1;
    }
    input[8] = (uint8_t)joy;
    nx_joy(joy);
}

/* --- sound: shared WASAPI; the amount of sound queued sets the pace of the game --- */
static IAudioClient *client; static IAudioRenderClient *render; static UINT32 queue_max;
static int audio_open(void) {
    IMMDeviceEnumerator *e = 0; IMMDevice *d = 0; HRESULT h;
    WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, NX_RATE, NX_RATE * 4, 4, 16, 0};
    h = CoCreateInstance(&clsid_enumerator, 0, CLSCTX_ALL, &iid_enumerator, (void **)&e);
    if (FAILED(h)) return 0;
    h = IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eConsole, &d);
    IMMDeviceEnumerator_Release(e);
    if (FAILED(h)) return 0;
    h = IMMDevice_Activate(d, &iid_audio_client, CLSCTX_ALL, 0, (void **)&client);
    IMMDevice_Release(d);
    if (FAILED(h)) { client = 0; return 0; }
    h = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0, &f, 0);
    if (SUCCEEDED(h)) h = IAudioClient_GetBufferSize(client, &queue_max);
    if (SUCCEEDED(h)) h = IAudioClient_GetService(client, &iid_render_client, (void **)&render);
    if (SUCCEEDED(h)) h = IAudioClient_Start(client);
    if (FAILED(h)) { IAudioClient_Release(client); client = 0; render = 0; return 0; }
    return 1;
}
static void audio_close(void) {
    if (render) IAudioRenderClient_Release(render);
    if (client) { IAudioClient_Stop(client); IAudioClient_Release(client); }
    render = 0; client = 0;
}
static int audio_queued(void) {                 /* samples queued, or -1 without sound; it tries to open it every 2 s */
    static DWORD last; UINT32 n;
    if (!client && GetTickCount() - last > 2000) { last = GetTickCount(); audio_open(); }
    if (!client) return -1;
    if (FAILED(IAudioClient_GetCurrentPadding(client, &n))) { audio_close(); return -1; }      /* the speakers were unplugged */
    return (int)n;
}
static void audio_push(const int16_t *p, int n) {
    BYTE *b; int c = audio_queued();
    if (c < 0) return;
    if (n > (int)queue_max - c) n = (int)queue_max - c;
    if (n > 0 && SUCCEEDED(IAudioRenderClient_GetBuffer(render, n, &b))) {
        int16_t *o = (int16_t *)b; int i, v = background ? 0 : volume * volume * 256 / 100;      /* by the square: each step sounds about as big */
        for (i = 0; i < n; i++) {
            int l = p[2 * i], r = p[2 * i + 1];
            if (mono) l = r = (l + r) / 2;
            o[2 * i] = (int16_t)(l * v >> 8); o[2 * i + 1] = (int16_t)(r * v >> 8);
        }
        IAudioRenderClient_ReleaseBuffer(render, n, 0);
    }
}

/* --- CRT filters: the same numbers as the shader in web/page.html. Tables made when the size or the filter changes, then per pixel:
   source pixel (or black) and a gain per channel. Scanlines follow the rows of the Next screen, not the rows of the window, and fade out below 2x --- */
#define FILTERS 7
#define SHARP 5                                 /* fills the window: the nearest whole scale, then smooths only that last step */
#define SCALE2X 6                               /* Scale2x (EPX), twice from 4x, then as Sharp */
static const wchar_t *filter_names[FILTERS] = {L"No filter", L"CRT Scanlines", L"CRT Soft Scanlines", L"CRT TV", L"CRT PC Monitor", L"Sharp", L"Scale2x"};
static const float filter_gain[FILTERS] = {1, 1.20f, 1.12f, 1.60f, 1.15f, 1, 1}, filter_mask[FILTERS] = {1, 1, 1, 0.80f, 0.85f, 1, 1};
static int sharp_j[2][8192], sharp_a[2][8192]; /* per column and per row: first source pixel and how much of the next one, 0..256 */
static int sharp_w, sharp_h;                    /* the size of the image Sharp reads: the screen, or Scale2x of it */
static uint32_t *sharp_rows; static SIZE_T sharp_rows_n;   /* that image already stretched across */
static uint32_t blend(uint32_t p, uint32_t q, uint32_t a) {    /* a: 0..256 of q; red and blue at once, then green */
    uint32_t rb = ((p & 0xFF00FF) * (256 - a) + (q & 0xFF00FF) * a + 0x800080) >> 8 & 0xFF00FF;
    uint32_t g = ((p & 0xFF00) * (256 - a) + (q & 0xFF00) * a + 0x8000) >> 8 & 0xFF00;
    return rb | g;
}
static uint32_t up1[NX_W * NX_H * 4], up2[NX_W * NX_H * 16];
static int src_w = NX_W, src_h = NX_H;         /* the image shown: the whole screen, or only the 256x192 inside the border */
static uint32_t cropped[256 * 192];
static const uint32_t *screen_px(void) {
    const uint32_t *p = (const uint32_t *)nx_pixels(); int y;
    if (border) return p;
    for (y = 0; y < 192; y++) memcpy(cropped + y * 256, p + (y + 32) * NX_W + 32, 256 * 4);
    return cropped;
}
static void scale2x(const uint32_t *s, int w, int h, uint32_t *o) {
    int x, y;
#define SAME(a, b) ((((a) ^ (b)) & 0xFFFFFF) == 0)
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            uint32_t e = s[y * w + x], b = s[max(y - 1, 0) * w + x], hh = s[min(y + 1, h - 1) * w + x], d = s[y * w + max(x - 1, 0)], f = s[y * w + min(x + 1, w - 1)];
            uint32_t *q = o + 2 * y * 2 * w + 2 * x;
            if (SAME(b, hh) || SAME(d, f)) { q[0] = q[1] = q[2 * w] = q[2 * w + 1] = e; continue; }     /* no corner to round */
            q[0] = SAME(d, b) && !SAME(b, f) && !SAME(d, hh) ? d : e;
            q[1] = SAME(b, f) && !SAME(b, d) && !SAME(f, hh) ? f : e;
            q[2 * w] = SAME(d, hh) && !SAME(d, b) && !SAME(hh, f) ? d : e;
            q[2 * w + 1] = SAME(hh, f) && !SAME(d, hh) && !SAME(b, f) ? f : e;
        }
#undef SAME
}
static void sharp_axis(int n, int src, int *j, int *a) {
    float scale = (float)n / src; int k = scale < 1 ? 1 : (int)scale, i, q; float region = 0.5f - 0.5f / k;
    for (i = 0; i < n; i++) {                   /* sharp bilinear: whole pixels stay solid, only their edges blend */
        float t = (i + 0.5f) * src / n, c = t - floorf(t) - 0.5f, m;
        m = floorf(t) + (c - (c < -region ? -region : c > region ? region : c)) * k + 0.5f - 0.5f;
        q = (int)floorf(m); j[i] = q; a[i] = (int)((m - q) * 256 + 0.5f);
    }
}
static int filter, map_f = -1, map_w, map_h;
static int32_t *map; static uint32_t *weight, *filtered, bled[NX_W * NX_H];
static wchar_t filter_path[MAX_PATH];
static float scan_weight(int f, float fy) {     /* fy: where in its source row, 0 top .. 1 bottom */
    float d;
    switch (f) {
    case 1: return fy > 0.51f ? 0.35f : 1;
    case 2: d = (fy - 0.25f) / 0.45f; return 0.55f + 0.45f * expf(-d * d);
    case 3: d = (fy - 0.25f) / 0.40f; return 0.55f + 0.45f * expf(-d * d);
    case 4: return fy > 0.51f ? 0.70f : 1;
    }
    return 1;
}
static int filter_tables(int f, int w, int h) {
    int x, y, c, row, col, i; float sy = (float)h / src_h, fade = sy <= 1 ? 0 : sy >= 2 ? 1 : sy - 1, bend = sy <= 2 ? 0 : sy >= 4 ? 1 : (sy - 2) / 2;
    if (f == map_f && w == map_w && h == map_h) return 1;
    if (w != map_w || h != map_h) {
        SIZE_T n = (SIZE_T)w * h * 4; HANDLE heap = GetProcessHeap();
        if (map) { HeapFree(heap, 0, map); HeapFree(heap, 0, weight); HeapFree(heap, 0, filtered); }
        map = HeapAlloc(heap, 0, n); weight = HeapAlloc(heap, 0, n); filtered = HeapAlloc(heap, 0, n);
        if (!map || !weight || !filtered) { map_f = -1; map_w = map_h = 0; return 0; }
        map_w = w; map_h = h;
    }
    if (f == SHARP || f == SCALE2X) {
        int up = f == SHARP ? 0 : sy >= 4 ? 2 : 1;
        if (w > 8192 || h > 8192) { map_f = -1; return 0; }
        sharp_w = src_w << up; sharp_h = src_h << up;
        if ((SIZE_T)sharp_h * w > sharp_rows_n) {
            if (sharp_rows) HeapFree(GetProcessHeap(), 0, sharp_rows);
            sharp_rows_n = (SIZE_T)sharp_h * w; sharp_rows = HeapAlloc(GetProcessHeap(), 0, sharp_rows_n * 4);
            if (!sharp_rows) { sharp_rows_n = 0; map_f = -1; return 0; }
        }
        sharp_axis(w, sharp_w, sharp_j[0], sharp_a[0]); sharp_axis(h, sharp_h, sharp_j[1], sharp_a[1]);
        map_f = f;
        return 1;
    }
    for (y = 0, i = 0; y < h; y++)
        for (x = 0; x < w; x++, i++) {
            float u = (x + 0.5f) / w, v = (y + 0.5f) / h, vig = 1, g, m;
            uint32_t q = 0;
            if (f == 3) {                       /* a curved tube, darker at the corners; flat at 2x, where a curve is all moire */
                float cx = u * 2 - 1, cy = v * 2 - 1;
                u = cx * (1 + 0.04f * bend * cy * cy) * 0.5f + 0.5f; v = cy * (1 + 0.05f * bend * cx * cx) * 0.5f + 0.5f;
                if (u < 0 || u >= 1 || v < 0 || v >= 1) { map[i] = -1; weight[i] = 0; continue; }
                vig = powf(16 * u * v * (1 - u) * (1 - v), 0.15f);
            }
            row = min((int)(v * src_h), src_h - 1); col = min((int)(u * src_w), src_w - 1);
            map[i] = row * src_w + col;
            g = filter_gain[f] * vig * (1 + (scan_weight(f, v * src_h - row) - 1) * fade);
            for (c = 0; c < 3; c++) {           /* vertical red, green and blue stripes, one column each */
                m = c == x % 3 ? 1 : 1 + (filter_mask[f] - 1) * fade;
                q |= (uint32_t)min(255, (int)(g * m * 128 + 0.5f)) << 8 * c;
            }
            weight[i] = q;
        }
    map_f = f;
    return 1;
}
static void filter_apply(const uint32_t *px) {
    const uint32_t *s = px; int i, n = map_w * map_h;
    if (map_f == SHARP || map_f == SCALE2X) {
        int x, y, x0, x1, y0, y1, ay, sw = sharp_w, w = map_w;
        uint32_t *t;
        if (sharp_w > src_w) { scale2x(px, src_w, src_h, up1); s = up1; }
        if (sharp_w > src_w * 2) { scale2x(up1, src_w * 2, src_h * 2, up2); s = up2; }
        for (y = 0, t = sharp_rows; y < sharp_h; y++)     /* across, every row of the image */
            for (x = 0; x < w; x++, t++) {
                const uint32_t *r = s + y * sw; int ax = sharp_a[0][x];
                x0 = sharp_j[0][x]; x1 = min(x0 + 1, sw - 1); x0 = max(x0, 0);
                *t = ax ? blend(r[x0], r[x1], ax) : r[x0];
            }
        for (y = 0, i = 0; y < map_h; y++, i += w) {        /* then down; a row like the one above is copied */
            const uint32_t *a, *b;
            y0 = sharp_j[1][y]; y1 = min(y0 + 1, sharp_h - 1); y0 = max(y0, 0); ay = sharp_a[1][y];
            if (y && y0 == max(sharp_j[1][y - 1], 0) && ay == sharp_a[1][y - 1] && (ay == 0 || y1 == min(sharp_j[1][y - 1] + 1, sharp_h - 1))) {
                memcpy(filtered + i, filtered + i - w, w * 4); continue;
            }
            a = sharp_rows + (SIZE_T)y0 * w; b = sharp_rows + (SIZE_T)y1 * w;
            if (!ay) memcpy(filtered + i, a, w * 4);
            else for (x = 0; x < w; x++) filtered[i + x] = blend(a[x], b[x], ay);
        }
        return;
    }
    if (map_f == 3) {                           /* TV: livelier colours, which bleed into the pixels beside them */
        int x, y, c;
        for (y = 0; y < src_h; y++)
            for (x = 0; x < src_w; x++) {
                uint32_t p = px[y * src_w + x], l = px[y * src_w + max(x - 1, 0)], r = px[y * src_w + min(x + 1, src_w - 1)], o = 0;
                int y8, k;
                for (c = 0; c < 24; c += 8) o |= ((p >> c & 255) * 180 + (l >> c & 255) * 38 + (r >> c & 255) * 38) >> 8 << c;
                y8 = ((o & 255) * 77 + (o >> 8 & 255) * 150 + (o >> 16 & 255) * 29) >> 8;
                for (c = 0, p = o, o = 0; c < 24; c += 8) { k = y8 + (((int)(p >> c & 255) - y8) * 5 >> 2); o |= (uint32_t)(k < 0 ? 0 : k > 255 ? 255 : k) << c; }
                bled[y * src_w + x] = o;
            }
        s = bled;
    }
    for (i = 0; i < n; i++) {
        uint32_t p, w, r, g, b;
        if (map[i] < 0) { filtered[i] = 0; continue; }
        p = s[map[i]]; w = weight[i];
        r = (p & 255) * (w & 255) >> 7; g = (p >> 8 & 255) * (w >> 8 & 255) >> 7; b = (p >> 16 & 255) * (w >> 16 & 255) >> 7;
        filtered[i] = min(r, 255) | min(g, 255) << 8 | min(b, 255) << 16;
    }
}
static void filter_load(void) {
    wchar_t dir[MAX_PATH]; char t[4] = {0}; DWORD r = 0; HANDLE f;
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH - 40)) return;
    lstrcatW(dir, L"\\NXED"); CreateDirectoryW(dir, 0);
    wsprintfW(filter_path, L"%s\\filter.txt", dir);
    f = CreateFileW(filter_path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    ReadFile(f, t, 3, &r, 0); CloseHandle(f);
    if (r && t[0] >= '0' && t[0] < '0' + FILTERS) filter = t[0] - '0';
}
static void set_filter(int f) {
    char t = (char)('0' + f); DWORD w; HANDLE h;
    filter = f; say(filter_names[f]); InvalidateRect(window, 0, 0);
    if (!filter_path[0]) return;
    h = CreateFileW(filter_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, &t, 1, &w, 0); CloseHandle(h); }
}
static wchar_t settings_path[MAX_PATH];
static void set_border(int b) { border = b; src_w = b ? NX_W : 256; src_h = b ? NX_H : 192; map_f = -1; }
static void settings_load(void) {               /* "volume mono border", as "10 0 1" */
    char t[16] = {0}; DWORD r = 0; HANDLE f; int v = -1, m = 0, b = 1;
    if (!filter_path[0]) return;
    lstrcpyW(settings_path, filter_path); lstrcpyW(settings_path + lstrlenW(settings_path) - 10, L"settings.txt");
    f = CreateFileW(settings_path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    ReadFile(f, t, 15, &r, 0); CloseHandle(f);
    {                                           /* three numbers, by hand: sscanf would make the .exe much bigger */
        char *c = t; int k[3], n = 0;
        while (n < 3) { while (*c == ' ') c++; if (*c < '0' || *c > '9') break; for (k[n] = 0; *c >= '0' && *c <= '9'; c++) k[n] = k[n] * 10 + *c - '0'; n++; }
        if (n == 3) { v = k[0]; m = k[1]; b = k[2]; }
    }
    if (v >= 0 && v <= 10) { volume = v; mono = m == 1; set_border(b != 0); }
}
static void settings_save(void) {
    char t[16]; DWORD w; HANDLE h;
    if (!settings_path[0]) return;
    h = CreateFileW(settings_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, t, wsprintfA(t, "%d %d %d", volume, mono, border), &w, 0); CloseHandle(h); }
}
static void set_volume(int v) {
    wchar_t t[24];
    volume = v < 0 ? 0 : v > 10 ? 10 : v; settings_save();
    if (volume) wsprintfW(t, L"Volume %d%%", volume * 10); else lstrcpyW(t, L"Sound off");
    say(t); InvalidateRect(window, 0, 0);
}
static void set_mono(int m) { mono = m; settings_save(); say(m ? L"Mono sound" : L"Stereo sound"); InvalidateRect(window, 0, 0); }
static void toggle_border(void) { set_border(!border); settings_save(); say(border ? L"Border on" : L"Border off"); InvalidateRect(window, 0, 0); }
static void show_help(int h) { help = h; InvalidateRect(window, 0, 0); }
static void menu(HWND v, int x, int y) {       /* right click: the filter, the sound and the border */
    HMENU m = CreatePopupMenu(), s = CreatePopupMenu(); int i, c; wchar_t t[24];
    for (i = 0; i < FILTERS; i++) AppendMenuW(m, MF_STRING | (i == filter ? MF_CHECKED : 0), 100 + i, filter_names[i]);
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    for (i = 10; i >= 0; i--) { if (i) wsprintfW(t, L"%d%%", i * 10); else lstrcpyW(t, L"Off"); AppendMenuW(s, MF_STRING | (i == volume ? MF_CHECKED : 0), 200 + i, t); }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)s, L"Volume\tF3 / F4");
    AppendMenuW(m, MF_STRING | (mono ? MF_CHECKED : 0), 300, L"Mono sound");
    AppendMenuW(m, MF_STRING | (border ? MF_CHECKED : 0), 301, L"Border\tF6");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 302, L"Keys\tF1");
    c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, v, 0);
    DestroyMenu(m);                             /* and the submenu with it */
    if (c >= 100 && c < 100 + FILTERS) set_filter(c - 100);
    else if (c >= 200 && c <= 210) set_volume(c - 200);
    else if (c == 300) set_mono(!mono);
    else if (c == 301) toggle_border();
    else if (c == 302) show_help(1);
}

/* --- the screen's refresh: each image is drawn just after one, so it stays on screen a whole number of refreshes, always the
   same pattern (at 144 Hz, 3 3 3 ... 2). D3DKMT from gdi32, without Direct3D; where it fails, the old timer --- */
typedef struct { HDC dc; UINT adapter; LUID luid; UINT source; } KmtOpen;
typedef struct { UINT adapter, device, source; } KmtWait;
static LONG (APIENTRY *kmt_open)(KmtOpen *), (APIENTRY *kmt_wait)(const KmtWait *), (APIENTRY *kmt_close)(const UINT *);
static KmtWait vblank; static HMONITOR vblank_monitor; static int vblank_ok;
static int wait_vblank(void) {
    HMONITOR mon = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (!kmt_open) {
        HMODULE g = GetModuleHandleW(L"gdi32.dll");
        kmt_open = (LONG (APIENTRY *)(KmtOpen *))GetProcAddress(g, "D3DKMTOpenAdapterFromHdc");
        kmt_wait = (LONG (APIENTRY *)(const KmtWait *))GetProcAddress(g, "D3DKMTWaitForVerticalBlankEvent");
        kmt_close = (LONG (APIENTRY *)(const UINT *))GetProcAddress(g, "D3DKMTCloseAdapter");
        if (!kmt_open || !kmt_wait || !kmt_close) { kmt_open = 0; kmt_wait = 0; return 0; }
    }
    if (!kmt_wait || IsIconic(window)) return 0;
    if (mon != vblank_monitor) {                /* the window went to another screen */
        MONITORINFOEXW mi; KmtOpen o = {0}; HDC dc;
        if (vblank_ok) kmt_close(&vblank.adapter);
        vblank_ok = 0; vblank_monitor = mon;
        mi.cbSize = sizeof mi;
        if (!GetMonitorInfoW(mon, (MONITORINFO *)&mi) || !(dc = CreateDCW(0, mi.szDevice, 0, 0))) return 0;
        o.dc = dc;
        if (kmt_open(&o) >= 0) { vblank.adapter = o.adapter; vblank.device = 0; vblank.source = o.source; vblank_ok = 1; }
        DeleteDC(dc);
    }
    return vblank_ok && kmt_wait(&vblank) >= 0;
}

/* --- window --- */
static void paint(HDC dc) {
    static struct { BITMAPINFOHEADER h; DWORD m[3]; } bi = {{sizeof(BITMAPINFOHEADER), NX_W, -NX_H, 1, 32, BI_BITFIELDS}, {0xFF, 0xFF00, 0xFF0000}};
    RECT r; int w, h, e, dw, dh, x, y; const uint32_t *px = screen_px();
    GetClientRect(window, &r); w = r.right; h = r.bottom;
    e = min(w / src_w, h / src_h);
    if (e < 1 || fill || filter == SHARP || filter == SCALE2X) { dw = min(w, h * src_w / src_h); dh = dw * src_h / src_w; } else { dw = src_w * e; dh = src_h * e; }
    x = (w - dw) / 2; y = (h - dh) / 2;
    if (filter && filter_tables(filter, dw, dh)) {
        bi.h.biWidth = dw; bi.h.biHeight = -dh;
        filter_apply(px);
        SetDIBitsToDevice(dc, x, y, dw, dh, 0, 0, 0, dh, filtered, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        bi.h.biWidth = src_w; bi.h.biHeight = -src_h;
    } else {
        SetStretchBltMode(dc, COLORONCOLOR); bi.h.biWidth = src_w; bi.h.biHeight = -src_h;
        StretchDIBits(dc, x, y, dw, dh, 0, 0, src_w, src_h, px, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    }
    if (y > 0) { PatBlt(dc, 0, 0, w, y, BLACKNESS); PatBlt(dc, 0, y + dh, w, h - y - dh, BLACKNESS); }
    if (x > 0) { PatBlt(dc, 0, y, x, dh, BLACKNESS); PatBlt(dc, x + dw, y, w - x - dw, dh, BLACKNESS); }
    if (recording) {
        RECT c = {x + 8, y + 8, x + 200, y + 40};
        static HFONT rec;
        if (!rec) rec = CreateFontW(-20, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
        SelectObject(dc, rec); SetTextColor(dc, RGB(255, 48, 48)); SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, L"\x25CF REC", -1, &c, DT_LEFT | DT_SINGLELINE | DT_TOP);
        SetBkMode(dc, OPAQUE);
    }
    if (help) {                                 /* F1: the player's keys */
        static const wchar_t *keys =
            L"F1\tthis help\nF2\trecord a game / stop\nF3 / F4\tvolume down / up\nF5 / F9\tsave / load the game\nF6\tborder on / off\n"
            L"F7\tscreen filter (or right click)\nF8\tfill the window\nF11\tfull screen (or Alt+Enter)\nF12\trestart\nPause\tpause\n"
            L"Tab / Ctrl\tSymbol Shift\nShift\tCaps Shift\n\nAny key goes back to the game\n\nNXED Player, by Ignacio Mart\x00EDnez";
        static HFONT font; RECT c;
        int bw = min(w - 16, 440), bh = min(h - 16, 470);
        if (!font) font = CreateFontW(-18, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
        c.left = (w - bw) / 2; c.top = (h - bh) / 2; c.right = c.left + bw; c.bottom = c.top + bh;
        FillRect(dc, &c, GetStockObject(BLACK_BRUSH)); FrameRect(dc, &c, GetStockObject(GRAY_BRUSH));
        InflateRect(&c, -20, -16);
        SelectObject(dc, font); SetTextColor(dc, RGB(230, 230, 230)); SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, keys, -1, &c, DT_LEFT | DT_EXPANDTABS | DT_TABSTOP | 12 << 8);
        SetBkMode(dc, OPAQUE);
        return;
    }
    if (paused || GetTickCount() < notice_until) {
        const wchar_t *t = paused ? L"PAUSED" : notice; RECT c = {0, y + 8, w, y + 48};
        static HFONT font;
        if (!font) font = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
        SelectObject(dc, font); SetTextColor(dc, RGB(255, 255, 255)); SetBkColor(dc, 0);
        DrawTextW(dc, t, -1, &c, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }
}
static void toggle_fullscreen(void) {
    LONG_PTR s = GetWindowLongPtrW(window, GWL_STYLE);
    if (!fullscreen) {
        MONITORINFO m = {sizeof m};
        GetWindowPlacement(window, &placement);
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &m);
        SetWindowLongPtrW(window, GWL_STYLE, s & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(window, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(window, GWL_STYLE, s | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(window, &placement);
        SetWindowPos(window, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    fullscreen = !fullscreen;
}
static LRESULT CALLBACK proc(HWND v, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (w == VK_F4 && m == WM_SYSKEYDOWN) break;
        if (l & 1 << 30) return 0;              /* auto-repeat */
        if (help) { show_help(0); return 0; }  /* any key closes the help */
        if (w == VK_F1) { show_help(1); return 0; }
        if (w == VK_F3) { set_volume(volume - 1); return 0; }
        if (w == VK_F4 && m == WM_KEYDOWN) { set_volume(volume + 1); return 0; }
        if (w == VK_F6) { toggle_border(); return 0; }
        if (w == VK_F11 || (w == VK_RETURN && m == WM_SYSKEYDOWN)) { toggle_fullscreen(); return 0; }
        if (w == VK_ESCAPE) { if (fullscreen) toggle_fullscreen(); return 0; }
        if (w == VK_F5) { save_game(); return 0; }
        if (w == VK_F9) { if (recording) record_stop(); watching = 0; load_game(); return 0; }      /* a recording goes from the start */
        if (w == VK_F8) { fill = !fill; return 0; }
        if (w == VK_F7) { set_filter((filter + 1) % FILTERS); return 0; }
        if (w == VK_F12) { if (recording) record_stop(); watching = 0; start_game(); say(L"Restarted"); return 0; }
        if (w == VK_F2) { if (recording) record_stop(); else record_start(); return 0; }
        if (watching && w != VK_PAUSE) { watching = 0; say(L"Your turn"); }
        if (w == VK_PAUSE) { paused = !paused; InvalidateRect(v, 0, 0); return 0; }
        held[w & 255] = latched[w & 255] = 1;
        return 0;
    case WM_KEYUP: case WM_SYSKEYUP: held[w & 255] = 0; return 0;
    case WM_CONTEXTMENU: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (p.x == -1 && p.y == -1) { p.x = p.y = 8; ClientToScreen(v, &p); }      /* from the keyboard */
        menu(v, p.x, p.y); return 0;
    }
    case WM_SYSCOMMAND: if ((w & 0xFFF0) == SC_KEYMENU) return 0; break;       /* ALT does not open the window menu */
    case WM_SETFOCUS: if (!background) paused = 0; return 0;
    case WM_KILLFOCUS: ZeroMemory(held, sizeof held); if (!background) { paused = 1; InvalidateRect(v, 0, 0); } return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p; paint(BeginPaint(v, &p)); EndPaint(v, &p); return 0; }
    case WM_SETCURSOR: if (fullscreen && LOWORD(l) == HTCLIENT) { SetCursor(0); return 1; } break;
    case WM_DROPFILES: { wchar_t p[MAX_PATH]; if (DragQueryFileW((HDROP)w, 0, p, MAX_PATH)) watch(p); DragFinish((HDROP)w); return 0; }
    case WM_DESTROY: if (recording) record_stop(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(v, m, w, l);
}

static int run_test(int n, const wchar_t *path, const wchar_t *game) {
    DWORD w; HANDLE f; LARGE_INTEGER a, b, q;
    if (game && !watch(game)) return 2;
    QueryPerformanceFrequency(&q); QueryPerformanceCounter(&a);
    while (n-- > 0) { if (watching) track_frame(); nx_frame(); }
    QueryPerformanceCounter(&b);
    f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 1;
    a.QuadPart = (b.QuadPart - a.QuadPart) * 1000000 / q.QuadPart;
    WriteFile(f, nx_pixels(), NX_W * NX_H * 4, &w, 0); WriteFile(f, &a, 8, &w, 0);
    CloseHandle(f);
    return 0;
}

static int run_look(int n, int f, int w, int h, const wchar_t *path) {
    DWORD k; HANDLE o; LARGE_INTEGER a, b, q;
    if (f < 0 || f >= FILTERS || w < 1 || h < 1) return 2;
    while (n-- > 0) nx_frame();
    if (!filter_tables(f, w, h)) return 3;
    filter_apply(screen_px());                  /* once to warm up the memory, then timed as in a game */
    QueryPerformanceFrequency(&q); QueryPerformanceCounter(&a);
    filter_apply(screen_px());
    QueryPerformanceCounter(&b);
    o = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (o == INVALID_HANDLE_VALUE) return 1;
    a.QuadPart = (b.QuadPart - a.QuadPart) * 1000000 / q.QuadPart;
    WriteFile(o, filtered, w * h * 4, &k, 0); WriteFile(o, &a, 8, &k, 0);
    CloseHandle(o);
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show) {
    WNDCLASSW c = {0}; MSG m; HMODULE x; RECT r = {0, 0, NX_W, NX_H}, work; int argc, e, i; LARGE_INTEGER freq, now, due;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    (void)prev; (void)cmdline;
    if (!load_package() || !start_game()) { MessageBoxW(0, L"There is no game inside this program.", L"NXED", MB_ICONERROR); return 1; }
    rom_crc = crc32(package, footer.rom_len);
    if ((argc == 4 || argc == 5) && (!lstrcmpW(argv[1], L"--test") || !lstrcmpW(argv[1], L"--prueba"))) return run_test(_wtoi(argv[2]), argv[3], argc == 5 ? argv[4] : 0);
    if ((argc == 7 || argc == 8) && !lstrcmpW(argv[1], L"--look")) { if (argc == 8) set_border(0); return run_look(_wtoi(argv[2]), _wtoi(argv[3]), _wtoi(argv[4]), _wtoi(argv[5]), argv[6]); }
    background = argc > 1 && (!lstrcmpW(argv[1], L"--background") || !lstrcmpW(argv[1], L"--fondo"));
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    MultiByteToWideChar(CP_UTF8, 0, footer.title, -1, title_w, 80);
    prepare_save(); filter_load(); settings_load();
    x = LoadLibraryW(L"xinput1_4.dll");
    if (x) xinput = (DWORD (WINAPI *)(DWORD, XINPUT_STATE *))GetProcAddress(x, "XInputGetState");
    c.lpfnWndProc = proc; c.hInstance = inst; c.lpszClassName = L"NXED"; c.hCursor = LoadCursor(0, IDC_ARROW); c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassW(&c);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    e = min((work.right - work.left) * 8 / 10 / NX_W, (work.bottom - work.top) * 8 / 10 / NX_H); if (e < 1) e = 1;
    r.right *= e; r.bottom *= e;
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, 0);
    r.right -= r.left; r.bottom -= r.top;
    window = CreateWindowExW(background ? WS_EX_NOACTIVATE : 0, L"NXED", title_w, WS_OVERLAPPEDWINDOW, work.left + (work.right - work.left - r.right) / 2, work.top + (work.bottom - work.top - r.bottom) / 2,
                             r.right, r.bottom, 0, 0, inst, 0);
    DragAcceptFiles(window, TRUE);
    if (argc == 2 && argv[1][0] != '-') watch(argv[1]);
    if (background) { SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW); } else ShowWindow(window, show);
    QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&due);
    timeBeginPeriod(1);
    for (;;) {
        int queued, done = 0, synced;
        LONGLONG period;
        while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) goto quit; TranslateMessage(&m); DispatchMessageW(&m); }
        if (paused || help) { WaitMessage(); QueryPerformanceCounter(&due); continue; }
        synced = wait_vblank();
        if (!synced) MsgWaitForMultipleObjects(0, 0, 0, 2, QS_ALLINPUT);
        QueryPerformanceCounter(&now);
        period = (LONGLONG)(freq.QuadPart / nx_fps());
        if (now.QuadPart - due.QuadPart > freq.QuadPart / 5) due = now;           /* after a stop */
        /* the game's frames go by the clock, at a steady pace; the sound only nudges it, one frame now and then, when the queue
           runs low or too long (the sound card's clock and this one drift a little) */
        for (i = 0; i < 4 && now.QuadPart >= due.QuadPart; i++) {
            read_input(); track_frame(); nx_frame(); done++;
            audio_push(nx_audio(), nx_audio_count());
            due.QuadPart += period;
        }
        queued = audio_queued();
        if (queued >= 0) {                      /* by the least queued in each second, so one frame of sound up or down is not chased */
            static int least = 1 << 30; static LONGLONG since;
            if (queued < least) least = queued;
            if ((queued < NX_RATE * 5 / 1000 || (now.QuadPart - since > freq.QuadPart && least < NX_RATE * 10 / 1000)) && done < 4) {
                read_input(); track_frame(); nx_frame(); done++;            /* about to run dry */
                audio_push(nx_audio(), nx_audio_count());
                least = 1 << 30; since = now.QuadPart;
            } else if (now.QuadPart - since > freq.QuadPart) {
                if (least > NX_RATE * 45 / 1000) due.QuadPart += period;   /* too much sound waiting: a frame later */
                least = 1 << 30; since = now.QuadPart;
            }
        }
        if (done) { HDC dc = GetDC(window); paint(dc); ReleaseDC(window, dc); }
    }
quit:
    audio_close();
    return 0;
}
