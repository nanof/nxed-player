/* main.c - reproductor para Windows: ventana (GDI), sonido (WASAPI), teclado y mando (XInput). Sin dependencias.
   El juego va pegado al final del propio .exe (empaqueta.py): ROM, .nex y un pie de 256 bytes.

   Pruebas, sin ventana:  juego.exe --prueba FOTOGRAMAS salida.bin [partida.nxr]   (deja los pixeles RGBA del ultimo)
   Ventana al fondo, sin foco ni pausa:  juego.exe --fondo
   Ver una partida grabada:  juego.exe partida.nxr, o arrastrarla a la ventana; F2 graba una (Documentos\NXED) */
#define COBJMACROS
#define INITGUID
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <timeapi.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <xinput.h>
#include <stdio.h>
#include "../core/next.h"

/* WASAPI desde C: estos identificadores no vienen en ninguna .lib */
static const GUID id_enumerador = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID id_ienumerador = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID id_icliente = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const GUID id_isalida = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};

/* --- el paquete --- */
#pragma pack(push, 1)
typedef struct {
    char magic[16];                     /* "NXED-PACK-1" */
    uint32_t nex_len, rom_len, nex_crc;
    char id[32], title[64];             /* UTF-8 */
    uint8_t pad[8];                     /* izquierda, derecha, arriba, abajo, fuego, inicio, segundo boton, segunda tecla de inicio: fila << 4 | bit; $FF = ninguna */
    uint8_t libre[124];
} Paquete;
#pragma pack(pop)

static Paquete pie;
static uint8_t *paquete;                /* ROM y .nex */
static wchar_t titulo[80], fichero_partida[MAX_PATH];
static HWND ventana;
static int completa, al_fondo, en_pausa, rellenar;
static WINDOWPLACEMENT antes = {sizeof(WINDOWPLACEMENT)};
static wchar_t aviso[64]; static DWORD aviso_hasta;

static int carga_paquete(void) {
    wchar_t path[MAX_PATH]; HANDLE f; LARGE_INTEGER n, o; DWORD r, total;
    GetModuleFileNameW(0, path, MAX_PATH);
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    GetFileSizeEx(f, &n);
    o.QuadPart = n.QuadPart - (LONGLONG)sizeof pie;
    SetFilePointerEx(f, o, 0, FILE_BEGIN);
    if (!ReadFile(f, &pie, sizeof pie, &r, 0) || r != sizeof pie || memcmp(pie.magic, "NXED-PACK-1", 12) || pie.rom_len != 16384 || pie.nex_len > 4u << 20) { CloseHandle(f); return 0; }
    total = pie.rom_len + pie.nex_len;
    paquete = HeapAlloc(GetProcessHeap(), 0, total);
    o.QuadPart -= total;
    SetFilePointerEx(f, o, 0, FILE_BEGIN);
    r = 0; ReadFile(f, paquete, total, &r, 0);
    CloseHandle(f);
    return r == total;
}
static int arranca(void) { nx_set_rom(paquete); return nx_load(paquete + pie.rom_len, pie.nex_len) == 0; }

