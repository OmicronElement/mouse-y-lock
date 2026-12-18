/*
 * dinput.dll proxy for Star Wars: Shadows of the Empire.
 *
 * Shadows.exe imports DirectInputCreateA and reads the mouse like a joystick.
 * This DLL sits beside Shadows.exe, loads the real system dinput.dll, and
 * zeroes the mouse Y axis while the lock is on.
 *
 * F8 toggles the lock. It starts off, so menus keep normal mouse movement.
 * Holding left Shift lets Y through without turning the lock off.
 * F9 opens a console cheat menu. Up and down move, F10 confirms.
 * A short beep marks each toggle. dinput_ylock.log is written next to this DLL.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stddef.h>

#define KIND_DI 1
#define KIND_DEV 2
#define MAX_WRAPS 64
#define MAX_Y 8
#define VT_COUNT 48

#define DIDF_RELAXIS 0x00000002
#define DIDFT_NODATA 0x00000080
#define DIPH_DEVICE 0
#define DIPROP_AXISMODE_ID 2
#define DIPROPAXISMODE_ABS 0

#define HOTKEY_F8 0x77
#define HOTKEY_F9 0x78
#define VK_LSHIFT_KEY 0xA0

typedef struct DIOBJECTDATAFORMAT {
    const GUID* pguid;
    DWORD dwOfs;
    DWORD dwType;
    DWORD dwFlags;
} DIOBJECTDATAFORMAT;

typedef struct DIDATAFORMAT {
    DWORD dwSize;
    DWORD dwObjSize;
    DWORD dwFlags;
    DWORD dwDataSize;
    DWORD dwNumObjs;
    DIOBJECTDATAFORMAT* rgodf;
} DIDATAFORMAT;

typedef struct DIDEVICEINSTANCEA {
    DWORD dwSize;
    GUID guidInstance;
    GUID guidProduct;
    DWORD dwDevType;
    char tszInstanceName[260];
    char tszProductName[260];
    GUID guidFFDriver;
    WORD wUsagePage;
    WORD wUsage;
} DIDEVICEINSTANCEA;

typedef struct DIPROPDWORD {
    DWORD dwSize;
    DWORD dwHeaderSize;
    DWORD dwObj;
    DWORD dwHow;
    DWORD dwData;
} DIPROPDWORD;

typedef struct DevCtx DevCtx;
typedef struct Wrap Wrap;

struct DevCtx {
    LONG refs;
    int is_mouse;
    int axis_mode; /* -1 unknown, 0 absolute, 1 relative */
    int querying;
    int have_hold;
    int y_count;
    DWORD y_ofs[MAX_Y];
    LONG hold[MAX_Y];
};

struct Wrap {
    void** vtbl;
    void* real;
    LONG refs;
    int kind;
    DevCtx* ctx;
};

typedef char wrap_real_offset_ok[(offsetof(Wrap, real) == 4) ? 1 : -1];

typedef HRESULT(WINAPI* Fn_QI)(void* self, const GUID* iid, void** out);
typedef ULONG(WINAPI* Fn_AddRef)(void* self);
typedef ULONG(WINAPI* Fn_Release)(void* self);
typedef HRESULT(WINAPI* Fn_CreateDevice)(void* self, const GUID* guid, void** out, void* unk);
typedef HRESULT(WINAPI* Fn_CreateDeviceEx)(void* self, const GUID* guid, const GUID* iid, void** out, void* unk);
typedef HRESULT(WINAPI* Fn_GetDeviceState)(void* self, DWORD cb, void* data);
typedef HRESULT(WINAPI* Fn_GetDeviceData)(void* self, DWORD cb_obj, void* data, DWORD* inout, DWORD flags);
typedef HRESULT(WINAPI* Fn_SetDataFormat)(void* self, const DIDATAFORMAT* fmt);
typedef HRESULT(WINAPI* Fn_GetDeviceInfo)(void* self, DIDEVICEINSTANCEA* info);
typedef HRESULT(WINAPI* Fn_GetProperty)(void* self, const GUID* prop, DIPROPDWORD* hdr);
typedef HRESULT(WINAPI* Fn_SetProperty)(void* self, const GUID* prop, void* hdr);
typedef HRESULT(WINAPI* Fn_DICreateA)(HINSTANCE inst, DWORD ver, void** out, void* unk);
typedef HRESULT(WINAPI* Fn_DICreateW)(HINSTANCE inst, DWORD ver, void** out, void* unk);
typedef HRESULT(WINAPI* Fn_DICreateEx)(HINSTANCE inst, DWORD ver, const GUID* iid, void** out, void* unk);
typedef HRESULT(WINAPI* Fn_Class)(const GUID* a, const GUID* b, void** out);
typedef HRESULT(WINAPI* Fn_NoArg)(void);

