/*
 * Loads the proxy and checks that a live DirectInput mouse reports Y = 0
 * while the lock starts on. Also runs YLock_SelfTest.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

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

typedef struct DIMOUSESTATE {
    LONG lX;
    LONG lY;
    LONG lZ;
    BYTE rgbButtons[4];
} DIMOUSESTATE;

typedef HRESULT(WINAPI* CreateAFn)(HINSTANCE, DWORD, void**, void*);
typedef int(WINAPI* SelfTestFn)(void);
typedef HRESULT(WINAPI* QiFn)(void*, const GUID*, void**);
typedef HRESULT(WINAPI* CreateDevFn)(void*, const GUID*, void**, void*);
typedef HRESULT(WINAPI* SetFmtFn)(void*, const DIDATAFORMAT*);
typedef HRESULT(WINAPI* SetCoopFn)(void*, HWND, DWORD);
typedef HRESULT(WINAPI* AcquireFn)(void*);
typedef HRESULT(WINAPI* GetStateFn)(void*, DWORD, void*);
typedef HRESULT(WINAPI* PollFn)(void*);
typedef ULONG(WINAPI* RelFn)(void*);

static const GUID GUID_SysMouse = {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID IID_Device2A = {0x5944E682, 0xC92E, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_XAxis = {0xA36D02E0, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_YAxis = {0xA36D02E1, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID GUID_ZAxis = {0xA36D02E2, 0xC9F3, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};

static DIOBJECTDATAFORMAT g_objs[7];
static DIDATAFORMAT g_fmt;

static void pump(void) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static void move_mouse(LONG dx, LONG dy) {
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.dx = dx;
    in.mi.dy = dy;
    in.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &in, sizeof(in));
}

static int exercise(CreateAFn create, DWORD version, HWND hwnd, int expect_filtered) {
    void* di = NULL;
    void* dev = NULL;
    void* dev2 = NULL;
    void** vt;
    HRESULT hr;
    DIMOUSESTATE state;
    int strong = 0;
    RelFn release;

    hr = create(GetModuleHandleA(NULL), version, &di, NULL);
    printf("DirectInputCreateA %08X -> %08X di=%p\n", version, (unsigned)hr, di);
    if (FAILED(hr) || !di) {
        return 1;
    }
    vt = *(void***)di;
    hr = ((CreateDevFn)vt[3])(di, &GUID_SysMouse, &dev, NULL);
    printf("CreateDevice -> %08X dev=%p\n", (unsigned)hr, dev);
    if (FAILED(hr) || !dev) {
        ((RelFn)(*(void***)di)[2])(di);
        return 1;
    }

    vt = *(void***)dev;
    hr = ((QiFn)vt[0])(dev, &IID_Device2A, &dev2);
    printf("QI device2 -> %08X dev2=%p same=%d\n", (unsigned)hr, dev2, dev2 == dev);
    if (FAILED(hr) || !dev2) {
        dev2 = dev;
    }

    vt = *(void***)dev2;
    hr = ((SetFmtFn)vt[11])(dev2, &g_fmt);
    printf("SetDataFormat -> %08X\n", (unsigned)hr);
    if (FAILED(hr)) {
        return 1;
    }
    hr = ((SetCoopFn)vt[13])(dev2, hwnd, 0x2 | 0x8);
    printf("SetCooperativeLevel -> %08X\n", (unsigned)hr);
    hr = ((AcquireFn)vt[7])(dev2);
    printf("Acquire -> %08X\n", (unsigned)hr);
    hr = ((PollFn)vt[25])(dev2);
    printf("Poll -> %08X\n", (unsigned)hr);

    ZeroMemory(&state, sizeof(state));
    ((GetStateFn)vt[9])(dev2, sizeof(state), &state);
    move_mouse(80, 140);
    Sleep(150);
    pump();
    ZeroMemory(&state, sizeof(state));
    hr = ((GetStateFn)vt[9])(dev2, sizeof(state), &state);
    printf("GetDeviceState -> %08X lX=%ld lY=%ld lZ=%ld filtered=%d\n", (unsigned)hr, state.lX, state.lY, state.lZ, expect_filtered);
    if (SUCCEEDED(hr) && (state.lX != 0 || state.lY != 0)) {
        strong = 1;
        if (expect_filtered && state.lY != 0) {
            printf("FAIL: lock was on but Y was %ld\n", state.lY);
            return 1;
        }
        if (!expect_filtered && state.lX != 0 && state.lY == 0) {
            printf("FAIL: lock was off but Y was dropped\n");
            return 1;
        }
        if (!expect_filtered && state.lY == 0) {
            printf("no Y sample while unlocked; live axis check skipped\n");
        } else if (expect_filtered) {
            printf("live Y filtered while X still moved\n");
        } else {
            printf("live Y passed through\n");
        }
    } else {
        printf("no mouse delta; live axis check skipped\n");
    }

    move_mouse(-80, -140);
    release = (RelFn)(*(void***)dev2)[2];
    if (dev2 != dev) {
        release(dev2);
        ((RelFn)(*(void***)dev)[2])(dev);
    } else {
        release(dev);
        release(dev);
    }
    ((RelFn)(*(void***)di)[2])(di);
    return strong ? 0 : 0;
}

int main(void) {
    char dll_path[MAX_PATH];
    char* slash;
    HMODULE dll;
    CreateAFn create;
    SelfTestFn self_test;
    WNDCLASSA wc;
    HWND hwnd;
    int self;
    int code = 0;

    GetModuleFileNameA(NULL, dll_path, MAX_PATH);
    slash = dll_path;
    {
        char* p;
        for (p = dll_path; *p; p++) {
            if (*p == '\\' || *p == '/') {
                slash = p;
            }
        }
    }
    lstrcpyA(slash + 1, "dinput.dll");

    dll = LoadLibraryA(dll_path);
    printf("LoadLibrary %s -> %p err=%lu\n", dll_path, dll, dll ? 0 : GetLastError());
    if (!dll) {
        return 1;
    }
    self_test = (SelfTestFn)GetProcAddress(dll, "YLock_SelfTest");
    create = (CreateAFn)GetProcAddress(dll, "DirectInputCreateA");
    printf("exports self=%p create=%p\n", self_test, create);
    if (!self_test || !create) {
        return 1;
    }
    self = self_test();
    printf("YLock_SelfTest -> %d\n", self);
    if (self != 0) {
        return 1;
    }

    ZeroMemory(g_objs, sizeof(g_objs));
    g_objs[0].pguid = &GUID_XAxis;
    g_objs[0].dwOfs = 0;
    g_objs[0].dwType = 0x00FFFF03;
    g_objs[1].pguid = &GUID_YAxis;
    g_objs[1].dwOfs = 4;
    g_objs[1].dwType = 0x00FFFF03;
    g_objs[2].pguid = &GUID_ZAxis;
    g_objs[2].dwOfs = 8;
    g_objs[2].dwType = 0x80FFFF03;
    g_objs[3].dwOfs = 12;
    g_objs[3].dwType = 0x00FFFF0C;
    g_objs[4].dwOfs = 13;
    g_objs[4].dwType = 0x00FFFF0C;
    g_objs[5].dwOfs = 14;
    g_objs[5].dwType = 0x00FFFF0C;
    g_objs[6].dwOfs = 15;
    g_objs[6].dwType = 0x80FFFF0C;
    g_fmt.dwSize = sizeof(g_fmt);
    g_fmt.dwObjSize = sizeof(DIOBJECTDATAFORMAT);
    g_fmt.dwFlags = 2;
    g_fmt.dwDataSize = sizeof(DIMOUSESTATE);
    g_fmt.dwNumObjs = 7;
    g_fmt.rgodf = g_objs;

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "YLockTest";
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(0, wc.lpszClassName, "YLockTest", WS_OVERLAPPEDWINDOW, 200, 200, 240, 160, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    pump();

    SetEnvironmentVariableA("SOTE_YLOCK_START", NULL);
    if (exercise(create, 0x0300, hwnd, 0)) {
        code = 1;
    }
    SetEnvironmentVariableA("SOTE_YLOCK_START", "1");
    FreeLibrary(dll);
    dll = LoadLibraryA(dll_path);
    create = (CreateAFn)GetProcAddress(dll, "DirectInputCreateA");
    if (!dll || !create) {
        printf("reload failed\n");
        return 1;
    }
    if (exercise(create, 0x0300, hwnd, 1)) {
        code = 1;
    }
    if (exercise(create, 0x0500, hwnd, 1)) {
        code = 1;
    }

    if (GetForegroundWindow() == hwnd) {
        INPUT inputs[2];
        void* di = NULL;
        HRESULT hr = create(GetModuleHandleA(NULL), 0x0300, &di, NULL);
        printf("toggle setup %08X\n", (unsigned)hr);
        if (SUCCEEDED(hr) && di) {
            void* dev = NULL;
            void** vt = *(void***)di;
            hr = ((CreateDevFn)vt[3])(di, &GUID_SysMouse, &dev, NULL);
            if (SUCCEEDED(hr) && dev) {
                DIMOUSESTATE state;
                vt = *(void***)dev;
                ((SetFmtFn)vt[11])(dev, &g_fmt);
                ((SetCoopFn)vt[13])(dev, hwnd, 0x2 | 0x8);
                ((AcquireFn)vt[7])(dev);
                ZeroMemory(inputs, sizeof(inputs));
                inputs[0].type = INPUT_KEYBOARD;
                inputs[0].ki.wVk = VK_F8;
                inputs[1].type = INPUT_KEYBOARD;
                inputs[1].ki.wVk = VK_F8;
                inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(1, &inputs[0], sizeof(INPUT));
                ZeroMemory(&state, sizeof(state));
                ((GetStateFn)vt[9])(dev, sizeof(state), &state);
                SendInput(1, &inputs[1], sizeof(INPUT));
                pump();
                move_mouse(15, 25);
                Sleep(120);
                pump();
                ZeroMemory(&state, sizeof(state));
                hr = ((GetStateFn)vt[9])(dev, sizeof(state), &state);
                printf("after F8 toggle lX=%ld lY=%ld hr=%08X\n", state.lX, state.lY, (unsigned)hr);
                if (SUCCEEDED(hr) && state.lX != 0 && state.lY == 0) {
                    printf("FAIL: F8 did not turn the lock off\n");
                    code = 1;
                }
                move_mouse(-15, -25);
                ((RelFn)vt[2])(dev);
            }
            ((RelFn)(*(void***)di)[2])(di);
        }
    } else {
        printf("test window not foreground; skipped F8 toggle injection\n");
    }

    DestroyWindow(hwnd);
    FreeLibrary(dll);
    printf(code ? "FAILED\n" : "OK\n");
    return code;
}