/* --- partida guardada: un fichero por juego en la carpeta del usuario --- */
static void di(const wchar_t *t) { lstrcpynW(aviso, t, 64); aviso_hasta = GetTickCount() + 1500; }
static void prepara_partida(void) {
    wchar_t dir[MAX_PATH], id[40];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH - 80)) return;
    lstrcatW(dir, L"\\NXED"); CreateDirectoryW(dir, 0);
    MultiByteToWideChar(CP_UTF8, 0, pie.id, -1, id, 40);
    wsprintfW(fichero_partida, L"%s\\%s.sav", dir, id);
}
static void guarda(void) {
    uint32_t cab[4] = {0x3156534E, pie.nex_crc, nx_state_size(), 0}; DWORD w; BOOL ok;
    HANDLE f = CreateFileW(fichero_partida, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { di(L"Could not save"); return; }
    ok = WriteFile(f, cab, sizeof cab, &w, 0) && WriteFile(f, nx_state(), cab[2], &w, 0) && w == cab[2];
    CloseHandle(f); di(ok ? L"Game saved" : L"Could not save");
}
static void carga(void) {
    uint32_t cab[4] = {0}; DWORD r = 0; uint8_t *tmp; uint32_t n = nx_state_size();
    HANDLE f = CreateFileW(fichero_partida, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { di(L"No saved game"); return; }
    tmp = HeapAlloc(GetProcessHeap(), 0, n);
    ReadFile(f, cab, sizeof cab, &r, 0);
    if (cab[0] == 0x3156534E && cab[1] == pie.nex_crc && cab[2] == n && ReadFile(f, tmp, n, &r, 0) && r == n) { memcpy(nx_state(), tmp, n); di(L"Game loaded"); }
    else di(L"Saved with another version");
    HeapFree(GetProcessHeap(), 0, tmp); CloseHandle(f);
}

/* --- pistas: la entrada de cada fotograma desde que arranca el juego, que repite la misma partida (Track en harness/harness.py) --- */
static uint8_t entrada[9];                      /* la de este fotograma: 8 filas (bit a 1 = pulsada) y el joystick Kempston */
static uint8_t *pista; static uint32_t pista_n, pista_cap, pista_pos, rom_crc;
static int grabando, viendo;
static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t c = 0xFFFFFFFF; int k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320 & (0u - (c & 1))); }
    return ~c;
}
static int pista_sitio(uint32_t n) {
    uint8_t *q;
    if (n <= pista_cap) return 1;
    n = n < 3000 * 9 ? 3000 * 9 : n * 2;
    q = pista ? HeapReAlloc(GetProcessHeap(), 0, pista, n) : HeapAlloc(GetProcessHeap(), 0, n);
    if (!q) return 0;
    pista = q; pista_cap = n;
    return 1;
}
static void graba(void) {                       /* F2: desde el principio del juego */
    arranca(); viendo = 0; grabando = 1; pista_n = 0;
    di(L"Recording from the start (F2 to stop)");
}
static void graba_para(void) {
    static const char magia[16] = "NXED-TRACK-1";
    wchar_t dir[MAX_PATH], path[MAX_PATH], id[40], *nombre; SYSTEMTIME t; HANDLE f; DWORD w; BOOL ok; uint32_t i, k, runs = 0, cab[4];
    uint8_t reg[11];
    grabando = 0;
    if (!pista_n) return;
    if (FAILED(SHGetFolderPathW(0, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, 0, 0, dir))) { di(L"Could not save the recording"); return; }
    lstrcatW(dir, L"\\NXED"); CreateDirectoryW(dir, 0);
    MultiByteToWideChar(CP_UTF8, 0, pie.id, -1, id, 40);
    GetLocalTime(&t);
    wsprintfW(path, L"%s\\%s-%04d%02d%02d-%02d%02d%02d.nxr", dir, id, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) { di(L"Could not save the recording"); return; }
    for (i = 0; i < pista_n; i += k, runs++)
        for (k = 1; i + k < pista_n && k < 65535 && !memcmp(pista + 9 * (i + k), pista + 9 * i, 9); k++) ;
    cab[0] = pie.nex_crc; cab[1] = rom_crc; cab[2] = pista_n; cab[3] = runs;
    ok = WriteFile(f, magia, 16, &w, 0) && WriteFile(f, cab, sizeof cab, &w, 0);
    for (i = 0; ok && i < pista_n; i += k) {
        for (k = 1; i + k < pista_n && k < 65535 && !memcmp(pista + 9 * (i + k), pista + 9 * i, 9); k++) ;
        reg[0] = (uint8_t)k; reg[1] = (uint8_t)(k >> 8); memcpy(reg + 2, pista + 9 * i, 9);
        ok = WriteFile(f, reg, 11, &w, 0);
    }
    CloseHandle(f);
    nombre = path + lstrlenW(dir) + 1;
    if (ok) { wsprintfW(aviso, L"Saved: Documents\\NXED\\%.40s", nombre); aviso_hasta = GetTickCount() + 4000; } else di(L"Could not save the recording");
}
static int ver(const wchar_t *path) {           /* una partida grabada: desde el principio del juego; guarda la que se este grabando */
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); LARGE_INTEGER n; DWORD r = 0;
    uint8_t *d; uint32_t cab[4], i, k, at;
    if (grabando) graba_para();                 /* la grabacion y la pista que se ve comparten memoria */
    if (f == INVALID_HANDLE_VALUE) { di(L"Cannot open the recording"); return 0; }
    GetFileSizeEx(f, &n);
    if (n.QuadPart < 32 || n.QuadPart > 64u << 20) { CloseHandle(f); di(L"This is not an NXED recording"); return 0; }
    d = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n.QuadPart);
    ReadFile(f, d, (DWORD)n.QuadPart, &r, 0); CloseHandle(f);
    memcpy(cab, d + 16, sizeof cab);
    if (r != n.QuadPart || memcmp(d, "NXED-TRACK-1\0\0\0\0", 16) || 32 + 11ull * cab[3] > r) { HeapFree(GetProcessHeap(), 0, d); di(L"This is not an NXED recording"); return 0; }
    if (cab[0] != pie.nex_crc || cab[1] != rom_crc) { HeapFree(GetProcessHeap(), 0, d); di(L"Recorded with another version"); return 0; }
    if (!pista_sitio(cab[2] * 9)) { HeapFree(GetProcessHeap(), 0, d); return 0; }
    for (i = 0, at = 32, pista_n = 0; i < cab[3]; i++, at += 11)
        for (k = d[at] | d[at + 1] << 8; k-- && pista_n < cab[2]; pista_n++) memcpy(pista + 9 * pista_n, d + at + 2, 9);
    HeapFree(GetProcessHeap(), 0, d);
    arranca(); viendo = 1; pista_pos = 0;
    di(L"Watching the recording: any key to take over");
    return 1;
}
static void pista_fotograma(void) {             /* despues de entradas(), antes de nx_frame() */
    int r, b;
    if (viendo) {
        if (pista_pos >= pista_n) { viendo = 0; di(L"End of the recording"); return; }
        memcpy(entrada, pista + 9 * pista_pos++, 9);
        nx_keys_clear();
        for (r = 0; r < 8; r++) for (b = 0; b < 5; b++) if (entrada[r] >> b & 1) nx_key(r, b, 1);
        nx_joy(entrada[8]);
    } else if (grabando && pista_sitio((pista_n + 1) * 9)) memcpy(pista + 9 * pista_n++, entrada, 9);
}