static const GUID GUID_SysMouse = {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_SysMouseEm = {0x6F1D2B80, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_SysMouseEm2 = {0x6F1D2B81, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_YAxis = {0xA36D02E1, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_XAxis = {0xA36D02E0, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_RyAxis = {0xA36D02F5, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};

static HMODULE g_self;
static HMODULE g_real;
static Fn_DICreateA g_create_a;
static Fn_DICreateW g_create_w;
static Fn_DICreateEx g_create_ex;
static Fn_Class g_class_object;
static Fn_NoArg g_can_unload;
static Fn_NoArg g_reg_server;
static Fn_NoArg g_unreg_server;

static CRITICAL_SECTION g_map_cs;
static CRITICAL_SECTION g_key_cs;
static CRITICAL_SECTION g_log_cs;
static int g_inited;
static volatile LONG g_lock;
static int g_prev_f8;
static int g_prev_f9;
/* -1: read the keyboard. 0/1: forced for the self-test. */
static int g_shift_force = -1;
static int g_logged_filter;
static char g_log_path[MAX_PATH];

static BYTE* g_thunk_mem;
static void* g_di_vt[VT_COUNT];
static void* g_dev_vt[VT_COUNT];

static struct {
    void* real;
    Wrap* wrap;
} g_map[MAX_WRAPS];

static void logf(const char* fmt, ...);
static Wrap* create_wrap(void* real, int kind, DevCtx* shared);

static void** real_vt(void* real) {
    return *(void***)real;
}

static int guid_eq(const GUID* a, const GUID* b) {
    const BYTE* pa;
    const BYTE* pb;
    int i;
    if (!a || !b) {
        return 0;
    }
    pa = (const BYTE*)a;
    pb = (const BYTE*)b;
    for (i = 0; i < 16; i++) {
        if (pa[i] != pb[i]) {
            return 0;
        }
    }
    return 1;
}

static int is_sys_mouse(const GUID* guid) {
    return guid_eq(guid, &GUID_SysMouse) || guid_eq(guid, &GUID_SysMouseEm) || guid_eq(guid, &GUID_SysMouseEm2);
}

static char lower_ch(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + 32);
    }
    return c;
}

static int contains_ci(const char* hay, const char* needle) {
    int nlen;
    int hlen;
    int i;
    int j;
    if (!hay || !needle) {
        return 0;
    }
    nlen = lstrlenA(needle);
    hlen = lstrlenA(hay);
    if (nlen == 0 || nlen > hlen) {
        return 0;
    }
    for (i = 0; i <= hlen - nlen; i++) {
        for (j = 0; j < nlen; j++) {
            if (lower_ch(hay[i + j]) != lower_ch(needle[j])) {
                break;
            }
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

static int lock_on(void) {
    return g_lock != 0;
}

static int left_shift_held(void) {
    if (g_shift_force >= 0) {
        return g_shift_force;
    }
    return (GetAsyncKeyState(VK_LSHIFT_KEY) & 0x8000) != 0;
}

/* Lock is on, unless left Shift is held. */
static int y_filter_active(void) {
    return lock_on() && !left_shift_held();
}

static int focus_ok(void) {
    char buf[8];
    HWND fg;
    DWORD pid;
    if (GetEnvironmentVariableA("SOTE_YLOCK_ANYFOCUS", buf, sizeof(buf)) > 0) {
        return 1;
    }
    fg = GetForegroundWindow();
    if (!fg) {
        return 0;
    }
    pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

static void show_cheat_menu(void);
static int try_unlock_game_secrets(void);

static void poll_hotkey(void) {
    int down_f8;
    int down_f9;
    int hit;
    int hit_f9;
    int on;
    EnterCriticalSection(&g_key_cs);
    down_f8 = (GetAsyncKeyState(HOTKEY_F8) & 0x8000) != 0;
    down_f9 = (GetAsyncKeyState(HOTKEY_F9) & 0x8000) != 0;
    hit = down_f8 && !g_prev_f8;
    hit_f9 = down_f9 && !g_prev_f9;
    g_prev_f8 = down_f8;
    g_prev_f9 = down_f9;
    if (hit && focus_ok()) {
        g_lock ^= 1;
        on = g_lock != 0;
    } else {
        hit = 0;
        on = 0;
    }
    if (!(hit_f9 && focus_ok())) {
        hit_f9 = 0;
    }
    LeaveCriticalSection(&g_key_cs);
    if (hit) {
        MessageBeep(on ? MB_OK : MB_ICONASTERISK);
        logf("Y-axis lock %s\r\n", on ? "ON" : "OFF");
    }
    if (hit_f9) {
        show_cheat_menu();
    }
}

static void logf(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    HANDLE file;
    DWORD wrote;
    int len;
    if (!g_log_path[0]) {
        return;
    }
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    len = lstrlenA(buf);
    EnterCriticalSection(&g_log_cs);
    file = CreateFileA(
        g_log_path,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL);
    if (file != INVALID_HANDLE_VALUE) {
        WriteFile(file, buf, (DWORD)len, &wrote, NULL);
        CloseHandle(file);
    }
    LeaveCriticalSection(&g_log_cs);
}

static Wrap* map_find(void* real) {
    int i;
    for (i = 0; i < MAX_WRAPS; i++) {
        if (g_map[i].real == real && g_map[i].wrap) {
            return g_map[i].wrap;
        }
    }
    return NULL;
}

static void map_add(void* real, Wrap* wrap) {
    int i;
    for (i = 0; i < MAX_WRAPS; i++) {
        if (!g_map[i].wrap) {
            g_map[i].real = real;
            g_map[i].wrap = wrap;
            return;
        }
    }
    logf("wrap table full\r\n");
}

static void map_del(Wrap* wrap) {
    int i;
    for (i = 0; i < MAX_WRAPS; i++) {
        if (g_map[i].wrap == wrap) {
            g_map[i].real = NULL;
            g_map[i].wrap = NULL;
            return;
        }
    }
}

static void free_ctx(DevCtx* ctx) {
    if (ctx && InterlockedDecrement(&ctx->refs) == 0) {
        HeapFree(GetProcessHeap(), 0, ctx);
    }
}

static Wrap* create_wrap(void* real, int kind, DevCtx* shared) {
    Wrap* existing;
    Wrap* wrap;
    if (!real) {
        return NULL;
    }
    EnterCriticalSection(&g_map_cs);
    existing = map_find(real);
    if (existing) {
        existing->refs++;
        LeaveCriticalSection(&g_map_cs);
        return existing;
    }
    LeaveCriticalSection(&g_map_cs);

    wrap = (Wrap*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Wrap));
    if (!wrap) {
        return NULL;
    }
    wrap->vtbl = (kind == KIND_DI) ? g_di_vt : g_dev_vt;
    wrap->real = real;
    wrap->refs = 1;
    wrap->kind = kind;
    if (kind == KIND_DEV) {
        if (shared) {
            wrap->ctx = shared;
            InterlockedIncrement(&shared->refs);
        } else {
            wrap->ctx = (DevCtx*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(DevCtx));
            if (!wrap->ctx) {
                HeapFree(GetProcessHeap(), 0, wrap);
                return NULL;
            }
            wrap->ctx->refs = 1;
            wrap->ctx->axis_mode = -1;
        }
    }

    EnterCriticalSection(&g_map_cs);
    existing = map_find(real);
    if (existing) {
        existing->refs++;
        LeaveCriticalSection(&g_map_cs);
        free_ctx(wrap->ctx);
        HeapFree(GetProcessHeap(), 0, wrap);
        return existing;
    }
    map_add(real, wrap);
    LeaveCriticalSection(&g_map_cs);
    return wrap;
}

static ULONG WINAPI Wrap_AddRef(Wrap* self) {
    Fn_AddRef fn;
    LONG refs;
    fn = (Fn_AddRef)real_vt(self->real)[1];
    fn(self->real);
    EnterCriticalSection(&g_map_cs);
    refs = ++self->refs;
    LeaveCriticalSection(&g_map_cs);
    return (ULONG)refs;
}

static ULONG WINAPI Wrap_Release(Wrap* self) {
    Fn_Release fn;
    void* real;
    DevCtx* ctx;
    LONG refs;
    EnterCriticalSection(&g_map_cs);
    refs = --self->refs;
    real = self->real;
    ctx = self->ctx;
    if (refs == 0) {
        map_del(self);
    }
    LeaveCriticalSection(&g_map_cs);
    fn = (Fn_Release)real_vt(real)[2];
    fn(real);
    if (refs == 0) {
        free_ctx(ctx);
        HeapFree(GetProcessHeap(), 0, self);
    }
    return (ULONG)refs;
}

static HRESULT WINAPI Wrap_QI(Wrap* self, const GUID* iid, void** out) {
    Fn_QI fn;
    void* real_out = NULL;
    Wrap* created;
    HRESULT hr;
    if (!out) {
        return E_POINTER;
    }
    *out = NULL;
    fn = (Fn_QI)real_vt(self->real)[0];
    hr = fn(self->real, iid, &real_out);
    if (FAILED(hr) || !real_out) {
        return hr;
    }
    if (real_out == self->real) {
        EnterCriticalSection(&g_map_cs);
        self->refs++;
        LeaveCriticalSection(&g_map_cs);
        *out = self;
        return hr;
    }
    created = create_wrap(real_out, self->kind, self->ctx);
    if (!created) {
        *out = real_out;
        return hr;
    }
    *out = created;
    return hr;
}

static int type_is_mouse(DWORD dev_type) {
    BYTE lo = (BYTE)dev_type;
    return lo == 2 || lo == 0x12;
}

static void detect_mouse(Wrap* wrap, const GUID* created_as) {
    DIDEVICEINSTANCEA info;
    Fn_GetDeviceInfo fn;
    HRESULT hr;
    if (!wrap->ctx) {
        return;
    }
    if (is_sys_mouse(created_as)) {
        wrap->ctx->is_mouse = 1;
    }
    ZeroMemory(&info, sizeof(info));
    info.dwSize = sizeof(info);
    fn = (Fn_GetDeviceInfo)real_vt(wrap->real)[15];
    hr = fn(wrap->real, &info);
    if (FAILED(hr)) {
        ZeroMemory(&info, sizeof(info));
        info.dwSize = 560;
        hr = fn(wrap->real, &info);
    }
    if (SUCCEEDED(hr)) {
        info.tszInstanceName[259] = 0;
        info.tszProductName[259] = 0;
        if (type_is_mouse(info.dwDevType) || is_sys_mouse(&info.guidInstance) || is_sys_mouse(&info.guidProduct)) {
            wrap->ctx->is_mouse = 1;
        }
        if (contains_ci(info.tszInstanceName, "mouse") || contains_ci(info.tszProductName, "mouse")) {
            wrap->ctx->is_mouse = 1;
        }
        if (info.dwSize >= sizeof(info) && info.wUsagePage == 0x01 && info.wUsage == 0x02) {
            wrap->ctx->is_mouse = 1;
        }
        logf(
            "device type=%08X mouse=%d inst=\"%s\" prod=\"%s\"\r\n",
            info.dwDevType,
            wrap->ctx->is_mouse,
            info.tszInstanceName,
            info.tszProductName);
    } else {
        logf("GetDeviceInfo failed %08X mouse=%d\r\n", (unsigned)hr, wrap->ctx->is_mouse);
    }
}

static void finish_device(void** out, void* real, const GUID* guid, void* unk, HRESULT hr) {
    Wrap* wrap;
    if (!out) {
        return;
    }
    if (FAILED(hr) || !real || unk) {
        *out = real;
        return;
    }
    wrap = create_wrap(real, KIND_DEV, NULL);
    if (!wrap) {
        *out = real;
        logf("device wrap failed\r\n");
        return;
    }
    *out = wrap;
    detect_mouse(wrap, guid);
}

static HRESULT WINAPI DI_CreateDevice(Wrap* self, const GUID* guid, void** out, void* unk) {
    Fn_CreateDevice fn;
    void* real = NULL;
    HRESULT hr;
    fn = (Fn_CreateDevice)real_vt(self->real)[3];
    hr = fn(self->real, guid, out ? &real : NULL, unk);
    finish_device(out, real, guid, unk, hr);
    return hr;
}

static HRESULT WINAPI DI_CreateDeviceEx(Wrap* self, const GUID* guid, const GUID* iid, void** out, void* unk) {
    Fn_CreateDeviceEx fn;
    void* real = NULL;
    HRESULT hr;
    fn = (Fn_CreateDeviceEx)real_vt(self->real)[9];
    hr = fn(self->real, guid, iid, out ? &real : NULL, unk);
    finish_device(out, real, guid, unk, hr);
    return hr;
}

static void capture_format(DevCtx* ctx, const DIDATAFORMAT* fmt) {
    DWORD i;
    int axis_index = 0;
    DWORD fallback = 0xFFFFFFFF;
    const BYTE* objs;
    ctx->y_count = 0;
    ctx->have_hold = 0;
    ctx->axis_mode = -1;
    if (!fmt || !fmt->rgodf || fmt->dwObjSize < 16 || fmt->dwNumObjs == 0 || fmt->dwNumObjs > 128) {
        return;
    }
    objs = (const BYTE*)fmt->rgodf;
    for (i = 0; i < fmt->dwNumObjs; i++) {
        const BYTE* obj = objs + (i * fmt->dwObjSize);
        const GUID* pguid = *(const GUID* const*)obj;
        DWORD ofs = *(const DWORD*)(obj + 4);
        DWORD typ = *(const DWORD*)(obj + 8);
        int is_axis;
        if (ofs > 4096 || (typ & DIDFT_NODATA)) {
            continue;
        }
        is_axis = (typ & 0x3) != 0;
        if (pguid && guid_eq(pguid, &GUID_YAxis)) {
            if (ctx->y_count < MAX_Y) {
                ctx->y_ofs[ctx->y_count++] = ofs;
            }
        } else if (is_axis) {
            if (!pguid && axis_index == 1) {
                fallback = ofs;
            }
            axis_index++;
        }
    }
    if (ctx->y_count == 0 && fallback != 0xFFFFFFFF) {
        ctx->y_ofs[ctx->y_count++] = fallback;
    }
}

static HRESULT WINAPI Dev_SetDataFormat(Wrap* self, const DIDATAFORMAT* fmt) {
    Fn_SetDataFormat fn;
    HRESULT hr;
    int i;
    fn = (Fn_SetDataFormat)real_vt(self->real)[11];
    hr = fn(self->real, fmt);
    if (SUCCEEDED(hr) && self->ctx) {
        capture_format(self->ctx, fmt);
        logf("SetDataFormat mouse=%d y_count=%d flags=%08X\r\n", self->ctx->is_mouse, self->ctx->y_count, fmt ? fmt->dwFlags : 0);
        for (i = 0; i < self->ctx->y_count; i++) {
            logf("  y[%d] offset %u\r\n", i, self->ctx->y_ofs[i]);
        }
    }
    return hr;
}

static HRESULT WINAPI Dev_SetProperty(Wrap* self, const GUID* prop, void* hdr) {
    Fn_SetProperty fn;
    HRESULT hr;
    fn = (Fn_SetProperty)real_vt(self->real)[6];
    hr = fn(self->real, prop, hdr);
    if (SUCCEEDED(hr) && self->ctx && (UINT_PTR)prop == DIPROP_AXISMODE_ID) {
        self->ctx->axis_mode = -1;
        self->ctx->have_hold = 0;
    }
    return hr;
}

static int axis_is_relative(Wrap* self) {
    DIPROPDWORD prop;
    Fn_GetProperty fn;
    HRESULT hr;
    DevCtx* ctx = self->ctx;
    if (!ctx) {
        return 1;
    }
    if (ctx->axis_mode == 0) {
        return 0;
    }
    if (ctx->axis_mode > 0) {
        return 1;
    }
    if (!self->real || ctx->querying) {
        ctx->axis_mode = 1;
        return 1;
    }
    ctx->querying = 1;
    ZeroMemory(&prop, sizeof(prop));
    prop.dwSize = sizeof(prop);
    prop.dwHeaderSize = 16;
    prop.dwHow = DIPH_DEVICE;
    fn = (Fn_GetProperty)real_vt(self->real)[5];
    hr = fn(self->real, (const GUID*)(UINT_PTR)DIPROP_AXISMODE_ID, &prop);
    if (SUCCEEDED(hr) && prop.dwData == DIPROPAXISMODE_ABS) {
        ctx->axis_mode = 0;
    } else {
        ctx->axis_mode = 1;
    }
    ctx->querying = 0;
    return ctx->axis_mode != 0;
}

static int y_index(const DevCtx* ctx, DWORD ofs) {
    int i;
    if (ctx->y_count <= 0) {
        return ofs == 4 ? 0 : -1;
    }
    for (i = 0; i < ctx->y_count; i++) {
        if (ctx->y_ofs[i] == ofs) {
            return i;
        }
    }
    return -1;
}

static void filter_bytes(Wrap* self, BYTE* data, DWORD cb, int event_mode) {
    DevCtx* ctx;
    int rel;
    int i;
    int n;
    DWORD local_ofs[1];
    DWORD* offsets;
    (void)event_mode;
    ctx = self->ctx;
    if (!ctx || !ctx->is_mouse || !data) {
        return;
    }
    if (!y_filter_active()) {
        ctx->have_hold = 0;
        return;
    }
    rel = axis_is_relative(self);
    n = ctx->y_count;
    offsets = ctx->y_ofs;
    if (n <= 0) {
        local_ofs[0] = 4;
        offsets = local_ofs;
        n = 1;
    }
    for (i = 0; i < n && i < MAX_Y; i++) {
        DWORD ofs = offsets[i];
        LONG* value;
        if (ofs + 4 > cb) {
            continue;
        }
        value = (LONG*)(data + ofs);
        if (rel) {
            *value = 0;
        } else if (!ctx->have_hold) {
            ctx->hold[i] = *value;
        } else {
            *value = ctx->hold[i];
        }
    }
    if (!rel) {
        ctx->have_hold = 1;
    }
    if (!g_logged_filter) {
        g_logged_filter = 1;
        logf("filtering mouse Y (%s)\r\n", rel ? "relative" : "absolute");
    }
}

static HRESULT WINAPI Dev_GetDeviceState(Wrap* self, DWORD cb, void* data) {
    Fn_GetDeviceState fn;
    HRESULT hr;
    poll_hotkey();
    fn = (Fn_GetDeviceState)real_vt(self->real)[9];
    hr = fn(self->real, cb, data);
    if (SUCCEEDED(hr) && data) {
        filter_bytes(self, (BYTE*)data, cb, 0);
    }
    return hr;
}

static void filter_events(Wrap* self, BYTE* base, DWORD stride, DWORD count) {
    DWORD i;
    int rel;
    DevCtx* ctx = self->ctx;
    if (!ctx || !ctx->is_mouse || !base || stride < 8 || count == 0) {
        return;
    }
    if (count > 4096) {
        count = 4096;
    }
    if (!y_filter_active()) {
        ctx->have_hold = 0;
        return;
    }
    rel = axis_is_relative(self);
    for (i = 0; i < count; i++) {
        BYTE* ev = base + (i * stride);
        DWORD ofs = *(DWORD*)ev;
        int idx = y_index(ctx, ofs);
        LONG* value;
        if (idx < 0) {
            continue;
        }
        value = (LONG*)(ev + 4);
        if (rel) {
            *value = 0;
        } else if (!ctx->have_hold) {
            ctx->hold[idx] = *value;
        } else {
            *value = ctx->hold[idx];
        }
    }
    if (!rel) {
        ctx->have_hold = 1;
    }
}

static HRESULT WINAPI Dev_GetDeviceData(Wrap* self, DWORD cb_obj, void* data, DWORD* inout, DWORD flags) {
    Fn_GetDeviceData fn;
    HRESULT hr;
    poll_hotkey();
    fn = (Fn_GetDeviceData)real_vt(self->real)[10];
    hr = fn(self->real, cb_obj, data, inout, flags);
    if (SUCCEEDED(hr) && data && inout) {
        filter_events(self, (BYTE*)data, cb_obj, *inout);
    }
    return hr;
}

static void write_thunk(BYTE* code, int index) {
    DWORD disp = (DWORD)(index * 4);
    /* mov eax, [esp+4] ; wrapper
     * mov eax, [eax+4] ; real object
     * mov [esp+4], eax
     * mov eax, [eax]   ; real vtable
     * jmp dword ptr [eax+index*4]
     */
    code[0] = 0x8B;
    code[1] = 0x44;
    code[2] = 0x24;
    code[3] = 0x04;
    code[4] = 0x8B;
    code[5] = 0x40;
    code[6] = 0x04;
    code[7] = 0x89;
    code[8] = 0x44;
    code[9] = 0x24;
    code[10] = 0x04;
    code[11] = 0x8B;
    code[12] = 0x00;
    code[13] = 0xFF;
    code[14] = 0xA0;
    code[15] = (BYTE)disp;
    code[16] = (BYTE)(disp >> 8);
    code[17] = (BYTE)(disp >> 16);
    code[18] = (BYTE)(disp >> 24);
}

static int init_thunks(void) {
    int i;
    g_thunk_mem = (BYTE*)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!g_thunk_mem) {
        return 0;
    }
    for (i = 0; i < VT_COUNT; i++) {
        BYTE* thunk = g_thunk_mem + (i * 32);
        write_thunk(thunk, i);
        g_di_vt[i] = thunk;
        g_dev_vt[i] = thunk;
    }
    g_di_vt[0] = g_dev_vt[0] = (void*)Wrap_QI;
    g_di_vt[1] = g_dev_vt[1] = (void*)Wrap_AddRef;
    g_di_vt[2] = g_dev_vt[2] = (void*)Wrap_Release;
    g_di_vt[3] = (void*)DI_CreateDevice;
    g_di_vt[9] = (void*)DI_CreateDeviceEx;
    g_dev_vt[6] = (void*)Dev_SetProperty;
    g_dev_vt[9] = (void*)Dev_GetDeviceState;
    g_dev_vt[10] = (void*)Dev_GetDeviceData;
    g_dev_vt[11] = (void*)Dev_SetDataFormat;
    FlushInstructionCache(GetCurrentProcess(), g_thunk_mem, 4096);
    return 1;
}

static void init_log_path(HMODULE self) {
    char path[MAX_PATH];
    char* slash = path;
    char* cursor;
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return;
    }
    for (cursor = path; *cursor; cursor++) {
        if (*cursor == '\\' || *cursor == '/') {
            slash = cursor;
        }
    }
    *slash = 0;
    lstrcpyA(g_log_path, path);
    lstrcatA(g_log_path, "\\dinput_ylock.log");
}

static int load_real(void) {
    char path[MAX_PATH];
    char loaded[MAX_PATH];
    UINT n;
    if (g_real) {
        return 1;
    }
    n = GetSystemDirectoryA(path, MAX_PATH);
    if (n == 0 || n + 16 >= MAX_PATH) {
        return 0;
    }
    lstrcatA(path, "\\dinput.dll");
    g_real = LoadLibraryA(path);
    if (!g_real) {
        logf("LoadLibrary failed %lu %s\r\n", GetLastError(), path);
        return 0;
    }
    g_create_a = (Fn_DICreateA)GetProcAddress(g_real, "DirectInputCreateA");
    g_create_w = (Fn_DICreateW)GetProcAddress(g_real, "DirectInputCreateW");
    g_create_ex = (Fn_DICreateEx)GetProcAddress(g_real, "DirectInputCreateEx");
    g_class_object = (Fn_Class)GetProcAddress(g_real, "DllGetClassObject");
    g_can_unload = (Fn_NoArg)GetProcAddress(g_real, "DllCanUnloadNow");
    g_reg_server = (Fn_NoArg)GetProcAddress(g_real, "DllRegisterServer");
    g_unreg_server = (Fn_NoArg)GetProcAddress(g_real, "DllUnregisterServer");
    loaded[0] = 0;
    GetModuleFileNameA(g_real, loaded, MAX_PATH);
    logf("real dinput: %s\r\n", loaded);
    return g_create_a != NULL;
}

static volatile LONG g_secrets_unlocked;
/* -1 idle. Otherwise the debug-menu item to run on the next button pack. */
static volatile LONG g_cheat_item = -1;
static int g_cheat_hooked;
static int g_hook_logged;
static BYTE g_cheat_thunk[32];

/* Shadows.exe is SteamStub-encrypted until its entry point. The name-check
 * bytes at RVA 0xD136 are the signal that real game code is present. */
static int secrets_image_large(BYTE* base) {
    DWORD lfanew;
    DWORD image_size;
    if (!base || base[0] != 'M' || base[1] != 'Z') {
        return 0;
    }
    lfanew = *(DWORD*)(base + 0x3C);
    if (lfanew < 0x40 || lfanew > 0x1000) {
        return 0;
    }
    if (*(DWORD*)(base + lfanew) != 0x4550) {
        return 0;
    }
    image_size = *(DWORD*)(base + lfanew + 24 + 56);
    return image_size >= 0xA0000;
}

static int game_decrypted(BYTE* base) {
    BYTE* gate;
    if (!secrets_image_large(base)) {
        return 0;
    }
    gate = base + 0xD136;
    return gate[0] == 0x84 && gate[1] == 0xC9 && gate[2] == 0x0F && gate[3] == 0x85 &&
        gate[8] == 0xB8 && gate[9] == 0x01 && gate[13] == 0x5B && gate[14] == 0xC3;
}

/* Runs after the pad packer returns, once a frame, before the game reads buttons. */
static void cheat_after_pack(void) {
    LONG item = g_cheat_item;
    if (item < 0) {
        return;
    }
    g_cheat_item = -1;
    *(DWORD*)0x008A5C68 |= 0x00000800u;
    *(DWORD*)0x0073E668 = 1;
    *(WORD*)0x0073E670 = (WORD)item;
    *(BYTE*)0x0073E6D0 = 0;
    logf("cheat item %ld buttons %08X\r\n", item, *(DWORD*)0x008A5C68);
}

static int in_playable_level(void) {
    DWORD scene;
    if (!g_secrets_unlocked) {
        return 0;
    }
    scene = *(DWORD*)0x008A5C28;
    return scene >= 3 && scene <= 30;
}

#define CHEAT_ROWS 13
#define CHEAT_ROW_H 24
#define CHEAT_LIST_Y 62

static const char* k_cheat_row[CHEAT_ROWS] = {
    "Get all stuff",
    "Invincibility",
    "Debug display",
    "50 lives",
    "Villains sleepy",
    "Kill Dash",
    "Teleport",
    "Next level",
    "Restart level",
    "Previous level",
    "Wall ghost",
    "Show the game's list",
    "Close the game's list",
};

static int g_cheat_sel;
static HWND g_cheat_hwnd;
static int g_cheat_class;

static int cheat_row_y(int index) {
    if (index < 11) {
        return CHEAT_LIST_Y + index * CHEAT_ROW_H;
    }
    return CHEAT_LIST_Y + 11 * CHEAT_ROW_H + 12 + (index - 11) * CHEAT_ROW_H;
}

static int key_held(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

static void cheat_move(int dir) {
    g_cheat_sel += dir;
    if (g_cheat_sel < 0) {
        g_cheat_sel = CHEAT_ROWS - 1;
    } else if (g_cheat_sel >= CHEAT_ROWS) {
        g_cheat_sel = 0;
    }
    if (g_cheat_hwnd) {
        InvalidateRect(g_cheat_hwnd, NULL, FALSE);
    }
}

static LRESULT CALLBACK cheat_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PAINTSTRUCT ps;
    HDC dc;
    RECT row;
    RECT box;
    HFONT font;
    HFONT old_font;
    HBRUSH bg;
    HBRUSH sel;
    HPEN frame;
    HPEN old_pen;
    int i;
    int y;
    const char* hint = "UP DOWN move    F10 confirm    ESC cancel";
    (void)wp;
    (void)lp;
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg != WM_PAINT) {
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    dc = BeginPaint(hwnd, &ps);
    GetClientRect(hwnd, &box);
    bg = CreateSolidBrush(RGB(0, 0, 0));
    sel = CreateSolidBrush(RGB(40, 200, 80));
    frame = CreatePen(PS_SOLID, 2, RGB(40, 200, 80));
    font = CreateFontA(
        -16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, ANSI_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
        FIXED_PITCH | FF_MODERN, "Consolas");
    FillRect(dc, &box, bg);
    old_pen = (HPEN)SelectObject(dc, frame);
    old_font = (HFONT)SelectObject(dc, font);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, 4, 4, box.right - 4, box.bottom - 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(40, 200, 80));
    TextOutA(dc, 20, 14, "GAME SECRETS", 12);
    SetTextColor(dc, RGB(30, 110, 50));
    TextOutA(dc, 20, 34, "SHADOWS OF THE EMPIRE", 21);
    for (i = 0; i < CHEAT_ROWS; i++) {
        const char* label = k_cheat_row[i];
        y = cheat_row_y(i);
        row.left = 16;
        row.top = y;
        row.right = box.right - 16;
        row.bottom = y + CHEAT_ROW_H;
        if (i == g_cheat_sel) {
            FillRect(dc, &row, sel);
            SetTextColor(dc, RGB(0, 0, 0));
            TextOutA(dc, 24, y + 3, ">", 1);
        } else {
            SetTextColor(dc, RGB(150, 220, 160));
            TextOutA(dc, 24, y + 3, " ", 1);
        }
        TextOutA(dc, 44, y + 3, label, lstrlenA(label));
    }
    SetTextColor(dc, RGB(30, 110, 50));
    TextOutA(dc, 20, box.bottom - 28, hint, lstrlenA(hint));
    SelectObject(dc, old_font);
    SelectObject(dc, old_pen);
    DeleteObject(font);
    DeleteObject(frame);
    DeleteObject(sel);
    DeleteObject(bg);
    EndPaint(hwnd, &ps);
    return 0;
}

static void apply_cheat_choice(int cmd) {
    if (cmd >= 0 && cmd <= 10) {
        if (!g_cheat_hooked) {
            logf("cheat hook missing\r\n");
            MessageBeep(MB_ICONASTERISK);
            return;
        }
        g_cheat_item = cmd;
        logf("cheat queued %d\r\n", cmd);
        MessageBeep(MB_OK);
    } else if (cmd == 11) {
        *(DWORD*)0x0073E668 = 1;
        *(WORD*)0x0073E670 = 0;
        *(BYTE*)0x0073E6D0 = 0;
        MessageBeep(MB_OK);
    } else if (cmd == 12) {
        *(DWORD*)0x0073E668 = 0;
        MessageBeep(MB_OK);
    }
}

static void show_cheat_menu(void) {
    WNDCLASSA wc;
    HWND hwnd;
    HWND game;
    RECT gr;
    RECT clip;
    MSG msg;
    int win_w;
    int win_h;
    int x;
    int y;
    int prev_up;
    int prev_down;
    int prev_confirm;
    int prev_esc;
    int repeat_dir;
    int shown;
    int done;
    DWORD repeat_at;
    try_unlock_game_secrets();
    if (!g_secrets_unlocked) {
        logf("cheat menu not ready\r\n");
        MessageBeep(MB_ICONASTERISK);
        return;
    }
    if (!in_playable_level()) {
        logf("cheat menu only works during a level\r\n");
        MessageBeep(MB_ICONASTERISK);
        return;
    }
    if (!g_cheat_class) {
        ZeroMemory(&wc, sizeof(wc));
        wc.lpfnWndProc = cheat_wndproc;
        wc.hInstance = g_self;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = "SoteCheatConsole";
        if (!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            logf("cheat menu window failed %lu\r\n", GetLastError());
            return;
        }
        g_cheat_class = 1;
    }
    win_w = 460;
    win_h = cheat_row_y(CHEAT_ROWS - 1) + CHEAT_ROW_H + 40;
    game = GetForegroundWindow();
    if (!game || !GetWindowRect(game, &gr)) {
        gr.left = 80;
        gr.top = 80;
        gr.right = gr.left + win_w;
        gr.bottom = gr.top + win_h;
    }
    x = gr.left + ((gr.right - gr.left) - win_w) / 2;
    y = gr.top + ((gr.bottom - gr.top) - win_h) / 2;
    g_cheat_sel = 0;
    hwnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        "SoteCheatConsole",
        "GAME SECRETS",
        WS_POPUP | WS_VISIBLE,
        x, y, win_w, win_h,
        NULL, NULL, g_self, NULL);
    if (!hwnd) {
        logf("cheat menu window failed %lu\r\n", GetLastError());
        return;
    }
    g_cheat_hwnd = hwnd;
    GetClipCursor(&clip);
    ClipCursor(NULL);
    shown = 0;
    while (ShowCursor(TRUE) < 0) {
        shown++;
    }
    shown++;
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);
    prev_up = key_held(VK_UP);
    prev_down = key_held(VK_DOWN);
    prev_confirm = key_held(VK_F10);
    prev_esc = key_held(VK_ESCAPE);
    repeat_dir = 0;
    repeat_at = 0;
    done = 0;
    while (!done && IsWindow(hwnd)) {
        int up = key_held(VK_UP);
        int down = key_held(VK_DOWN);
        int confirm = key_held(VK_F10);
        int esc = key_held(VK_ESCAPE);
        while (PeekMessageA(&msg, hwnd, 0, 0, PM_REMOVE)) {
            DispatchMessageA(&msg);
        }
        if (up && !prev_up) {
            cheat_move(-1);
            repeat_dir = -1;
            repeat_at = GetTickCount() + 280;
        } else if (down && !prev_down) {
            cheat_move(1);
            repeat_dir = 1;
            repeat_at = GetTickCount() + 280;
        } else if ((up || down) && repeat_dir && GetTickCount() >= repeat_at) {
            cheat_move(repeat_dir);
            repeat_at = GetTickCount() + 45;
        }
        if (!up && !down) {
            repeat_dir = 0;
        }
        if (confirm && !prev_confirm) {
            done = 1;
        } else if (esc && !prev_esc) {
            done = 2;
        }
        prev_up = up;
        prev_down = down;
        prev_confirm = confirm;
        prev_esc = esc;
        Sleep(10);
    }
    while (key_held(VK_F10) || key_held(VK_ESCAPE)) {
        while (PeekMessageA(&msg, hwnd, 0, 0, PM_REMOVE)) {
            DispatchMessageA(&msg);
        }
        Sleep(10);
    }
    while (PeekMessageA(&msg, hwnd, 0, 0, PM_REMOVE)) {
        DispatchMessageA(&msg);
    }
    DestroyWindow(hwnd);
    g_cheat_hwnd = NULL;
    ClipCursor(&clip);
    while (shown--) {
        ShowCursor(FALSE);
    }
    if (done == 1) {
        apply_cheat_choice(g_cheat_sel);
    }
}

/* The packer is sub_00491D70. Its call in the main loop is once a frame,
 * and the buttons are final after it returns. */
static BYTE* find_pack_call(BYTE* base) {
    BYTE* text = base + 0x1000;
    DWORD size = 0xB7000;
    DWORD target = (DWORD)(uintptr_t)(base + 0x91D70);
    DWORD want = (DWORD)(uintptr_t)(base + 0x4F45B);
    DWORD i;
    BYTE* best = NULL;
    DWORD best_dist = 0xFFFFFFFF;
    int saw = 0;
    for (i = 0; i < 0x400; i++) {
        if (base[0x91D70 + i] == 0x81 && base[0x91D71 + i] == 0x0D &&
            *(DWORD*)(base + 0x91D72 + i) == 0x008A5C68) {
            saw = 1;
            break;
        }
    }
    if (!saw) {
        return NULL;
    }
    for (i = 0; i + 5 < size; i++) {
        DWORD rel;
        DWORD dest;
        DWORD at;
        DWORD dist;
        if (text[i] != 0xE8) {
            continue;
        }
        rel = *(DWORD*)(text + i + 1);
        dest = (DWORD)(uintptr_t)(text + i + 5) + rel;
        if (dest != target) {
            continue;
        }
        at = (DWORD)(uintptr_t)(text + i);
        dist = at > want ? at - want : want - at;
        if (dist < best_dist) {
            best_dist = dist;
            best = text + i;
        }
    }
    return best;
}

/* 1 = hooked, 0 = not ready yet. */
static int try_unlock_game_secrets(void) {
    BYTE* base;
    BYTE* site;
    BYTE* thunk;
    BYTE* pack;
    DWORD old = 0;
    DWORD rel;
    DWORD pack_rel;
    if (g_cheat_hooked) {
        return 1;
    }
    base = (BYTE*)GetModuleHandleA(NULL);
    if (!game_decrypted(base)) {
        return 0;
    }
    g_secrets_unlocked = 1;
    site = find_pack_call(base);
    if (!site) {
        if (!g_hook_logged) {
            g_hook_logged = 1;
            logf("cheat hook waiting\r\n");
        }
        return 0;
    }
    pack = base + 0x91D70;
    thunk = g_cheat_thunk;
    if (!VirtualProtect(thunk, sizeof(g_cheat_thunk), PAGE_EXECUTE_READWRITE, &old)) {
        logf("cheat thunk protect failed %lu\r\n", GetLastError());
        return 0;
    }
    thunk[0] = 0xE8;
    pack_rel = (DWORD)(uintptr_t)pack - ((DWORD)(uintptr_t)thunk + 5);
    *(DWORD*)(thunk + 1) = pack_rel;
    thunk[5] = 0x60;
    thunk[6] = 0x9C;
    thunk[7] = 0xE8;
    rel = (DWORD)(uintptr_t)cheat_after_pack - ((DWORD)(uintptr_t)thunk + 12);
    *(DWORD*)(thunk + 8) = rel;
    thunk[12] = 0x9D;
    thunk[13] = 0x61;
    thunk[14] = 0xC3;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old)) {
        logf("cheat hook protect failed %lu\r\n", GetLastError());
        return 0;
    }
    site[0] = 0xE8;
    rel = (DWORD)(uintptr_t)thunk - ((DWORD)(uintptr_t)site + 5);
    *(DWORD*)(site + 1) = rel;
    VirtualProtect(site, 5, old, &old);
    g_cheat_hooked = 1;
    logf("cheat menu hook ready at %08X\r\n", (unsigned)(DWORD)(uintptr_t)site);
    return 1;
}

static DWORD WINAPI secrets_watch(LPVOID unused) {
    BYTE* base;
    int i;
    (void)unused;
    base = (BYTE*)GetModuleHandleA(NULL);
    if (!secrets_image_large(base)) {
        return 0;
    }
    for (i = 0; i < 1200; i++) {
        if (try_unlock_game_secrets()) {
            return 0;
        }
        Sleep(50);
    }
    logf("cheat menu signature missing at %08X:", (unsigned)(DWORD)(uintptr_t)(base + 0xD136));
    for (i = 0; i < 16; i++) {
        logf(" %02X", base[0xD136 + i]);
    }
    logf("\r\n");
    return 0;
}

static void* publish_di(void* real) {
    Wrap* wrap;
    if (!real) {
        return NULL;
    }
    wrap = create_wrap(real, KIND_DI, NULL);
    if (!wrap) {
        logf("DirectInput wrap failed\r\n");
        return real;
    }
    return wrap;
}

__declspec(dllexport) HRESULT WINAPI DirectInputCreateA(HINSTANCE inst, DWORD ver, void** out, void* unk) {
    HRESULT hr;
    if (!g_create_a || !out) {
        return E_FAIL;
    }
    hr = g_create_a(inst, ver, out, unk);
    if (SUCCEEDED(hr) && *out && !unk) {
        *out = publish_di(*out);
    }
    logf("DirectInputCreateA ver=%08X hr=%08X\r\n", ver, (unsigned)hr);
    if (SUCCEEDED(hr)) {
        try_unlock_game_secrets();
    }
    return hr;
}