/* --- teclado y mando --- */
static uint8_t pulsada[256], latente[256];      /* latente: pulsada desde el ultimo fotograma, para no perder toques cortos */
static void pulsa(int r, int b) { entrada[r & 7] |= (uint8_t)(1 << b); nx_key(r, b, 1); }
static void tecla(int rb) { if (rb != 0xFF) pulsa(rb >> 4, rb & 15); }
static DWORD (WINAPI *xinput)(DWORD, XINPUT_STATE *);
static void entradas(void) {
    static const char *filas[8] = {"\x10ZXCV", "ASDFG", "QWERT", "12345", "09876", "POIUY", "\x0DLKJH", " \x11MNB"};
    int r, b, k, joy = 0, dos = 0, start = 0; static int sin_mando, desde = -1;
    nx_keys_clear(); ZeroMemory(entrada, sizeof entrada);
    for (r = 0; r < 8; r++) for (b = 0; b < 5; b++) { k = (uint8_t)filas[r][b]; if (pulsada[k] || latente[k]) pulsa(r, b); }
#define K(v) (pulsada[v] || latente[v])
    if (K(VK_TAB)) pulsa(7, 1);                             /* el cambio original / Next, mas a mano */
    if (K(VK_BACK)) { pulsa(0, 0); pulsa(4, 0); }       /* CAPS + 0 = DELETE */
    if (K(VK_LEFT)) joy |= 2;
    if (K(VK_RIGHT)) joy |= 1;
    if (K(VK_UP)) joy |= 8;
    if (K(VK_DOWN)) joy |= 4;
    for (k = 0; k < 256; k++) latente[k] = 0;
    if (xinput && --sin_mando < 0) {
        XINPUT_STATE s;
        if (xinput(0, &s) == ERROR_SUCCESS) {
            WORD w = s.Gamepad.wButtons;
            sin_mando = 0;
            if ((w & XINPUT_GAMEPAD_DPAD_LEFT) || s.Gamepad.sThumbLX < -12000) joy |= 2;
            if ((w & XINPUT_GAMEPAD_DPAD_RIGHT) || s.Gamepad.sThumbLX > 12000) joy |= 1;
            if ((w & XINPUT_GAMEPAD_DPAD_UP) || s.Gamepad.sThumbLY > 16000) joy |= 8;
            if ((w & XINPUT_GAMEPAD_DPAD_DOWN) || s.Gamepad.sThumbLY < -16000) joy |= 4;
            if (w & (XINPUT_GAMEPAD_A | (pie.pad[6] == 0xFF ? XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X : 0))) joy |= 16;
            dos = w & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X);
            start = w & XINPUT_GAMEPAD_START;
            if (w & XINPUT_GAMEPAD_Y) pulsa(7, 1);
        } else sin_mando = 100;                 /* preguntar por un mando que no esta es lento */
    }
    if (joy & 2) tecla(pie.pad[0]);
    if (joy & 1) tecla(pie.pad[1]);
    if (joy & 8) tecla(pie.pad[2]);
    if (joy & 4) tecla(pie.pad[3]);
    if (joy & 16) tecla(pie.pad[4]);
    if (dos) tecla(pie.pad[6]);
    if (start && pie.pad[7] == 0xFF) tecla(pie.pad[5]);
    else if (start && desde < 0) desde = 0;                     /* dos teclas de inicio: la segunda, doce fotogramas despues */
    if (desde >= 0) {
        if (desde < 6) tecla(pie.pad[5]);
        if (desde >= 12) tecla(pie.pad[7]);
        if (desde < 17) desde++; else if (!start) desde = -1;
    }
    entrada[8] = (uint8_t)joy;
    nx_joy(joy);
}