__declspec(dllexport) HRESULT WINAPI DirectInputCreateW(HINSTANCE inst, DWORD ver, void** out, void* unk) {
    HRESULT hr;
    if (!g_create_w || !out) {
        return E_FAIL;
    }
    hr = g_create_w(inst, ver, out, unk);
    if (SUCCEEDED(hr) && *out && !unk) {
        *out = publish_di(*out);
    }
    return hr;
}

__declspec(dllexport) HRESULT WINAPI DirectInputCreateEx(HINSTANCE inst, DWORD ver, const GUID* iid, void** out, void* unk) {
    HRESULT hr;
    if (!g_create_ex || !out) {
        return E_FAIL;
    }
    hr = g_create_ex(inst, ver, iid, out, unk);
    if (SUCCEEDED(hr) && *out && !unk) {
        *out = publish_di(*out);
    }
    return hr;
}

__declspec(dllexport) HRESULT WINAPI DllGetClassObject(const GUID* clsid, const GUID* iid, void** out) {
    if (!g_class_object) {
        return E_FAIL;
    }
    return g_class_object(clsid, iid, out);
}

__declspec(dllexport) HRESULT WINAPI DllCanUnloadNow(void) {
    if (!g_can_unload) {
        return E_FAIL;
    }
    return g_can_unload();
}