/* --- sonido: WASAPI compartido; la cantidad de sonido en cola marca el ritmo del juego --- */
static IAudioClient *cliente; static IAudioRenderClient *salida; static UINT32 cola_max;
static int audio_abre(void) {
    IMMDeviceEnumerator *e = 0; IMMDevice *d = 0; HRESULT h;
    WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, NX_RATE, NX_RATE * 4, 4, 16, 0};
    h = CoCreateInstance(&id_enumerador, 0, CLSCTX_ALL, &id_ienumerador, (void **)&e);
    if (FAILED(h)) return 0;
    h = IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eConsole, &d);
    IMMDeviceEnumerator_Release(e);
    if (FAILED(h)) return 0;
    h = IMMDevice_Activate(d, &id_icliente, CLSCTX_ALL, 0, (void **)&cliente);
    IMMDevice_Release(d);
    if (FAILED(h)) { cliente = 0; return 0; }
    h = IAudioClient_Initialize(cliente, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0, &f, 0);
    if (SUCCEEDED(h)) h = IAudioClient_GetBufferSize(cliente, &cola_max);
    if (SUCCEEDED(h)) h = IAudioClient_GetService(cliente, &id_isalida, (void **)&salida);
    if (SUCCEEDED(h)) h = IAudioClient_Start(cliente);
    if (FAILED(h)) { IAudioClient_Release(cliente); cliente = 0; salida = 0; return 0; }
    return 1;
}
static void audio_cierra(void) {
    if (salida) IAudioRenderClient_Release(salida);
    if (cliente) { IAudioClient_Stop(cliente); IAudioClient_Release(cliente); }
    salida = 0; cliente = 0;
}
static int audio_cola(void) {                   /* muestras en cola, o -1 si no hay sonido; lo intenta abrir cada 2 s */
    static DWORD otra; UINT32 n;
    if (!cliente && GetTickCount() - otra > 2000) { otra = GetTickCount(); audio_abre(); }
    if (!cliente) return -1;
    if (FAILED(IAudioClient_GetCurrentPadding(cliente, &n))) { audio_cierra(); return -1; }     /* han quitado los altavoces */
    return (int)n;
}
static void audio_echa(const int16_t *p, int n) {
    BYTE *b; int c = audio_cola();
    if (c < 0) return;
    if (n > (int)cola_max - c) n = (int)cola_max - c;
    if (n > 0 && SUCCEEDED(IAudioRenderClient_GetBuffer(salida, n, &b))) { if (al_fondo) memset(b, 0, n * 4); else memcpy(b, p, n * 4); IAudioRenderClient_ReleaseBuffer(salida, n, 0); }
}