__declspec(dllexport) HRESULT WINAPI DllRegisterServer(void) {
    if (!g_reg_server) {
        return E_FAIL;
    }
    return g_reg_server();
}

__declspec(dllexport) HRESULT WINAPI DllUnregisterServer(void) {
    if (!g_unreg_server) {
        return E_FAIL;
    }
    return g_unreg_server();
}

static int self_test_done(int code, LONG saved) {
    g_shift_force = -1;
    g_lock = saved;
    return code;
}

/* Checks Y-axis selection without needing a live mouse. Returns 0 on success. */
__declspec(dllexport) int WINAPI YLock_SelfTest(void) {
    static DIOBJECTDATAFORMAT objs[] = {
        {&GUID_XAxis, 0, 0x00FFFF03u, 0},
        {&GUID_YAxis, 4, 0x00FFFF03u, 0},
        {&GUID_RyAxis, 8, 0x00FFFF03u, 0},
    };
    static DIOBJECTDATAFORMAT bare[] = {
        {NULL, 0, 0x00FFFF03u, 0},
        {NULL, 12, 0x00FFFF03u, 0},
    };
    DIDATAFORMAT fmt;
    DIDATAFORMAT bare_fmt;
    DevCtx ctx;
    Wrap wrap;
    BYTE data[16];
    LONG saved = g_lock;

    g_shift_force = 0;
    ZeroMemory(&fmt, sizeof(fmt));
    fmt.dwSize = sizeof(fmt);
    fmt.dwObjSize = sizeof(DIOBJECTDATAFORMAT);
    fmt.dwFlags = DIDF_RELAXIS;
    fmt.dwDataSize = 16;
    fmt.dwNumObjs = 3;
    fmt.rgodf = objs;

    ZeroMemory(&ctx, sizeof(ctx));
    ctx.axis_mode = 1;
    ctx.is_mouse = 1;
    capture_format(&ctx, &fmt);
    if (ctx.y_count != 1 || ctx.y_ofs[0] != 4) {
        return self_test_done(1, saved);
    }

    ZeroMemory(&wrap, sizeof(wrap));
    wrap.ctx = &ctx;
    g_lock = 1;
    *(LONG*)(data + 0) = 11;
    *(LONG*)(data + 4) = 22;
    *(LONG*)(data + 8) = 33;
    filter_bytes(&wrap, data, 16, 0);
    if (*(LONG*)(data + 0) != 11 || *(LONG*)(data + 4) != 0 || *(LONG*)(data + 8) != 33) {
        return self_test_done(2, saved);
    }
    g_shift_force = 1;
    *(LONG*)(data + 0) = 11;
    *(LONG*)(data + 4) = 22;
    *(LONG*)(data + 8) = 33;
    filter_bytes(&wrap, data, 16, 0);
    g_shift_force = 0;
    if (*(LONG*)(data + 0) != 11 || *(LONG*)(data + 4) != 22 || *(LONG*)(data + 8) != 33) {
        return self_test_done(6, saved);
    }
    {
        BYTE events[32];
        ZeroMemory(events, sizeof(events));
        *(DWORD*)(events + 0) = 0;
        *(LONG*)(events + 4) = 5;
        *(DWORD*)(events + 16) = 4;
        *(LONG*)(events + 20) = 9;
        filter_events(&wrap, events, 16, 2);
        if (*(LONG*)(events + 4) != 5 || *(LONG*)(events + 20) != 0) {
            return self_test_done(5, saved);
        }
    }

    ctx.axis_mode = 0;
    ctx.have_hold = 0;
    *(LONG*)(data + 4) = 50;
    filter_bytes(&wrap, data, 16, 0);
    *(LONG*)(data + 4) = 80;
    filter_bytes(&wrap, data, 16, 0);
    if (*(LONG*)(data + 4) != 50) {
        return self_test_done(3, saved);
    }

    ZeroMemory(&bare_fmt, sizeof(bare_fmt));
    bare_fmt.dwSize = sizeof(bare_fmt);
    bare_fmt.dwObjSize = sizeof(DIOBJECTDATAFORMAT);
    bare_fmt.dwFlags = DIDF_RELAXIS;
    bare_fmt.dwDataSize = 16;
    bare_fmt.dwNumObjs = 2;
    bare_fmt.rgodf = bare;
    capture_format(&ctx, &bare_fmt);
    if (ctx.y_count != 1 || ctx.y_ofs[0] != 12) {
        return self_test_done(4, saved);
    }
    return self_test_done(0, saved);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    char start[8];
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        InitializeCriticalSection(&g_map_cs);
        InitializeCriticalSection(&g_key_cs);
        InitializeCriticalSection(&g_log_cs);
        g_inited = 1;
        init_log_path(inst);
        if (g_log_path[0]) {
            HANDLE file = CreateFileA(g_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (file != INVALID_HANDLE_VALUE) {
                CloseHandle(file);
            }
        }
        if (!init_thunks() || !load_real()) {
            logf("init failed\r\n");
            return TRUE;
        }
        if (GetEnvironmentVariableA("SOTE_YLOCK_START", start, sizeof(start)) > 0 &&
            (start[0] == '1' || start[0] == 'o' || start[0] == 'O')) {
            g_lock = 1;
        }
        logf("dinput y-lock ready. F8 toggles mouse Y. Left Shift ignores the lock. lock=%d\r\n", (int)g_lock);
        CreateThread(NULL, 0, secrets_watch, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH && g_inited) {
        DeleteCriticalSection(&g_map_cs);
        DeleteCriticalSection(&g_key_cs);
        DeleteCriticalSection(&g_log_cs);
        g_inited = 0;
    }
    return TRUE;
}