/* --- ventana --- */
static void pinta(HDC dc) {
    static struct { BITMAPINFOHEADER h; DWORD m[3]; } bi = {{sizeof(BITMAPINFOHEADER), NX_W, -NX_H, 1, 32, BI_BITFIELDS}, {0xFF, 0xFF00, 0xFF0000}};
    RECT r; int w, h, e, dw, dh, x, y;
    GetClientRect(ventana, &r); w = r.right; h = r.bottom;
    e = min(w / NX_W, h / NX_H);
    if (e < 1 || rellenar) { dw = min(w, h * NX_W / NX_H); dh = dw * NX_H / NX_W; } else { dw = NX_W * e; dh = NX_H * e; }
    x = (w - dw) / 2; y = (h - dh) / 2;
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, x, y, dw, dh, 0, 0, NX_W, NX_H, nx_pixels(), (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    if (y > 0) { PatBlt(dc, 0, 0, w, y, BLACKNESS); PatBlt(dc, 0, y + dh, w, h - y - dh, BLACKNESS); }
    if (x > 0) { PatBlt(dc, 0, y, x, dh, BLACKNESS); PatBlt(dc, x + dw, y, w - x - dw, dh, BLACKNESS); }
    if (grabando) {
        RECT c = {x + 8, y + 8, x + 200, y + 40};
        static HFONT rec;
        if (!rec) rec = CreateFontW(-20, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
        SelectObject(dc, rec); SetTextColor(dc, RGB(255, 48, 48)); SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, L"\x25CF REC", -1, &c, DT_LEFT | DT_SINGLELINE | DT_TOP);
        SetBkMode(dc, OPAQUE);
    }
    if (en_pausa || GetTickCount() < aviso_hasta) {
        const wchar_t *t = en_pausa ? L"PAUSED" : aviso; RECT c = {0, y + 8, w, y + 48};
        static HFONT fuente;
        if (!fuente) fuente = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, L"Segoe UI");
        SelectObject(dc, fuente); SetTextColor(dc, RGB(255, 255, 255)); SetBkColor(dc, 0);
        DrawTextW(dc, t, -1, &c, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }
}
static void pantalla_completa(void) {
    LONG_PTR s = GetWindowLongPtrW(ventana, GWL_STYLE);
    if (!completa) {
        MONITORINFO m = {sizeof m};
        GetWindowPlacement(ventana, &antes);
        GetMonitorInfoW(MonitorFromWindow(ventana, MONITOR_DEFAULTTONEAREST), &m);
        SetWindowLongPtrW(ventana, GWL_STYLE, s & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(ventana, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left, m.rcMonitor.bottom - m.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(ventana, GWL_STYLE, s | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(ventana, &antes);
        SetWindowPos(ventana, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    completa = !completa;
}
static LRESULT CALLBACK proc(HWND v, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (w == VK_F4 && m == WM_SYSKEYDOWN) break;
        if (l & 1 << 30) return 0;              /* repeticion */
        if (w == VK_F11 || (w == VK_RETURN && m == WM_SYSKEYDOWN)) { pantalla_completa(); return 0; }
        if (w == VK_ESCAPE) { if (completa) pantalla_completa(); return 0; }
        if (w == VK_F5) { guarda(); return 0; }
        if (w == VK_F9) { if (grabando) graba_para(); viendo = 0; carga(); return 0; }       /* una grabacion va desde el principio */
        if (w == VK_F8) { rellenar = !rellenar; return 0; }
        if (w == VK_F12) { if (grabando) graba_para(); viendo = 0; arranca(); di(L"Restarted"); return 0; }
        if (w == VK_F2) { if (grabando) graba_para(); else graba(); return 0; }
        if (viendo && w != VK_PAUSE) { viendo = 0; di(L"Your turn"); }
        if (w == VK_PAUSE) { en_pausa = !en_pausa; InvalidateRect(v, 0, 0); return 0; }
        pulsada[w & 255] = latente[w & 255] = 1;
        return 0;
    case WM_KEYUP: case WM_SYSKEYUP: pulsada[w & 255] = 0; return 0;
    case WM_SYSCOMMAND: if ((w & 0xFFF0) == SC_KEYMENU) return 0; break;       /* ALT no abre el menu de la ventana */
    case WM_SETFOCUS: if (!al_fondo) en_pausa = 0; return 0;
    case WM_KILLFOCUS: ZeroMemory(pulsada, sizeof pulsada); if (!al_fondo) { en_pausa = 1; InvalidateRect(v, 0, 0); } return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p; pinta(BeginPaint(v, &p)); EndPaint(v, &p); return 0; }
    case WM_SETCURSOR: if (completa && LOWORD(l) == HTCLIENT) { SetCursor(0); return 1; } break;
    case WM_DROPFILES: { wchar_t p[MAX_PATH]; if (DragQueryFileW((HDROP)w, 0, p, MAX_PATH)) ver(p); DragFinish((HDROP)w); return 0; }
    case WM_DESTROY: if (grabando) graba_para(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(v, m, w, l);
}

static int prueba(int n, const wchar_t *path, const wchar_t *partida) {
    DWORD w; HANDLE f; LARGE_INTEGER a, b, q;
    if (partida && !ver(partida)) return 2;
    QueryPerformanceFrequency(&q); QueryPerformanceCounter(&a);
    while (n-- > 0) { if (viendo) pista_fotograma(); nx_frame(); }
    QueryPerformanceCounter(&b);
    f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 1;
    a.QuadPart = (b.QuadPart - a.QuadPart) * 1000000 / q.QuadPart;
    WriteFile(f, nx_pixels(), NX_W * NX_H * 4, &w, 0); WriteFile(f, &a, 8, &w, 0);
    CloseHandle(f);
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR linea, int muestra) {
    WNDCLASSW c = {0}; MSG m; HMODULE x; RECT r = {0, 0, NX_W, NX_H}, zona; int argc, e, i; LARGE_INTEGER frec, ya, toca;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    (void)prev; (void)linea;
    if (!carga_paquete() || !arranca()) { MessageBoxW(0, L"There is no game inside this program.", L"NXED", MB_ICONERROR); return 1; }
    rom_crc = crc32(paquete, pie.rom_len);
    if ((argc == 4 || argc == 5) && !lstrcmpW(argv[1], L"--prueba")) return prueba(_wtoi(argv[2]), argv[3], argc == 5 ? argv[4] : 0);
    al_fondo = argc > 1 && !lstrcmpW(argv[1], L"--fondo");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    MultiByteToWideChar(CP_UTF8, 0, pie.title, -1, titulo, 80);
    prepara_partida();
    x = LoadLibraryW(L"xinput1_4.dll");
    if (x) xinput = (DWORD (WINAPI *)(DWORD, XINPUT_STATE *))GetProcAddress(x, "XInputGetState");
    c.lpfnWndProc = proc; c.hInstance = inst; c.lpszClassName = L"NXED"; c.hCursor = LoadCursor(0, IDC_ARROW); c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassW(&c);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &zona, 0);
    e = min((zona.right - zona.left) * 8 / 10 / NX_W, (zona.bottom - zona.top) * 8 / 10 / NX_H); if (e < 1) e = 1;
    r.right *= e; r.bottom *= e;
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, 0);
    r.right -= r.left; r.bottom -= r.top;
    ventana = CreateWindowExW(al_fondo ? WS_EX_NOACTIVATE : 0, L"NXED", titulo, WS_OVERLAPPEDWINDOW, zona.left + (zona.right - zona.left - r.right) / 2, zona.top + (zona.bottom - zona.top - r.bottom) / 2,
                              r.right, r.bottom, 0, 0, inst, 0);
    DragAcceptFiles(ventana, TRUE);
    if (argc == 2 && argv[1][0] != '-') ver(argv[1]);
    if (al_fondo) { SetWindowPos(ventana, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW); } else ShowWindow(ventana, muestra);
    QueryPerformanceFrequency(&frec); QueryPerformanceCounter(&toca);
    timeBeginPeriod(1);
    for (;;) {
        int cola, hechos = 0;
        while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { if (m.message == WM_QUIT) goto fin; TranslateMessage(&m); DispatchMessageW(&m); }
        if (en_pausa) { WaitMessage(); QueryPerformanceCounter(&toca); continue; }
        for (i = 0; i < 4; i++) {
            cola = audio_cola();
            QueryPerformanceCounter(&ya);
            if (cola >= 0 ? cola >= NX_RATE * 45 / 1000 : ya.QuadPart < toca.QuadPart) break;
            entradas(); pista_fotograma(); nx_frame(); hechos++;
            audio_echa(nx_audio(), nx_audio_count());
            toca.QuadPart += (LONGLONG)(frec.QuadPart / nx_fps());
            if (ya.QuadPart - toca.QuadPart > frec.QuadPart / 5) toca = ya;
        }
        if (hechos) { HDC dc = GetDC(ventana); pinta(dc); ReleaseDC(ventana, dc); }
        MsgWaitForMultipleObjects(0, 0, 0, 2, QS_ALLINPUT);
    }
fin:
    audio_cierra();
    return 0;
}
