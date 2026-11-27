// G29Wheel.asi - steering wheel, pedals, handbrake, recenter trigger and driving-while-aiming support
// for GTAVXR (Script Host).
// Primary driving inputs are delivered with SET_CONTROL_VALUE_NEXT_FRAME.
// Optional Stage 3 ([Experimental] DriveWhileAiming=1) uses a strictly signature-verified,
// 100% reversible runtime-only hook in aim_drive_fix.h so pedals/steering keep working while aiming.
// 1.1.1: with the wheel absent, DirectInput enumeration runs on a thread-pool worker instead of the game thread
// (it blocked ~100-150 ms every 3 s); the game thread only opens the wheel once the worker has seen it.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <share.h>

#include "aim_drive_fix.h"
#include "vehicle_physics.h"

#define PLUGIN_VERSION "1.2.0"

#ifdef G29_TEST
// Bench/unit-test build: the same plugin code against a fake game, to check wheel logic without GTA V.
static UINT64 t_hash, t_args[8], t_result[3];
static int t_argc;
static float t_control[512], t_speed = 15.f;
static int t_unexpected;
static bool t_disabled[512];
static void scriptRegister(HMODULE, void (*)()) {}
static void scriptUnregister(HMODULE) {}
static void scriptWait(DWORD ms) { Sleep(ms ? ms : 11); }
static void nativeInit(UINT64 hash) { t_hash = hash, t_argc = 0; }
static void nativePush64(UINT64 v) { if (t_argc < 8) t_args[t_argc++] = v; }
static PUINT64 nativeCall()
{
    t_result[0] = t_result[1] = t_result[2] = 0;
    float f = 0;
    switch (t_hash)
    {
    case 0xD80958FC74E988A6ULL: t_result[0] = 1; break;                          // player ped
    case 0x997ABD671D25CA0BULL: t_result[0] = 1; break;                          // in a vehicle
    case 0x9A9112A0FE9A4713ULL: t_result[0] = 2; break;                          // the vehicle
    case 0xBB40DD2270B65366ULL: t_result[0] = 1; break;                          // driver = player
    case 0xB104CD1BABF302E2ULL: t_result[0] = 1; break;                          // on all wheels
    case 0xD5037BA82E12416FULL: memcpy(&t_result[0], &t_speed, 4); break;        // speed
    case 0x9A8D700A51CB7B0DULL: memcpy(&t_result[1], &t_speed, 4); break;        // speed vector (forward)
    case 0xE8A25867FBA3B05EULL: memcpy(&f, &t_args[2], 4); t_control[t_args[1] & 511] = f; break;
    case 0xFE99B66D079CF6BCULL: t_disabled[t_args[1] & 511] = t_args[2] != 0; break;
    case 0xEC3C9B8D5327B563ULL: memcpy(&t_result[0], &t_control[t_args[1] & 511], 4); break;
    case 0x4805D2B1D8CF94A9ULL: memcpy(&t_result[1], &t_speed, 4); break;        // world velocity (north)
    case 0xAE31E7DF9B5B132EULL: t_result[0] = 1; break;                          // engine running
    case 0x29439776AAA00A62ULL: case 0xB0034A223497FFCBULL:                      // class 0, not paused
    case 0xBA291848A0815CA9ULL: break;                                           // tyre not burst
    default: printf("bench: UNEXPECTED native %016llX\n", t_hash); ++t_unexpected; break;
    }
    return t_result;
}
static BYTE* getScriptHandleBaseAddress(int) { return nullptr; }
#else
// ---- script hook API (imported by its usual DLL name; the Suite points it at its own Host) ----
__declspec(dllimport) void scriptRegister(HMODULE module, void (*LP_SCRIPT_MAIN)());
__declspec(dllimport) void scriptUnregister(HMODULE module);
__declspec(dllimport) void scriptWait(DWORD time);
__declspec(dllimport) void nativeInit(UINT64 hash);
__declspec(dllimport) void nativePush64(UINT64 val);
__declspec(dllimport) PUINT64 nativeCall();
__declspec(dllimport) BYTE* getScriptHandleBaseAddress(int handle);
#endif

template <typename T> static inline void pushArg(T v)
{
    UINT64 x = 0;
    memcpy(&x, &v, sizeof(T) < 8 ? sizeof(T) : 8);
    nativePush64(x);
}
template <typename R, typename... A> static inline R invoke(UINT64 hash, A... a)
{
    nativeInit(hash);
    (pushArg(a), ...);
    PUINT64 r = nativeCall();
    R out{};
    if (r)
        memcpy(&out, r, sizeof(R));
    return out;
}
struct Vec3
{
    float x;
    DWORD px;
    float y;
    DWORD py;
    float z;
    DWORD pz;
};

namespace nat
{
static int PLAYER_PED_ID() { return invoke<int>(0xD80958FC74E988A6ULL); }
static bool IS_PED_IN_ANY_VEHICLE(int ped) { return invoke<int>(0x997ABD671D25CA0BULL, ped, 0) != 0; }
static int GET_VEHICLE_PED_IS_IN(int ped) { return invoke<int>(0x9A9112A0FE9A4713ULL, ped, 0); }
static int GET_PED_IN_VEHICLE_SEAT(int veh, int seat) { return invoke<int>(0xBB40DD2270B65366ULL, veh, seat, 0); }
static int GET_VEHICLE_CLASS(int veh) { return invoke<int>(0x29439776AAA00A62ULL, veh); }
static float GET_ENTITY_SPEED(int e) { return invoke<float>(0xD5037BA82E12416FULL, e); }
static Vec3 GET_ENTITY_SPEED_VECTOR(int e, bool rel) { return invoke<Vec3>(0x9A8D700A51CB7B0DULL, e, rel ? 1 : 0); }
static bool IS_VEHICLE_ON_ALL_WHEELS(int veh) { return invoke<int>(0xB104CD1BABF302E2ULL, veh) != 0; }
static Vec3 GET_ENTITY_VELOCITY(int e) { return invoke<Vec3>(0x4805D2B1D8CF94A9ULL, e); } // world space, m/s
static bool IS_VEHICLE_TYRE_BURST(int veh, int wheel, bool completely)
{
    return invoke<int>(0xBA291848A0815CA9ULL, veh, wheel, completely ? 1 : 0) != 0;
}
static bool GET_IS_VEHICLE_ENGINE_RUNNING(int veh) { return invoke<int>(0xAE31E7DF9B5B132EULL, veh) != 0; }
static bool IS_PAUSE_MENU_ACTIVE() { return invoke<int>(0xB0034A223497FFCBULL) != 0; }
static void SET_CONTROL_VALUE_NEXT_FRAME(int control, float v) { invoke<int>(0xE8A25867FBA3B05EULL, 0, control, v); }
static int DISABLE_CONTROL_ACTION(int control) { return invoke<int>(0xFE99B66D079CF6BCULL, 0, control, 1); }
static float GET_CONTROL_NORMAL(int control) { return invoke<float>(0xEC3C9B8D5327B563ULL, 0, control); }
static void notify(const char* text)
{
    invoke<int>(0x202709F4C58A0424ULL, "STRING"); // BEGIN_TEXT_COMMAND_THEFEED_POST
    invoke<int>(0x6C188BE134E074AAULL, text);     // ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME
    invoke<int>(0x2ED7843F8F801023ULL, 0, 1);     // END_TEXT_COMMAND_THEFEED_POST_TICKER
}
} // namespace nat

enum
{
    CTRL_VEH_MOVE_LR = 59,
    CTRL_VEH_ACCELERATE = 71,
    CTRL_VEH_BRAKE = 72,
    CTRL_VEH_HANDBRAKE = 76
};

// ---- small helpers ----
static HMODULE g_module;
static char g_dir[MAX_PATH], g_ini[MAX_PATH], g_logPath[MAX_PATH];
static FILE* g_log;
static int g_logLines;

// One write per line: the background device scan also logs, so lines from two threads never interleave.
static void logf(const char* fmt, ...)
{
    FILE* log = g_log;
    if (!log || g_logLines > 20000)
        return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1024];
    int n = snprintf(line, sizeof line, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    if (n > 0 && n < (int)sizeof line)
        vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    _lock_file(log);
    fputs(line, log);
    fputc('\n', log);
    fflush(log);
    ++g_logLines;
    _unlock_file(log);
}
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float signf(float v) { return v < 0 ? -1.f : 1.f; }

// ---- exported live status & hot-reload state ----
static std::atomic<bool> g_stConnected{false};
static std::atomic<bool> g_stActive{false};
static std::atomic<int> g_stLastBtn{-1};
static std::atomic<ULONGLONG> g_stLastBtnMs{0};
static std::atomic<bool> g_stAimFixActive{false};
static std::atomic<bool> g_reloadRequested{false};
static SRWLOCK g_nameLock = SRWLOCK_INIT;
static char g_stDeviceName[MAX_PATH] = {};
// 32 real buttons + 4 virtual ones for the d-pad (POV hat): 32=up, 33=right, 34=down, 35=left.
static constexpr int kButtonCount = 36;
static bool g_buttonsNow[kButtonCount] = {};
static bool g_prevButtons[kButtonCount] = {};

// Fills the virtual button state: real buttons 0..31 plus the POV hat as buttons 32..35.

static void buildButtonState(const DIJOYSTATE2& js)
{
    for (int i = 0; i < 32; ++i)
        g_buttonsNow[i] = (js.rgbButtons[i] & 0x80) != 0;
    const DWORD pov = js.rgdwPOV[0];
    bool up = false, right = false, down = false, left = false;
    if (pov != 0xFFFFFFFF && pov != 0xFFFF)
    {
        const DWORD d = pov % 36000;
        up = d >= 31500 || d <= 4500;
        right = d >= 4500 && d <= 13500;
        down = d >= 13500 && d <= 22500;
        left = d >= 22500 && d <= 31500;
    }
    g_buttonsNow[32] = up;
    g_buttonsNow[33] = right;
    g_buttonsNow[34] = down;
    g_buttonsNow[35] = left;
}

static void setConnectedDeviceName(const char* name)
{
    AcquireSRWLockExclusive(&g_nameLock);
    if (name && *name)
        strncpy_s(g_stDeviceName, name, _TRUNCATE);
    else
        g_stDeviceName[0] = 0;
    ReleaseSRWLockExclusive(&g_nameLock);
}

static void recordButtonEdges(const DIJOYSTATE2& js, ULONGLONG now)
{
    (void)js;
    for (int i = 0; i < kButtonCount; ++i)
    {
        const bool down = g_buttonsNow[i];
        if (down && !g_prevButtons[i])
        {
            g_stLastBtn.store(i, std::memory_order_release);
            g_stLastBtnMs.store(now, std::memory_order_release);
        }
        g_prevButtons[i] = down;
    }
}

extern "C" __declspec(dllexport) int __cdecl G29Wheel_GetIniPath(char* outBuf, int bufLen)
{
    if (!outBuf || bufLen <= 0)
        return 0;
    if (!g_ini[0])
    {
        outBuf[0] = 0;
        return 0;
    }
    strncpy_s(outBuf, (size_t)bufLen, g_ini, _TRUNCATE);
    return (int)strlen(outBuf);
}

extern "C" __declspec(dllexport) int __cdecl G29Wheel_GetStatus(int* connected, int* active, int* lastPressedButton,
                                                                int* aimFixActive, char* deviceNameBuf, int bufLen)
{
    if (connected)
        *connected = g_stConnected.load(std::memory_order_acquire) ? 1 : 0;
    if (active)
        *active = g_stActive.load(std::memory_order_acquire) ? 1 : 0;
    if (lastPressedButton)
    {
        const int btn = g_stLastBtn.load(std::memory_order_acquire);
        const ULONGLONG ts = g_stLastBtnMs.load(std::memory_order_acquire);
        const ULONGLONG now = GetTickCount64();
        if (btn >= 0 && btn < 32 && ts > 0 && now >= ts && (now - ts) <= 5000ULL)
            *lastPressedButton = btn;
        else
            *lastPressedButton = -1;
    }
    if (aimFixActive)
        *aimFixActive = g_stAimFixActive.load(std::memory_order_acquire) ? 1 : 0;
    if (deviceNameBuf && bufLen > 0)
    {
        AcquireSRWLockShared(&g_nameLock);
        strncpy_s(deviceNameBuf, (size_t)bufLen, g_stDeviceName, _TRUNCATE);
        ReleaseSRWLockShared(&g_nameLock);
    }
    return 1;
}

extern "C" __declspec(dllexport) void __cdecl G29Wheel_RequestReload()
{
    g_reloadRequested.store(true, std::memory_order_release);
}

// ---- configuration & wheel presets ----
struct AxisCfg
{
    int axis;        // index into the joystick state, -1 = unused
    long minV, maxV; // raw value released / fully pressed (or full left / full right)
    float deadzone, antiDeadzone, gamma;
};

struct PresetDefaults
{
    const char* name;
    const char* deviceName;
    float wheelRange;
    float steeringLock;
    const char* steerAxis;
    long steerMin, steerMax;
    const char* throttleAxis;
    long throttleMin, throttleMax;
    const char* brakeAxis;
    long brakeMin, brakeMax;
    const char* clutchAxis;
    long clutchMin, clutchMax;
    float ffbStrength, springMax, damperStill, damperMoving;
};

static PresetDefaults presetDefaultsFor(const char* presetName)
{
    if (presetName && _stricmp(presetName, "LogitechPro") == 0)
    {
        return {"LogitechPro", "PRO", 1080.f, 540.f, "lX",  0,     65535, "lRx", 0, 65535,
                "lRy",         0,     65535,  "lRz", 0,     65535, 85.f,  70.f,  30.f, 15.f};
    }
    if (presetName && _stricmp(presetName, "ThrustmasterT300RS") == 0)
    {
        return {"ThrustmasterT300RS", "T300", 1080.f, 540.f, "lX",         0,     65535, "lRz", 65535, 0,
                "lY",                 65535,  0,      "rglSlider0", 65535, 0,     75.f,  55.f,  40.f,  12.f};
    }
    if (presetName && _stricmp(presetName, "LogitechG29") == 0)
    {
        return {"LogitechG29", "G29", 900.f, 540.f, "lX",         0,     65535, "lY", 65535, 0,
                "lRz",         65535, 11264, "rglSlider0", 65535, 0,     70.f,  55.f, 45.f,  12.f};
    }
    return {"Custom", "G29", 900.f, 540.f, "lX",         0,     65535, "lY", 65535, 0,
            "lRz",    65535, 11264, "rglSlider0", 65535, 0,     70.f,  55.f, 45.f,  12.f};
}

struct Config
{
    bool enable, notify, alwaysActive, diagnostics, steerInvert, blockCameraLook, driveWhileAiming;
    char preset[64];
    char deviceName[128], deviceGuid[64];
    float idleReleaseSec;
    int recenterButton; // 0..31, -1 = off
    int recenterKeyVk;  // Win32 VK code, 0 = off
    char recenterKeyName[32];
    AxisCfg steer, throttle, brake, clutch, handbrake;
    float wheelRange, steeringLock;
    int clutchControl, handbrakeControl;
    int button[kButtonCount];
    int sendKey[kButtonCount];   // VK to inject when this button goes down (0 = none)
    bool ffb;
    float ffbStrength, springMin, springMax, springFullKmh, damperStill, damperMoving, idleSpring, airborne;
    float slideAssist, slideThresholdDeg;
    // 1.2.0 dynamic force feedback (natives only, no game memory read)
    int ffbModel;      // 0 = classic speed-scaled spring, 1 = dynamic (force from the car's lateral acceleration)
    bool invertForce;  // flips the constant force if a wheel turns the wrong way
    float satStrength, satFullG;
    bool softLock;
    float softLockStrength, softLockRampDeg;
    float collisionStrength, collisionMinG;
    float roadDetailStrength, bumpStrength, bumpSensitivity; // road feel from the suspension
    bool physicsProbe;
    vphys::Offsets physOverride; // 0 = use the offset found in the game's code
    DWORD memSteerIn, memSteerAngle, memThrottle, memBrake;
};
static Config cfg;
// DFP/legacy Logitech fix: keep the effects alive and re-arm them when the driver stops them
static bool g_ffbAssert = true, g_constantRestart = false;

// ---- [SendKeys]: inject a keyboard key when a wheel button goes down ----
static int g_sendHoldMs = 60;
static bool g_sendPrev[kButtonCount] = {};
static int g_sendPendingVk = 0;
static ULONGLONG g_sendPendingAt = 0;

static int parseSendKey(const char* v)
{
    if (!v || !*v) return 0;
    while (*v == ' ' || *v == '\t') ++v;
    if (!*v) return 0;
    if ((v[0] == '0') && (v[1] == 'x' || v[1] == 'X'))
        return (int)strtol(v + 2, nullptr, 16);
    if ((v[0] == 'V' || v[0] == 'v') && (v[1] == 'K' || v[1] == 'k') && v[2] == '_') return (int)strtol(v + 3, nullptr, 16);
    if (v[1] == 0) // single character
    {
        SHORT sc = VkKeyScanA(v[0]);
        if (sc != -1) return sc & 0xFF;
    }
    if (!_stricmp(v, "SPACE")) return VK_SPACE;
    if (!_stricmp(v, "RETURN") || !_stricmp(v, "ENTER")) return VK_RETURN;
    if (!_stricmp(v, "TAB")) return VK_TAB;
    if (!_stricmp(v, "ESCAPE")) return VK_ESCAPE;
    return 0;
}

// Only inject while our own process owns the foreground window: never type into other apps.
static bool ownWindowFocused()
{
    const HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

static void injectKey(int vk, bool down)
{
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = (WORD)vk;
    in.ki.wScan = (WORD)MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof in);
}

static void processSendKeys(ULONGLONG now)
{
    if (g_sendPendingVk && now >= g_sendPendingAt)
    {
        injectKey(g_sendPendingVk, false);
        g_sendPendingVk = 0;
    }
    for (int i = 0; i < kButtonCount; ++i)
    {
        const bool down = g_buttonsNow[i];
        if (down && !g_sendPrev[i] && cfg.sendKey[i] > 0 && ownWindowFocused())
        {
            injectKey(cfg.sendKey[i], true);
            g_sendPendingVk = cfg.sendKey[i];
            g_sendPendingAt = now + (ULONGLONG)g_sendHoldMs;
            logf("sendkey: Button%d -> VK 0x%02X", i, cfg.sendKey[i]);
        }
        g_sendPrev[i] = down;
    }
}



static const char* kAxisNames[8] = {"lX", "lY", "lZ", "lRx", "lRy", "lRz", "rglSlider0", "rglSlider1"};
static int axisFromName(const char* s)
{
    if (!s || !*s)
        return -1;
    for (int i = 0; i < 8; ++i)
        if (_stricmp(s, kAxisNames[i]) == 0)
            return i;
    return -1;
}

static int parseVirtualKey(const char* s)
{
    if (!s)
        return 0;
    while (*s == ' ' || *s == '\t')
        ++s;
    if (!*s || _stricmp(s, "0") == 0 || _stricmp(s, "off") == 0 || _stricmp(s, "none") == 0 ||
        _stricmp(s, "disabled") == 0)
        return 0;
    if ((s[0] == 'F' || s[0] == 'f') && s[1] >= '1' && s[1] <= '9')
    {
        char* end = nullptr;
        long fn = strtol(s + 1, &end, 10);
        if (end && *end == 0 && fn >= 1 && fn <= 24)
            return VK_F1 + (int)(fn - 1);
    }
    if (_stricmp(s, "Home") == 0)
        return VK_HOME;
    if (_stricmp(s, "End") == 0)
        return VK_END;
    if (_stricmp(s, "Insert") == 0 || _stricmp(s, "Ins") == 0)
        return VK_INSERT;
    if (_stricmp(s, "Delete") == 0 || _stricmp(s, "Del") == 0)
        return VK_DELETE;
    if (_stricmp(s, "PageUp") == 0 || _stricmp(s, "PgUp") == 0)
        return VK_PRIOR;
    if (_stricmp(s, "PageDown") == 0 || _stricmp(s, "PgDn") == 0)
        return VK_NEXT;
    if (_stricmp(s, "Pause") == 0)
        return VK_PAUSE;
    if (_stricmp(s, "ScrollLock") == 0)
        return VK_SCROLL;
    if (_stricmp(s, "Space") == 0)
        return VK_SPACE;
    if (_stricmp(s, "Backspace") == 0)
        return VK_BACK;
    if (_stricmp(s, "Tab") == 0)
        return VK_TAB;
    if (s[1] == 0)
    {
        if (s[0] >= 'a' && s[0] <= 'z')
            return (int)(s[0] - 'a' + 'A');
        if ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '1' && s[0] <= '9'))
            return (int)s[0];
    }
    char* end = nullptr;
    long v = strtol(s, &end, 0);
    if (end != s && *end == 0 && v > 0 && v < 255)
        return (int)v;
    return 0;
}

static void iniStr(const char* sec, const char* key, const char* def, char* out, DWORD n)
{
    GetPrivateProfileStringA(sec, key, def, out, n, g_ini);
    // trim trailing blanks
    size_t len = strlen(out);
    while (len && (out[len - 1] == ' ' || out[len - 1] == '\t'))
        out[--len] = 0;
}
static float iniFloat(const char* sec, const char* key, float def)
{
    char b[64], d[64];
    snprintf(d, sizeof d, "%g", def);
    iniStr(sec, key, d, b, sizeof b);
    char* end = nullptr;
    double v = strtod(b, &end);
    return end == b ? def : (float)v;
}
static long iniLong(const char* sec, const char* key, long def)
{
    char b[64], d[64];
    snprintf(d, sizeof d, "%ld", def);
    iniStr(sec, key, d, b, sizeof b);
    char* end = nullptr;
    long v = strtol(b, &end, 0);
    return end == b ? def : v;
}
static void loadAxis(const char* sec, AxisCfg& a, const char* defAxis, long defMin, long defMax, float defDz)
{
    char b[32];
    iniStr(sec, "Axis", defAxis, b, sizeof b);
    a.axis = axisFromName(b);
    a.minV = iniLong(sec, "Min", defMin);
    a.maxV = iniLong(sec, "Max", defMax);
    a.deadzone = clampf(iniFloat(sec, "Deadzone", defDz), 0, .5f);
    a.antiDeadzone = clampf(iniFloat(sec, "AntiDeadzone", .25f), 0, .9f);
    a.gamma = clampf(iniFloat(sec, "Gamma", 1.f), .2f, 5.f);
}

static void setScanTarget(const char* name, const char* guid);
static void loadConfig()
{
    iniStr("General", "Preset", "Custom", cfg.preset, sizeof cfg.preset);
    const PresetDefaults pd = presetDefaultsFor(cfg.preset);

    cfg.enable = iniLong("General", "Enable", 1) != 0;
    cfg.blockCameraLook = iniLong("Camera", "BlockLookWhileDriving", 1) != 0;
    cfg.driveWhileAiming = iniLong("Experimental", "DriveWhileAiming", 1) != 0;
    logf("camera: block_look_while_driving=%d (native look axes only)", cfg.blockCameraLook);
    cfg.notify = iniLong("General", "ShowNotification", 1) != 0;
    cfg.alwaysActive = iniLong("General", "AlwaysActive", 0) != 0;
    cfg.diagnostics = iniLong("General", "LogDiagnostics", 1) != 0;
    cfg.idleReleaseSec = clampf(iniFloat("General", "IdleReleaseSeconds", 30.f), 1.f, 3600.f);
    iniStr("General", "DeviceName", pd.deviceName, cfg.deviceName, sizeof cfg.deviceName);
    iniStr("General", "DeviceGuid", "", cfg.deviceGuid, sizeof cfg.deviceGuid);

    long recBtn = iniLong("General", "RecenterButton", -1);
    cfg.recenterButton = (recBtn >= 0 && recBtn < kButtonCount) ? (int)recBtn : -1;
    iniStr("General", "RecenterKey", "0", cfg.recenterKeyName, sizeof cfg.recenterKeyName);
    cfg.recenterKeyVk = parseVirtualKey(cfg.recenterKeyName);

    loadAxis("Steering", cfg.steer, pd.steerAxis, pd.steerMin, pd.steerMax, 0.f);
    cfg.steerInvert = iniLong("Steering", "Invert", 0) != 0;
    cfg.wheelRange = clampf(iniFloat("Steering", "WheelRangeDegrees", pd.wheelRange), 40.f, 2000.f);
    cfg.steeringLock = clampf(iniFloat("Steering", "SteeringLockDegrees", pd.steeringLock), 40.f, cfg.wheelRange);
    loadAxis("Throttle", cfg.throttle, pd.throttleAxis, pd.throttleMin, pd.throttleMax, .03f);
    loadAxis("Brake", cfg.brake, pd.brakeAxis, pd.brakeMin, pd.brakeMax, .03f);
    loadAxis("Clutch", cfg.clutch, pd.clutchAxis, pd.clutchMin, pd.clutchMax, .05f);
    cfg.clutchControl = (int)iniLong("Clutch", "Control", 0);
    loadAxis("Handbrake", cfg.handbrake, "", 0, 65535, .05f);
    cfg.handbrakeControl = (int)iniLong("Handbrake", "Control", CTRL_VEH_HANDBRAKE);

    for (int i = 0; i < kButtonCount; ++i)
    {
        char k[16];
        snprintf(k, sizeof k, "Button%d", i);
        cfg.button[i] = (int)iniLong("Buttons", k, 0);
    }
    g_sendHoldMs = (int)iniLong("SendKeys", "HoldMs", 60);
    if (g_sendHoldMs < 10) g_sendHoldMs = 10;
    for (int i = 0; i < kButtonCount; ++i)
    {
        char k[16], v[32] = {};
        snprintf(k, sizeof k, "Button%d", i);
        iniStr("SendKeys", k, "", v, sizeof v);
        cfg.sendKey[i] = parseSendKey(v);
        if (cfg.sendKey[i] < 0) cfg.sendKey[i] = 0;
    }

    cfg.ffb = iniLong("ForceFeedback", "Enable", 1) != 0;
    cfg.ffbStrength = clampf(iniFloat("ForceFeedback", "Strength", pd.ffbStrength), 0, 100);
    cfg.springMin = clampf(iniFloat("ForceFeedback", "SpringMin", 8.f), 0, 100);
    cfg.springMax = clampf(iniFloat("ForceFeedback", "SpringMax", pd.springMax), 0, 100);
    cfg.springFullKmh = clampf(iniFloat("ForceFeedback", "SpringFullSpeedKmh", 90.f), 5, 400);
    cfg.damperStill = clampf(iniFloat("ForceFeedback", "DamperStill", pd.damperStill), 0, 100);
    cfg.damperMoving = clampf(iniFloat("ForceFeedback", "DamperMoving", pd.damperMoving), 0, 100);
    cfg.idleSpring = clampf(iniFloat("ForceFeedback", "IdleSpring", 25.f), 0, 100);
    cfg.airborne = clampf(iniFloat("ForceFeedback", "AirborneFactor", .4f), 0, 1);
    cfg.slideAssist = clampf(iniFloat("ForceFeedback", "SlideAssist", 1.f), 0, 2);
    cfg.slideThresholdDeg = clampf(iniFloat("ForceFeedback", "SlideThresholdDeg", 6.f), 0, 45);
    cfg.ffbModel = iniLong("ForceFeedback", "Model", 1) == 0 ? 0 : 1;
    cfg.invertForce = iniLong("ForceFeedback", "InvertForce", 0) != 0;
    cfg.satStrength = clampf(iniFloat("ForceFeedback", "SatStrength", 60.f), 0, 100);
    cfg.satFullG = clampf(iniFloat("ForceFeedback", "SatFullG", 1.f), .2f, 3.f);
    cfg.softLock = iniLong("ForceFeedback", "SoftLock", 1) != 0;
    cfg.softLockStrength = clampf(iniFloat("ForceFeedback", "SoftLockStrength", 100.f), 0, 100);
    cfg.softLockRampDeg = clampf(iniFloat("ForceFeedback", "SoftLockRampDeg", 6.f), 1, 45);
    cfg.collisionStrength = clampf(iniFloat("ForceFeedback", "CollisionStrength", 60.f), 0, 100);
    cfg.collisionMinG = clampf(iniFloat("ForceFeedback", "CollisionMinG", 5.f), 1, 40);
    cfg.roadDetailStrength = clampf(iniFloat("ForceFeedback", "RoadDetailStrength", 50.f), 0, 100);
    cfg.bumpStrength = clampf(iniFloat("ForceFeedback", "BumpStrength", 50.f), 0, 100);
    cfg.bumpSensitivity = clampf(iniFloat("ForceFeedback", "BumpSensitivity", 1.f), .2f, 5.f);

    cfg.physicsProbe = iniLong("Physics", "Probe", 1) != 0;
    vphys::Offsets& po = cfg.physOverride;
    po.wheelsPtr = (int32_t)iniLong("Physics", "WheelsPtrOffset", 0);
    po.numWheels = (int32_t)iniLong("Physics", "WheelCountOffset", 0);
    po.compression = (int32_t)iniLong("Physics", "WheelCompressionOffset", 0);
    po.angularVelocity = (int32_t)iniLong("Physics", "WheelAngularVelocityOffset", 0);
    po.tyreGrip = (int32_t)iniLong("Physics", "WheelTyreGripOffset", 0);
    po.wetGrip = (int32_t)iniLong("Physics", "WheelWetGripOffset", 0);
    po.load = (int32_t)iniLong("Physics", "WheelLoadOffset", 0);
    po.steeringAngle = (int32_t)iniLong("Physics", "WheelSteeringAngleOffset", 0);
    po.flags = (int32_t)iniLong("Physics", "WheelFlagsOffset", 0);

    cfg.memSteerIn = (DWORD)iniLong("Diagnostics", "SteeringInputOffset", 0x9ac);
    cfg.memSteerAngle = (DWORD)iniLong("Diagnostics", "SteeringAngleOffset", 0x9b4);
    cfg.memThrottle = (DWORD)iniLong("Diagnostics", "ThrottleOffset", 0x9bc);
    cfg.memBrake = (DWORD)iniLong("Diagnostics", "BrakeOffset", 0x9c0);

    g_ffbAssert = iniLong("ForceFeedback", "AssertEachSecond", 1) != 0;
    g_constantRestart = iniLong("ForceFeedback", "RestartConstant", 0) != 0;
    logf("config: preset='%s' enable=%d device='%s' guid='%s' lock=%g/%g idle=%gs always=%d aimFix=%d recBtn=%d recVk=0x%X ffb=%d strength=%g",
         pd.name, cfg.enable, cfg.deviceName, cfg.deviceGuid, cfg.steeringLock, cfg.wheelRange, cfg.idleReleaseSec,
         cfg.alwaysActive, cfg.driveWhileAiming, cfg.recenterButton, cfg.recenterKeyVk, cfg.ffb, cfg.ffbStrength);
    logf("config: steer=%s[%ld..%ld] throttle=%s[%ld..%ld] brake=%s[%ld..%ld] clutch=%s[%ld..%ld]->%d handbrake=%s[%ld..%ld]->%d",
         cfg.steer.axis < 0 ? "-" : kAxisNames[cfg.steer.axis], cfg.steer.minV, cfg.steer.maxV,
         cfg.throttle.axis < 0 ? "-" : kAxisNames[cfg.throttle.axis], cfg.throttle.minV, cfg.throttle.maxV,
         cfg.brake.axis < 0 ? "-" : kAxisNames[cfg.brake.axis], cfg.brake.minV, cfg.brake.maxV,
         cfg.clutch.axis < 0 ? "-" : kAxisNames[cfg.clutch.axis], cfg.clutch.minV, cfg.clutch.maxV, cfg.clutchControl,
         cfg.handbrake.axis < 0 ? "-" : kAxisNames[cfg.handbrake.axis], cfg.handbrake.minV, cfg.handbrake.maxV,
         cfg.handbrakeControl);
    logf("config: ffb model=%d invert=%d sat=%g@%gG softlock=%d(%g%%,%gdeg) collision=%g%%@%gG road=%g%% bump=%g%%x%g",
         cfg.ffbModel, cfg.invertForce, cfg.satStrength, cfg.satFullG, cfg.softLock, cfg.softLockStrength,
         cfg.softLockRampDeg, cfg.collisionStrength, cfg.collisionMinG, cfg.roadDetailStrength, cfg.bumpStrength,
         cfg.bumpSensitivity);
    setScanTarget(cfg.deviceName, cfg.deviceGuid);
}

// ---- DirectInput device ----
static IDirectInput8A* g_di;
static IDirectInputDevice8A* g_dev;
static IDirectInputEffect *g_spring, *g_damper, *g_constant, *g_collision, *g_bump;
static bool g_exclusive, g_hasFfb;
static ULONGLONG g_lastInitTry, g_lastFfbUpdate;
static long g_lastSpring = -1, g_lastOffset = 0x7fffffff, g_lastDamper = -1, g_lastConstant = 0x7fffffff;
static int g_readFailures;
// DirectInput reports every axis at mid-travel until the wheel sends its first report (a released
// pedal would read as half pressed). A pedal axis counts only once it has left that placeholder.
static bool g_axisPending[8];

struct Candidate
{
    GUID guid;
    bool found;
    int score;
    char name[MAX_PATH];
    // what to look for (a copy of the config, so a background scan never reads cfg while it is reloaded)
    char wantName[128], wantGuid[64];
    // quiet scan: the device lines are kept here and logged only when the scan finds a wheel
    bool quiet;
    int devices;
    char seen[6][192];
};
static void guidText(const GUID& g, char* out, size_t n)
{
    snprintf(out, n, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", g.Data1, g.Data2, g.Data3, g.Data4[0],
             g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}
static bool containsNoCase(const char* hay, const char* needle)
{
    if (!*needle)
        return false;
    size_t n = strlen(needle);
    for (; *hay; ++hay)
        if (_strnicmp(hay, needle, n) == 0)
            return true;
    return false;
}
static void setCandidateTarget(Candidate& c, const char* name, const char* guid)
{
    strncpy_s(c.wantName, name ? name : "", _TRUNCATE);
    strncpy_s(c.wantGuid, guid ? guid : "", _TRUNCATE);
}
static BOOL CALLBACK enumDevices(const DIDEVICEINSTANCEA* d, void* ctx)
{
    Candidate* c = (Candidate*)ctx;
    char g[64];
    guidText(d->guidInstance, g, sizeof g);
    int score = 0;
    if (c->wantGuid[0] && _stricmp(g, c->wantGuid) == 0)
        score = 100;
    else if (containsNoCase(d->tszProductName, c->wantName) || containsNoCase(d->tszInstanceName, c->wantName))
        score = 50;
    else if (GET_DIDEVICE_TYPE(d->dwDevType) == DI8DEVTYPE_DRIVING)
        score = 10;
    if (!c->quiet)
        logf("device: '%s' guid=%s type=0x%lX score=%d", d->tszProductName, g, d->dwDevType, score);
    else if (c->devices < 6)
        snprintf(c->seen[c->devices], sizeof c->seen[0], "device: '%s' guid=%s type=0x%lX score=%d", d->tszProductName, g,
                 d->dwDevType, score);
    ++c->devices;
    if (score > c->score)
    {
        c->score = score;
        c->guid = d->guidInstance;
        c->found = true;
        strncpy_s(c->name, d->tszProductName, _TRUNCATE);
    }
    return DIENUM_CONTINUE;
}
static BOOL CALLBACK findWindow(HWND w, LPARAM out)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(w) && !GetWindow(w, GW_OWNER))
    {
        *(HWND*)out = w;
        return FALSE;
    }
    return TRUE;
}
static void releaseEffect(IDirectInputEffect*& fx)
{
    if (fx)
    {
        fx->Stop();
        fx->Release();
        fx = nullptr;
    }
}
static void releaseDevice()
{
    releaseEffect(g_spring);
    releaseEffect(g_damper);
    releaseEffect(g_constant);
    releaseEffect(g_collision);
    releaseEffect(g_bump);
    if (g_dev)
    {
        g_dev->Unacquire();
        g_dev->Release();
        g_dev = nullptr;
    }
    g_hasFfb = g_exclusive = false;
    g_lastSpring = g_lastDamper = -1;
    g_lastOffset = g_lastConstant = 0x7fffffff;
    g_stConnected.store(false, std::memory_order_release);
    setConnectedDeviceName("");
}
// duration: INFINITE for the continuous effects, microseconds for a one-shot (not started here)
static IDirectInputEffect* createEffect(const GUID& type, const char* name, DWORD axisOffset, void* params,
                                        DWORD paramSize, DWORD duration, bool start)
{
    DWORD axes[1] = {axisOffset};
    LONG dir[1] = {0};
    DIEFFECT e = {};
    e.dwSize = sizeof e;
    e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    e.dwDuration = duration;
    e.dwGain = DI_FFNOMINALMAX;
    e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 1;
    e.rgdwAxes = axes;
    e.rglDirection = dir;
    e.cbTypeSpecificParams = paramSize;
    e.lpvTypeSpecificParams = params;
    IDirectInputEffect* fx = nullptr;
    HRESULT hr = g_dev->CreateEffect(type, &e, &fx, nullptr);
    if (FAILED(hr) || !fx)
    {
        logf("ffb: CreateEffect(%s) failed hr=0x%08lX", name, hr);
        return nullptr;
    }
    if (start)
    {
        hr = fx->Start(1, 0);
        if (FAILED(hr))
            logf("ffb: Start(%s) failed hr=0x%08lX", name, hr);
    }
    return fx;
}
static IDirectInputEffect* createCondition(const GUID& type, const char* name, DWORD axisOffset)
{
    DICONDITION c = {};
    c.dwPositiveSaturation = c.dwNegativeSaturation = DI_FFNOMINALMAX;
    return createEffect(type, name, axisOffset, &c, sizeof c, INFINITE, true);
}
// SetParameters, re-acquiring the wheel once if DirectInput lost it (alt-tab, VR compositor focus, ...).
static void setEffectParams(IDirectInputEffect* fx, DIEFFECT& e, DWORD flags)
{
    HRESULT hr = fx->SetParameters(&e, flags);
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTEXCLUSIVEACQUIRED || hr == DIERR_NOTACQUIRED)
    {
        if (SUCCEEDED(g_dev->Acquire()))
        {
            if (!(flags & DIEP_START))
                fx->Start(1, 0);
            fx->SetParameters(&e, flags);
        }
    }
}
static void setCondition(IDirectInputEffect* fx, long coefficient, long offset)
{
    if (!fx)
        return;
    DICONDITION c = {};
    c.lOffset = offset;
    c.lPositiveCoefficient = c.lNegativeCoefficient = coefficient;
    c.dwPositiveSaturation = c.dwNegativeSaturation = DI_FFNOMINALMAX;
    DIEFFECT e = {};
    e.dwSize = sizeof e;
    e.cbTypeSpecificParams = sizeof c;
    e.lpvTypeSpecificParams = &c;
    setEffectParams(fx, e, DIEP_TYPESPECIFICPARAMS);
}
static void setConstant(long magnitude)
{
    if (!g_constant)
        return;
    DICONSTANTFORCE cf = {};
    cf.lMagnitude = magnitude;
    DIEFFECT e = {};
    e.dwSize = sizeof e;
    e.cbTypeSpecificParams = sizeof cf;
    e.lpvTypeSpecificParams = &cf;
    setEffectParams(g_constant, e, DIEP_TYPESPECIFICPARAMS | (g_constantRestart ? DIEP_START : 0));
}
// Short periodic knocks (direction-free, so they can never pull the wheel the wrong way):
// collision = two heavy square beats; bump = one quick sine thump (kerbs, sidewalks, potholes, speed bumps).
static constexpr DWORD kCollisionPeriodUs = 100000, kCollisionDurationUs = 200000;
static constexpr DWORD kBumpPeriodUs = 50000, kBumpDurationUs = 75000;
static void playPeriodic(IDirectInputEffect* fx, DWORD magnitude, DWORD periodUs)
{
    if (!fx)
        return;
    DIPERIODIC p = {};
    p.dwMagnitude = magnitude > DI_FFNOMINALMAX ? DI_FFNOMINALMAX : magnitude;
    p.dwPeriod = periodUs;
    DIEFFECT e = {};
    e.dwSize = sizeof e;
    e.cbTypeSpecificParams = sizeof p;
    e.lpvTypeSpecificParams = &p;
    setEffectParams(fx, e, DIEP_TYPESPECIFICPARAMS | DIEP_START);
}
static void playCollision(DWORD magnitude) { playPeriodic(g_collision, magnitude, kCollisionPeriodUs); }
static void playBump(DWORD magnitude) { playPeriodic(g_bump, magnitude, kBumpPeriodUs); }
static void applyFfbGain()
{
    if (!g_dev || !g_hasFfb)
        return;
    DIPROPDWORD p = {};
    p.diph.dwSize = sizeof p;
    p.diph.dwHeaderSize = sizeof p.diph;
    p.diph.dwHow = DIPH_DEVICE;
    p.dwData = (DWORD)(clampf(cfg.ffbStrength, 0, 100) * 100.f);
    HRESULT hr = g_dev->SetProperty(DIPROP_FFGAIN, &p.diph);
    if (FAILED(hr))
        logf("ffb: SetProperty(DIPROP_FFGAIN) failed hr=0x%08lX", hr);
}
// known: the wheel the background scan already found (skips the slow enumeration on the game thread);
// nullptr: enumerate here, as 1.1.0 always did (first attempt after load or after a device change in the INI).
// Creates the five effects. Split from initDevice so they can be recreated when the driver
// invalidates them mid-session (Start() then fails with DIERR_OBJECTNOTFOUND, 0x80040205).
static void createEffects()
{
    if (!g_hasFfb || cfg.steer.axis < 0)
        return;
    const DWORD offset = (DWORD)cfg.steer.axis * 4; // DIJOFS_X.. are consecutive LONGs
    g_spring = createCondition(GUID_Spring, "spring", offset);
    g_damper = createCondition(GUID_Damper, "damper", offset);
    DICONSTANTFORCE cf = {};
    g_constant = createEffect(GUID_ConstantForce, "constant", offset, &cf, sizeof cf, INFINITE, true);
    DIPERIODIC p = {};
    p.dwPeriod = kCollisionPeriodUs;
    g_collision = createEffect(GUID_Square, "collision", offset, &p, sizeof p, kCollisionDurationUs, false);
    DIPERIODIC pb = {};
    pb.dwPeriod = kBumpPeriodUs;
    g_bump = createEffect(GUID_Sine, "bump", offset, &pb, sizeof pb, kBumpDurationUs, false);
    logf("ffb: spring=%d damper=%d constant=%d collision=%d bump=%d", g_spring != nullptr, g_damper != nullptr,
         g_constant != nullptr, g_collision != nullptr, g_bump != nullptr);
}
static void recreateEffects()
{
    if (!g_dev || !g_hasFfb)
        return;
    releaseEffect(g_spring);
    releaseEffect(g_damper);
    releaseEffect(g_constant);
    releaseEffect(g_collision);
    releaseEffect(g_bump);
    const HRESULT hr = g_dev->Acquire();
    logf("ffb: recreando efectos tras perdida del dispositivo (acquire=0x%08lX)", (unsigned long)hr);
    createEffects();
    applyFfbGain();
    g_lastSpring = g_lastDamper = -1;
    g_lastConstant = 0x7fffffff;
    g_lastOffset = 0x7fffffff;
}

static bool initDevice(const Candidate* known)
{
    g_lastInitTry = GetTickCount64();
    HRESULT hr;
    if (!g_di)
    {
        hr = DirectInput8Create(g_module, DIRECTINPUT_VERSION, IID_IDirectInput8A, (void**)&g_di, nullptr);
        if (FAILED(hr) || !g_di)
        {
            logf("DirectInput8Create failed hr=0x%08lX", hr);
            return false;
        }
    }
    Candidate c = {};
    if (known)
    {
        c = *known;
        for (int i = 0; i < c.devices && i < 6; ++i)
            logf("%s", c.seen[i]);
    }
    else
    {
        setCandidateTarget(c, cfg.deviceName, cfg.deviceGuid);
        g_di->EnumDevices(DI8DEVCLASS_GAMECTRL, enumDevices, &c, DIEDFL_ATTACHEDONLY);
    }
    if (!c.found)
    {
        logf("no steering wheel found (looked for '%s')", cfg.deviceName);
        return false;
    }
    hr = g_di->CreateDevice(c.guid, &g_dev, nullptr);
    if (FAILED(hr) || !g_dev)
    {
        logf("CreateDevice failed hr=0x%08lX", hr);
        g_dev = nullptr;
        return false;
    }
    if (known)
        logf("wheel: opening '%s' found by the background scan (score %d)", c.name, c.score);
    g_dev->SetDataFormat(&c_dfDIJoystick2);

    HWND wnd = nullptr;
    EnumWindows(findWindow, (LPARAM)&wnd);
    if (!wnd)
        wnd = GetForegroundWindow();
    g_exclusive = false;
    if (cfg.ffb && wnd)
    {
        hr = g_dev->SetCooperativeLevel(wnd, DISCL_BACKGROUND | DISCL_EXCLUSIVE);
        g_exclusive = SUCCEEDED(hr);
        if (!g_exclusive)
            logf("exclusive access refused hr=0x%08lX (force feedback off)", hr);
    }
    if (!g_exclusive)
    {
        hr = g_dev->SetCooperativeLevel(wnd ? wnd : GetDesktopWindow(), DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        if (FAILED(hr))
            logf("SetCooperativeLevel failed hr=0x%08lX", hr);
    }

    DIPROPRANGE range = {};
    range.diph.dwSize = sizeof range;
    range.diph.dwHeaderSize = sizeof range.diph;
    range.diph.dwHow = DIPH_DEVICE;
    range.lMin = 0;
    range.lMax = 65535;
    g_dev->SetProperty(DIPROP_RANGE, &range.diph);

    DIDEVCAPS caps = {};
    caps.dwSize = sizeof caps;
    g_dev->GetCapabilities(&caps);
    g_hasFfb = g_exclusive && (caps.dwFlags & DIDC_FORCEFEEDBACK) != 0;
    if (g_hasFfb)
    {
        DIPROPDWORD p = {};
        p.diph.dwSize = sizeof p;
        p.diph.dwHeaderSize = sizeof p.diph;
        p.diph.dwHow = DIPH_DEVICE;
        p.dwData = DIPROPAUTOCENTER_OFF;
        g_dev->SetProperty(DIPROP_AUTOCENTER, &p.diph);
        applyFfbGain();
    }
    hr = g_dev->Acquire();
    logf("wheel: '%s' axes=%lu buttons=%lu ffb=%d exclusive=%d acquire=0x%08lX", c.name, caps.dwAxes, caps.dwButtons,
         g_hasFfb, g_exclusive, hr);
    createEffects();
    g_readFailures = 0;
    for (bool& pending : g_axisPending)
        pending = true;
    memset(g_prevButtons, 0, sizeof g_prevButtons);
    g_stConnected.store(true, std::memory_order_release);
    setConnectedDeviceName(c.name);
    return true;
}
static bool readDevice(DIJOYSTATE2& s)
{
    if (!g_dev)
        return false;
    HRESULT hr = g_dev->Poll();
    if (FAILED(hr))
    {
        hr = g_dev->Acquire();
        if (hr == DIERR_UNPLUGGED)
        {
            // Physically gone: no point retrying Acquire every frame. The background scan finds it again.
            logf("wheel unplugged (Acquire hr=0x%08lX): releasing device, background scan takes over", hr);
            releaseDevice();
            return false;
        }
        if (SUCCEEDED(hr))
        {
            g_dev->Poll();
            if (g_spring)
                g_spring->Start(1, 0);
            if (g_damper)
                g_damper->Start(1, 0);
            if (g_constant)
                g_constant->Start(1, 0);
            g_lastSpring = g_lastDamper = -1;
            g_lastConstant = 0x7fffffff;
        }
    }
    hr = g_dev->GetDeviceState(sizeof s, &s);
    if (FAILED(hr))
    {
        if (hr == DIERR_UNPLUGGED)
        {
            logf("wheel unplugged (GetDeviceState hr=0x%08lX): releasing device, background scan takes over", hr);
            releaseDevice();
            return false;
        }
        if (++g_readFailures == 1)
            logf("wheel read failed hr=0x%08lX", hr);
        if (g_readFailures > 300)
        {
            logf("wheel lost: releasing device, will look for it again");
            releaseDevice();
        }
        return false;
    }
    if (g_readFailures)
        logf("wheel read recovered after %d failures", g_readFailures);
    g_readFailures = 0;
    return true;
}
// +1 when "steer right in the game" is the positive direction of the raw axis, -1 when the axis or Invert flips it.
static float steerAxisDir()
{
    float d = cfg.steer.maxV >= cfg.steer.minV ? 1.f : -1.f;
    return cfg.steerInvert ? -d : d;
}
// Constant force in game terms (percent, + pushes the wheel to the right) -> DirectInput magnitude.
// On Logitech wheels a positive magnitude turns the wheel towards the negative end of the axis (left);
// [ForceFeedback] InvertForce=1 flips it for a wheel that does the opposite.
static long constantMagnitude(float forceRightPct)
{
    float m = -clampf(forceRightPct, -100, 100) * 100.f * steerAxisDir();
    if (cfg.invertForce)
        m = -m;
    return (long)m;
}
static void updateFfb(float springPct, float offsetAxis, float damperPct, float constantRightPct)
{
    if (!g_hasFfb)
        return;
    const ULONGLONG now = GetTickCount64();
    // Once a second: re-assert AUTOCENTER=OFF + gain and re-arm any effect the driver left stopped. On a
    // Driving Force Pro (and other legacy Logitech wheels) the effects are created and started, but in game
    // they end up in DIEGES_NOTPLAYING and nothing is felt; re-arming fixes it (issues: DFP FFB report).
    static ULONGLONG lastAssert = 0;
    if (g_ffbAssert && now - lastAssert >= 1000)
    {
        lastAssert = now;
        DIPROPDWORD base = {};
        base.diph.dwSize = sizeof base;
        base.diph.dwHeaderSize = sizeof base.diph;
        base.diph.dwHow = DIPH_DEVICE;
        DIPROPDWORD ac = base, gain = base;
        ac.dwData = DIPROPAUTOCENTER_OFF;
        g_dev->SetProperty(DIPROP_AUTOCENTER, &ac.diph);
        applyFfbGain();
        g_dev->GetProperty(DIPROP_AUTOCENTER, &ac.diph);
        g_dev->GetProperty(DIPROP_FFGAIN, &gain.diph);
        DWORD constStatus = 0xFFFFFFFF, springStatus = 0xFFFFFFFF, damperStatus = 0xFFFFFFFF;
        if (g_constant) g_constant->GetEffectStatus(&constStatus);
        if (g_spring) g_spring->GetEffectStatus(&springStatus);
        if (g_damper) g_damper->GetEffectStatus(&damperStatus);
        const HRESULT constRestart = (constStatus == 0 && g_constant) ? g_constant->Start(1, 0) : 0x7FFFFFFF;
        const HRESULT springRestart = (springStatus == 0 && g_spring) ? g_spring->Start(1, 0) : 0x7FFFFFFF;
        const HRESULT damperRestart = (damperStatus == 0 && g_damper) ? g_damper->Start(1, 0) : 0x7FFFFFFF;
        // If the driver destroyed the effect objects, Start() cannot bring them back: recreate everything.
        auto needsRecreate = [](HRESULT hr) { return hr != 0x7FFFFFFF && FAILED(hr); };
        if (needsRecreate(constRestart) || needsRecreate(springRestart) || needsRecreate(damperRestart))
        {
            logf("ffb: restarts fallidos (0x%08lX/0x%08lX/0x%08lX)", (unsigned long)constRestart,
                 (unsigned long)springRestart, (unsigned long)damperRestart);
            recreateEffects();
        }
        static ULONGLONG lastLog = 0;
        const bool restarted = constRestart != 0x7FFFFFFF || springRestart != 0x7FFFFFFF || damperRestart != 0x7FFFFFFF;
        if (restarted || now - lastLog >= 60000)
        {
            lastLog = now;
            logf("ffb: autocenter=%lu gain=%lu const=0x%08lX spring=0x%08lX damper=0x%08lX restarts=0x%08lX/0x%08lX/0x%08lX",
                 (unsigned long)ac.dwData, (unsigned long)gain.dwData, (unsigned long)constStatus, (unsigned long)springStatus,
                 (unsigned long)damperStatus, (unsigned long)constRestart, (unsigned long)springRestart, (unsigned long)damperRestart);
        }
    }
    const long constant = constantMagnitude(constantRightPct);
    // The constant force carries the soft lock: never hold back its release, not even for the 16 ms rate limit.
    if (constant != g_lastConstant &&
        (g_lastConstant == 0x7fffffff || constant == 0 || labs(constant - g_lastConstant) >= 50))
    {
        setConstant(constant);
        g_lastConstant = constant;
    }
    if (now - g_lastFfbUpdate < 16)
        return;
    const long spring = (long)(clampf(springPct, 0, 100) * 100.f);
    const long offset = (long)(clampf(offsetAxis, -1, 1) * 10000.f);
    const long damper = (long)(clampf(damperPct, 0, 100) * 100.f);
    if (labs(spring - g_lastSpring) >= 50 || labs(offset - g_lastOffset) >= 50)
    {
        setCondition(g_spring, spring, offset);
        g_lastSpring = spring;
        g_lastOffset = offset;
        g_lastFfbUpdate = now;
    }
    if (labs(damper - g_lastDamper) >= 50)
    {
        setCondition(g_damper, damper, 0);
        g_lastDamper = damper;
        g_lastFfbUpdate = now;
    }
}

// ---- finding the wheel while it is absent (1.1.1) ----
// 1.1.0 called initDevice() on the game thread every 3 s while no wheel was attached; EnumDevices blocked the frame
// for ~100-150 ms each time (micro-stutter). Now:
//  * the first attempt after load / after a device change in the INI still runs here, once (as before);
//  * after that a thread-pool work item enumerates in the background (own DirectInput instance, no COM init);
//  * the game thread only polls an atomic flag and opens the wheel (without enumerating) once it has been seen.
// With the wheel connected nothing of this runs: the device path is the 1.1.0 one.
static ULONGLONG g_scanIntervalMs = 2000;    // background enumeration period while the wheel is absent
static ULONGLONG g_openBackoffBaseMs = 3000; // after a failed open of a scanned wheel: 3, 6, 12 .. 60 s
static bool scanAttachedWheel(Candidate& c);
static bool (*g_scanFn)(Candidate&) = scanAttachedWheel; // the enumeration itself (replaceable in the bench build)
static bool (*g_openFn)(const Candidate*) = initDevice;  // replaceable in the bench build
static SRWLOCK g_scanLock = SRWLOCK_INIT;     // guards g_scanTarget and g_scanResult
static Candidate g_scanTarget, g_scanResult;
static std::atomic<unsigned> g_scanGen{1};      // bumped when the device settings change
static std::atomic<unsigned> g_scanResultGen{0};
static std::atomic<bool> g_scanBusy{false}, g_scanReady{false}, g_scanStop{false};
static std::atomic<unsigned> g_scanCount{0};
static std::atomic<ULONGLONG> g_scanLastMs{0};
static PTP_WORK g_scanWork;
static TP_CALLBACK_ENVIRON g_scanEnv;
static bool g_scanEnvInit, g_scanUnavailable;
static bool g_syncInitPending = true; // the one synchronous attempt (load / device change in the INI)
static bool g_absentLogged;
static ULONGLONG g_lastScanSubmit, g_nextOpenAllowed;
static int g_openFailures;

static void setScanTarget(const char* name, const char* guid)
{
    AcquireSRWLockExclusive(&g_scanLock);
    setCandidateTarget(g_scanTarget, name, guid);
    ReleaseSRWLockExclusive(&g_scanLock);
}

// Runs on the worker: a DirectInput instance of its own, created and released per scan.
static bool scanAttachedWheel(Candidate& c)
{
    static std::atomic<bool> errorLogged{false};
    IDirectInput8A* di = nullptr;
    HRESULT hr = DirectInput8Create(g_module, DIRECTINPUT_VERSION, IID_IDirectInput8A, (void**)&di, nullptr);
    if (FAILED(hr) || !di)
    {
        if (!errorLogged.exchange(true))
            logf("background scan: DirectInput8Create failed hr=0x%08lX", hr);
        return false;
    }
    hr = di->EnumDevices(DI8DEVCLASS_GAMECTRL, enumDevices, &c, DIEDFL_ATTACHEDONLY);
    di->Release();
    if (FAILED(hr) && !errorLogged.exchange(true))
        logf("background scan: EnumDevices failed hr=0x%08lX", hr);
    return SUCCEEDED(hr);
}

static VOID CALLBACK scanWorkCallback(PTP_CALLBACK_INSTANCE, PVOID, PTP_WORK)
{
    if (!g_scanStop.load(std::memory_order_acquire))
    {
        const unsigned gen = g_scanGen.load(std::memory_order_acquire);
        Candidate c = {};
        AcquireSRWLockShared(&g_scanLock);
        setCandidateTarget(c, g_scanTarget.wantName, g_scanTarget.wantGuid);
        ReleaseSRWLockShared(&g_scanLock);
        c.quiet = true;
        const ULONGLONG t0 = GetTickCount64();
        const bool ok = g_scanFn && g_scanFn(c);
        g_scanLastMs.store(GetTickCount64() - t0, std::memory_order_relaxed);
        g_scanCount.fetch_add(1, std::memory_order_relaxed);
        if (ok && c.found && !g_scanStop.load(std::memory_order_acquire))
        {
            AcquireSRWLockExclusive(&g_scanLock);
            g_scanResult = c;
            ReleaseSRWLockExclusive(&g_scanLock);
            g_scanResultGen.store(gen, std::memory_order_release);
            g_scanReady.store(true, std::memory_order_release);
        }
    }
    g_scanBusy.store(false, std::memory_order_release);
}

static bool submitScan(ULONGLONG now)
{
    if (!g_scanWork && !g_scanUnavailable)
    {
        InitializeThreadpoolEnvironment(&g_scanEnv);
        g_scanEnvInit = true;
        // Keeps this module loaded while a scan runs, so unloading the ASI never pulls code from under the worker.
        SetThreadpoolCallbackLibrary(&g_scanEnv, g_module);
        g_scanWork = CreateThreadpoolWork(scanWorkCallback, nullptr, &g_scanEnv);
        if (!g_scanWork)
        {
            g_scanUnavailable = true;
            logf("background scan unavailable (CreateThreadpoolWork error %lu): searching on the game thread every 30 s",
                 GetLastError());
        }
    }
    if (!g_scanWork)
        return false;
    g_lastScanSubmit = now;
    g_scanBusy.store(true, std::memory_order_release);
    SubmitThreadpoolWork(g_scanWork);
    return true;
}

// Called on DLL unload while the game keeps running (inDllMain) and by the bench.
// In DllMain no scan can be running on another thread: SetThreadpoolCallbackLibrary holds a module reference while
// a callback runs, so DLL_PROCESS_DETACH cannot happen then. If the last reference is dropped by the pool itself
// right after a scan, the callback already cleared g_scanBusy (its last statement) and there is nothing to wait for.
// g_scanBusy still set in DllMain therefore means "queued, not started": the wait cancels it and returns at once.
static void stopDeviceScan(bool inDllMain)
{
    g_scanStop.store(true, std::memory_order_release);
    if (g_scanWork)
    {
        if (!inDllMain || g_scanBusy.load(std::memory_order_acquire))
            WaitForThreadpoolWorkCallbacks(g_scanWork, TRUE);
        CloseThreadpoolWork(g_scanWork);
        g_scanWork = nullptr;
    }
    if (g_scanEnvInit)
    {
        DestroyThreadpoolEnvironment(&g_scanEnv);
        g_scanEnvInit = false;
    }
    g_scanBusy.store(false, std::memory_order_release);
}

// The INI changed the device (or force feedback needs a fresh open): one synchronous attempt, as 1.1.0 did.
static void restartDeviceSearch()
{
    g_scanGen.fetch_add(1, std::memory_order_acq_rel);
    g_scanReady.store(false, std::memory_order_release);
    g_syncInitPending = true;
    g_absentLogged = false;
    g_openFailures = 0;
    g_nextOpenAllowed = 0;
}

// Game thread, only while no wheel is open.
static void deviceSearchTick(ULONGLONG now)
{
    if (g_syncInitPending)
    {
        g_syncInitPending = false;
        if (g_openFn && g_openFn(nullptr))
            return;
    }
    if (g_scanUnavailable)
    {
        if (now - g_lastInitTry >= 30000ULL && g_openFn)
            g_openFn(nullptr);
        return;
    }
    if (!g_absentLogged)
    {
        g_absentLogged = true;
        g_scanReady.store(false, std::memory_order_release); // nothing left over from an earlier absence
        logf("wheel absent: background scan every %llu ms (the game thread no longer enumerates devices)",
             g_scanIntervalMs);
    }
    if (g_scanReady.exchange(false, std::memory_order_acq_rel))
    {
        Candidate c = {};
        AcquireSRWLockShared(&g_scanLock);
        c = g_scanResult;
        ReleaseSRWLockShared(&g_scanLock);
        if (g_scanResultGen.load(std::memory_order_acquire) == g_scanGen.load(std::memory_order_acquire) &&
            now >= g_nextOpenAllowed)
        {
            logf("background scan: wheel '%s' attached (scan #%u took %llu ms off the game thread)", c.name,
                 g_scanCount.load(std::memory_order_relaxed), g_scanLastMs.load(std::memory_order_relaxed));
            if (g_openFn && g_openFn(&c))
            {
                g_openFailures = 0;
                g_absentLogged = false;
                return;
            }
            ++g_openFailures;
            const int shift = g_openFailures < 5 ? g_openFailures - 1 : 4;
            ULONGLONG wait = g_openBackoffBaseMs << shift;
            if (wait > 60000ULL)
                wait = 60000ULL;
            g_nextOpenAllowed = now + wait;
            logf("background scan: could not open it (attempt %d), next try in %llu ms", g_openFailures, wait);
        }
    }
    if (!g_scanBusy.load(std::memory_order_acquire) && now >= g_nextOpenAllowed &&
        (g_lastScanSubmit == 0 || now - g_lastScanSubmit >= g_scanIntervalMs))
        submitScan(now);
}

// ---- Recenter trigger (wheel button + optional keyboard key, 600ms debounce) ----
static constexpr ULONGLONG kRecenterDebounceMs = 600;
static ULONGLONG g_lastRecenterMs = 0;
static bool g_prevRecenterBtn = false;
static bool g_prevRecenterKey = false;

static bool triggerGtavxrRecenter(const char* source)
{
    using RecenterFn = int(__cdecl*)();
    HMODULE bridge = GetModuleHandleA("gtavxr_native_openxr.dll");
    RecenterFn fn = bridge ? reinterpret_cast<RecenterFn>(GetProcAddress(bridge, "GtavxrRequestRecenter1")) : nullptr;
    if (!fn)
    {
        logf("recenter: gtavxr_native_openxr.dll!GtavxrRequestRecenter1 missing (source=%s bridge=%p) - "
             "the installed bridge has no recenter export",
             source ? source : "?", bridge);
        return false;
    }
    const int rc = fn();
    logf("recenter: GtavxrRequestRecenter1() called via %s -> rc=%d (queued; the bridge logs RECENTER_TRIGGERED / "
         "RECENTER_PULSE_DONE in xr.log)",
         source ? source : "?", rc);
    return rc == 0;
}

static bool processRecenterInput(bool btnDown, bool keyDown, ULONGLONG now, bool (*triggerFn)(const char*))
{
    const bool btnEdge = btnDown && !g_prevRecenterBtn;
    const bool keyEdge = keyDown && !g_prevRecenterKey;
    g_prevRecenterBtn = btnDown;
    g_prevRecenterKey = keyDown;
    if (!btnEdge && !keyEdge)
        return false;
    if (g_lastRecenterMs != 0 && now >= g_lastRecenterMs && (now - g_lastRecenterMs) < kRecenterDebounceMs)
        return false;
    g_lastRecenterMs = now;
    if (triggerFn)
        triggerFn(btnEdge ? "wheel_button" : "keyboard");
    return true;
}

static bool isProcessKeyPressed(int vk)
{
    if (vk <= 0 || vk >= 255)
        return false;
    if ((GetAsyncKeyState(vk) & 0x8000) == 0)
        return false;
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) ||
        (GetAsyncKeyState(VK_SHIFT) & 0x8000))
        return false;
    HWND fg = GetForegroundWindow();
    if (!fg)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

// ---- INI hot-reload (every 500ms or immediately on G29Wheel_RequestReload) ----
static FILETIME g_iniWriteTime = {};
static bool g_hasIniWriteTime = false;
static ULONGLONG g_lastIniCheckMs = 0;

static bool queryIniWriteTime(FILETIME& out)
{
    if (!g_ini[0])
        return false;
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExA(g_ini, GetFileExInfoStandard, &fad))
        return false;
    out = fad.ftLastWriteTime;
    return true;
}

static void recordInitialIniWriteTime()
{
    FILETIME ft = {};
    g_hasIniWriteTime = queryIniWriteTime(ft);
    if (g_hasIniWriteTime)
        g_iniWriteTime = ft;
    g_lastIniCheckMs = GetTickCount64();
}

static void syncAimDriveFix(bool allowLiveHook)
{
    const bool want = cfg.enable && cfg.driveWhileAiming;
    if (want)
    {
        if (!aim_drive_fix::isInstalled() && allowLiveHook)
            aim_drive_fix::installOnMainModule(logf);
    }
    else
    {
        if (aim_drive_fix::isInstalled())
            aim_drive_fix::uninstall(false);
    }
    g_stAimFixActive.store(aim_drive_fix::isActive(), std::memory_order_release);
}

static bool checkHotReload(ULONGLONG now, bool allowLiveHook = true)
{
    const bool forced = g_reloadRequested.exchange(false, std::memory_order_acq_rel);
    bool fileChanged = false;
    if (!forced && (now - g_lastIniCheckMs) >= 500ULL)
    {
        g_lastIniCheckMs = now;
        FILETIME ft = {};
        if (queryIniWriteTime(ft))
        {
            if (!g_hasIniWriteTime || CompareFileTime(&ft, &g_iniWriteTime) != 0)
            {
                fileChanged = true;
                g_iniWriteTime = ft;
                g_hasIniWriteTime = true;
            }
        }
    }
    else if (forced)
    {
        g_lastIniCheckMs = now;
        FILETIME ft = {};
        if (queryIniWriteTime(ft))
        {
            g_iniWriteTime = ft;
            g_hasIniWriteTime = true;
        }
    }

    if (!forced && !fileChanged)
        return false;

    char oldName[128], oldGuid[64];
    strncpy_s(oldName, cfg.deviceName, _TRUNCATE);
    strncpy_s(oldGuid, cfg.deviceGuid, _TRUNCATE);
    const bool oldFfb = cfg.ffb;
    const float oldStrength = cfg.ffbStrength;
    const int oldSteerAxis = cfg.steer.axis;

    loadConfig();

    const bool deviceChanged = _stricmp(oldName, cfg.deviceName) != 0 || _stricmp(oldGuid, cfg.deviceGuid) != 0;
    const bool ffbReinit = (oldFfb != cfg.ffb) || (cfg.ffb && oldSteerAxis != cfg.steer.axis);
    if (deviceChanged || ffbReinit)
    {
        if (g_dev)
        {
            logf("config reload: re-opening device (deviceChanged=%d ffbReinit=%d)", deviceChanged, ffbReinit);
            releaseDevice();
        }
        restartDeviceSearch();
    }
    else if (g_dev && g_hasFfb && fabsf(cfg.ffbStrength - oldStrength) > 0.01f)
    {
        applyFfbGain();
    }

    syncAimDriveFix(allowLiveHook);

    if (!cfg.enable)
    {
        g_stActive.store(false, std::memory_order_release);
        aim_drive_fix::clearWheelState();
    }

    logf("config reloaded");
    return true;
}

// ---- input shaping ----
static long axisRaw(const DIJOYSTATE2& s, int axis)
{
    switch (axis)
    {
    case 0: return s.lX;
    case 1: return s.lY;
    case 2: return s.lZ;
    case 3: return s.lRx;
    case 4: return s.lRy;
    case 5: return s.lRz;
    case 6: return s.rglSlider[0];
    case 7: return s.rglSlider[1];
    }
    return 0;
}
// 0 = released, 1 = fully pressed
static float pedal(const DIJOYSTATE2& s, const AxisCfg& a)
{
    if (a.axis < 0 || a.maxV == a.minV)
        return 0;
    const long raw = axisRaw(s, a.axis);
    if (g_axisPending[a.axis])
    {
        if (raw == 32767 || raw == 32768)
            return 0;
        g_axisPending[a.axis] = false;
    }
    float v = clampf((float)(raw - a.minV) / (float)(a.maxV - a.minV), 0, 1);
    if (v <= a.deadzone)
        return 0;
    v = (v - a.deadzone) / (1.f - a.deadzone);
    return powf(v, a.gamma);
}
// -1 = full left, +1 = full right, over the configured steering lock
static float steering(const DIJOYSTATE2& s)
{
    const AxisCfg& a = cfg.steer;
    if (a.axis < 0 || a.maxV == a.minV)
        return 0;
    float v = clampf((float)(axisRaw(s, a.axis) - a.minV) / (float)(a.maxV - a.minV), 0, 1) * 2.f - 1.f;
    v = clampf(v * cfg.wheelRange / cfg.steeringLock, -1, 1);
    if (cfg.steerInvert)
        v = -v;
    float m = fabsf(v);
    if (m <= a.deadzone)
        return 0;
    m = powf((m - a.deadzone) / (1.f - a.deadzone), a.gamma);
    return signf(v) * m;
}
// The game reads these controls through a dead zone; the anti-dead-zone keeps the response linear from zero.
static float withAntiDeadzone(float v, float adz)
{
    const float m = fabsf(v);
    if (m < .002f)
        return 0;
    return signf(v) * (adz + (1.f - adz) * m);
}

// ---- game state ----
static bool g_active, g_wasDriving, g_notified, g_faulted;
static int g_vehicle;
static float g_refSteer, g_refThrottle, g_refBrake, g_refHandbrake;
static ULONGLONG g_lastChange, g_lastDiag;
static int g_starts, g_diagLines;

static bool readFloat(const BYTE* p, float& out)
{
    __try
    {
        out = *(const float*)p;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}
// ---- wheel physics probe (1.2.0, read-only): offsets found in the game's code at script start ----
static vphys::Offsets g_physAuto;
static bool g_physScanned;

static void scanPhysicsOffsets()
{
    if (g_physScanned)
        return;
    g_physScanned = true;
    const ULONGLONG t0 = GetTickCount64();
    g_physAuto = vphys::scanOffsets(reinterpret_cast<const uint8_t*>(GetModuleHandleA(nullptr)), logf);
    const vphys::Offsets& o = g_physAuto;
    logf("physics: offsets found in the game code in %llu ms: wheelsPtr=0x%X count=0x%X | wheel: compression=0x%X "
         "angVel=0x%X grip=0x%X wetGrip=0x%X load=0x%X steerAngle=0x%X flags=0x%X (0 = pattern not found)",
         GetTickCount64() - t0, o.wheelsPtr, o.numWheels, o.compression, o.angularVelocity, o.tyreGrip, o.wetGrip,
         o.load, o.steeringAngle, o.flags);
}

// An offset written in [Physics] wins over the one found in the code.
static vphys::Offsets effectivePhysOffsets()
{
    vphys::Offsets o = g_physAuto;
    const vphys::Offsets& ov = cfg.physOverride;
    auto pick = [](int32_t& dst, int32_t over) {
        if (over > 0)
            dst = over;
    };
    pick(o.wheelsPtr, ov.wheelsPtr);
    pick(o.numWheels, ov.numWheels);
    pick(o.compression, ov.compression);
    pick(o.angularVelocity, ov.angularVelocity);
    pick(o.tyreGrip, ov.tyreGrip);
    pick(o.wetGrip, ov.wetGrip);
    pick(o.load, ov.load);
    pick(o.steeringAngle, ov.steeringAngle);
    pick(o.flags, ov.flags);
    return o;
}

// ---- road feel from the suspension (1.2.0) ----
// Wheel order seen in GTAVXR 1.0.5 logs: 0 = front left, 1 = front right, 2/3 = rear (2-wheelers: 2 wheels).
struct RoadFeel
{
    bool valid;
    int veh;
    LARGE_INTEGER t;
    float comp[vphys::kMaxWheels];
    float detail;    // held one-sided pull, percent, + = to the right
    float peakSpeed; // fastest suspension movement since the last log line, m/s
    ULONGLONG lastBumpMs;
    int failures;
    bool failLogged;
};
static RoadFeel g_road;

// One front wheel compressing faster than the other (kerb, pothole on one side) tugs the steering to that side.
// v: suspension compression speed per wheel in m/s (+ = pushed up). Returns percent, + = to the right.
static float roadDetailTarget(const float* v, int n)
{
    if (n < 4 || cfg.roadDetailStrength <= 0)
        return 0;
    const float fullSpeed = 1.5f / cfg.bumpSensitivity;
    return clampf((v[1] - v[0]) / fullSpeed, -1, 1) * cfg.roadDetailStrength;
}
// How hard the wheels were just hit from below (m/s): front wheels count fully, the rear ones half
// (felt through the car, not the steering). 2-wheelers: both.
static float bumpHit(const float* v, int n)
{
    float hit = 0;
    for (int i = 0; i < n; ++i)
    {
        const float w = (i < 2 || n <= 2) ? 1.f : .5f;
        if (v[i] * w > hit)
            hit = v[i] * w;
    }
    return hit;
}
// Knock strength (DirectInput magnitude) for a hit, 0 below the threshold.
static DWORD bumpMagnitude(float hit)
{
    const float minV = .6f / cfg.bumpSensitivity, fullV = 3.f / cfg.bumpSensitivity;
    if (cfg.bumpStrength <= 0 || hit < minV)
        return 0;
    const float k = clampf((hit - minV) / (fullV - minV), 0, 1);
    return (DWORD)(cfg.bumpStrength * (.3f + .7f * k) * 100.f);
}

static void physicsProbe(const BYTE* vehicle)
{
    if (!cfg.physicsProbe)
        return;
    vphys::VehicleSample vs;
    if (!vphys::readVehicle(vehicle, effectivePhysOffsets(), vs))
    {
        logf("physics: wheels not readable (vehicle=%p count=%d)", vehicle, vs.numWheels);
        return;
    }
    char line[900];
    int n = snprintf(line, sizeof line, "physics: wheels=%d", vs.numWheels);
    const int shown = vs.numWheels < 4 ? vs.numWheels : 4;
    for (int i = 0; i < shown && n > 0 && n < (int)sizeof line; ++i)
    {
        const vphys::WheelSample& w = vs.wheel[i];
        n += snprintf(line + n, sizeof line - n,
                      " [%d comp=%.3f angVel=%.1f grip=%.2f wet=%.2f load=%.2f steer=%.1fdeg flags=0x%X]", i,
                      w.compression, w.angularVelocity, w.tyreGrip, w.wetGrip, w.load, w.steeringAngle * 57.2958f,
                      w.flags);
    }
    if (n > 0 && n < (int)sizeof line)
        snprintf(line + n, sizeof line - n, " road[pull=%.0f peakSuspSpeed=%.2fm/s]", g_road.detail, g_road.peakSpeed);
    g_road.peakSpeed = 0;
    logf("%s", line);
}

static void diagnostics(int veh, const DIJOYSTATE2& js, float s, float t, float b, float sentS, float sentT,
                        float sentB, float speed, float ffbConst, float ffbDamper, float aLatG, float natVel,
                        int natEngine, int natBurst)
{
    if (!cfg.diagnostics || g_diagLines >= 900)
        return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_lastDiag < 2000)
        return;
    g_lastDiag = now;
    ++g_diagLines;
    float m[4] = {-99, -99, -99, -99};
    const BYTE* base = getScriptHandleBaseAddress(veh);
    if (base)
    {
        readFloat(base + cfg.memSteerIn, m[0]);
        readFloat(base + cfg.memSteerAngle, m[1]);
        readFloat(base + cfg.memThrottle, m[2]);
        readFloat(base + cfg.memBrake, m[3]);
    }
    logf("drive: raw[%ld %ld %ld] in[s=%.3f t=%.3f b=%.3f] sent[%.3f %.3f %.3f] game[lr=%.3f acc=%.3f brk=%.3f] "
         "veh[steerIn=%.3f angle=%.3f thr=%.3f brk=%.3f] speed=%.1fkm/h aimFix=%d ffb[force=%.0f damper=%.0f lat=%.2fG] "
         "natives[velocity=%.1fkm/h engine=%d burst=%d]",
         axisRaw(js, cfg.steer.axis), axisRaw(js, cfg.throttle.axis), axisRaw(js, cfg.brake.axis), s, t, b, sentS,
         sentT, sentB, nat::GET_CONTROL_NORMAL(CTRL_VEH_MOVE_LR), nat::GET_CONTROL_NORMAL(CTRL_VEH_ACCELERATE),
         nat::GET_CONTROL_NORMAL(CTRL_VEH_BRAKE), m[0], m[1], m[2], m[3], speed * 3.6f,
         aim_drive_fix::isActive() ? 1 : 0, ffbConst, ffbDamper, aLatG, natVel * 3.6f, natEngine, natBurst);
    physicsProbe(base);
}

// Optional parts run behind their own guard: a fault there switches that part off and driving goes on.
// constant: continuous force in percent, + pushes the wheel to the right (game terms; see constantMagnitude).
struct Frame
{
    int veh;
    const DIJOYSTATE2* js;
    float speed, s, t, b, sentS, sentT, sentB, spring, offset, damper, constant;
};
static bool g_okNotify = true, g_okFfbExtras = true, g_okDiagnostics = true, g_okFfbDynamics = true,
            g_okFfbRoad = true;

// ---- dynamic force feedback (1.2.0), from natives only ----
// The aligning torque of the front tyres grows with the lateral force they carry, i.e. with the car's lateral
// acceleration. That comes from the change of the world velocity between frames: it rises with speed and lock,
// stops growing when the front tyres give up (understeer goes light), and is zero standing still or in the air.
struct FfbDynamics
{
    bool valid;
    int veh;
    LARGE_INTEGER t;
    Vec3 v;
    float aLat; // smoothed, m/s^2, + = the car's path curves to the right
    ULONGLONG lastJoltMs;
    bool engineOn, burst; // last answers, for the log
    float lastV;          // last |velocity| from GET_ENTITY_VELOCITY, for the log
};
static FfbDynamics g_dyn;
static float g_prevSteerPos;
static bool g_prevSteerPosValid;
static constexpr float kGravity = 9.81f;

static void resetFfbDynamics()
{
    g_dyn.valid = false;
    g_dyn.aLat = 0;
    g_prevSteerPosValid = false;
    g_road.valid = false;
    g_road.detail = 0;
}

// Acceleration across the direction of travel, + to the right (world x = east, y = north, seen from above).
static float lateralAccel(const Vec3& v0, const Vec3& v1, float dt)
{
    const float vh = sqrtf(v1.x * v1.x + v1.y * v1.y);
    if (dt <= 0 || vh < 1.f)
        return 0;
    const float ax = (v1.x - v0.x) / dt, ay = (v1.y - v0.y) / dt;
    return (ax * v1.y - ay * v1.x) / vh; // a . (u.y, -u.x), u = horizontal unit velocity
}

// Wheel position in game terms: +-1 at the car's steering lock, beyond that the wheel is past the lock.
static float steerPosition(const DIJOYSTATE2& js)
{
    const AxisCfg& a = cfg.steer;
    if (a.axis < 0 || a.maxV == a.minV)
        return 0;
    float p = clampf((float)(axisRaw(js, a.axis) - a.minV) / (float)(a.maxV - a.minV), 0, 1) * 2.f - 1.f;
    if (cfg.steerInvert)
        p = -p;
    return p * cfg.wheelRange / cfg.steeringLock;
}

// Past the car's lock the force ramps to SoftLockStrength towards the centre over SoftLockRampDeg of wheel travel.
static float softLockForce(float pos, float force)
{
    const float over = fabsf(pos) - 1.f;
    if (!cfg.softLock || over <= 0)
        return force;
    const float k = clampf(over * cfg.steeringLock * .5f / cfg.softLockRampDeg, 0, 1);
    const float target = -signf(pos) * cfg.softLockStrength;
    return force + (target - force) * k;
}

static void partFfbDynamics(Frame& f)
{
    // Steered (front) tyres burst: less resistance and less aligning torque.
    const bool burst = nat::IS_VEHICLE_TYRE_BURST(f.veh, 0, false) || nat::IS_VEHICLE_TYRE_BURST(f.veh, 1, false);
    if (burst)
        f.damper *= .6f;
    // Engine off: no power steering, which is felt at parking speeds and fades out by ~36 km/h. Kept to low speed
    // on purpose: if a host ever answered this native with 0, the cost is a heavier wheel when parking, not always.
    g_dyn.engineOn = nat::GET_IS_VEHICLE_ENGINE_RUNNING(f.veh);
    g_dyn.burst = burst;
    if (!g_dyn.engineOn)
        f.damper *= 1.f + clampf(1.f - f.speed / 10.f, 0, 1);

    const Vec3 v = nat::GET_ENTITY_VELOCITY(f.veh);
    g_dyn.lastV = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    const float dt = g_dyn.valid ? (float)(now.QuadPart - g_dyn.t.QuadPart) / (float)freq.QuadPart : 0.f;
    if (!g_dyn.valid || g_dyn.veh != f.veh || dt > .25f)
    {
        g_dyn.valid = true;
        g_dyn.veh = f.veh;
        g_dyn.t = now;
        g_dyn.v = v;
        g_dyn.aLat = 0;
    }
    else if (dt >= .004f) // two ticks inside one game frame carry no new velocity
    {
        const float dx = v.x - g_dyn.v.x, dy = v.y - g_dyn.v.y, dz = v.z - g_dyn.v.z;
        const float g = sqrtf(dx * dx + dy * dy + dz * dz) / dt / kGravity;
        const ULONGLONG nowMs = GetTickCount64();
        if (g > 150.f)
        {
            g_dyn.aLat = 0; // teleport / respawn, not a crash
        }
        else if (g >= cfg.collisionMinG)
        {
            if (cfg.collisionStrength > 0 && nowMs - g_dyn.lastJoltMs >= 250)
            {
                const float k = clampf((g - cfg.collisionMinG) / (50.f - cfg.collisionMinG), 0, 1);
                playCollision((DWORD)(cfg.collisionStrength * (.25f + .75f * k) * 100.f));
                g_dyn.lastJoltMs = nowMs;
                if (cfg.diagnostics)
                    logf("ffb: impact %.1f G", g);
            }
            // the impact itself says nothing about the tyres: keep the last aligning force
        }
        else
        {
            const float aLat = clampf(lateralAccel(g_dyn.v, v, dt), -3 * kGravity, 3 * kGravity);
            g_dyn.aLat += (aLat - g_dyn.aLat) * (dt / (.08f + dt)); // ~80 ms smoothing against frame noise
        }
        g_dyn.t = now;
        g_dyn.v = v;
    }

    if (cfg.ffbModel == 1)
    {
        float sat = clampf(g_dyn.aLat / (cfg.satFullG * kGravity), -1, 1) * cfg.satStrength;
        sat *= clampf(f.speed * 3.6f / 10.f, 0, 1); // fade in from standstill, where the velocity is mostly noise
        if (burst)
            sat *= .5f;
        f.constant -= sat; // the path curves right -> the tyres push the wheel back to the left
    }
}
// Reads the suspension every frame (read-only, guarded) and turns its movement into a one-sided pull plus a knock.
static void partFfbRoad(Frame& f)
{
    if (cfg.roadDetailStrength <= 0 && cfg.bumpStrength <= 0)
        return;
    const vphys::Offsets o = effectivePhysOffsets();
    if (!o.compression)
        return;
    vphys::VehicleSample vs;
    if (!vphys::readVehicle(getScriptHandleBaseAddress(f.veh), o, vs) || vs.numWheels < 2)
    {
        if (++g_road.failures >= 300 && !g_road.failLogged)
        {
            g_road.failLogged = true;
            logf("road feel: the wheels could not be read for 300 frames (count=%d); bumps stay off for this car",
                 vs.numWheels);
        }
        g_road.valid = false;
        return;
    }
    g_road.failures = 0;
    const int n = vs.numWheels < vphys::kMaxWheels ? vs.numWheels : vphys::kMaxWheels;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    const float dt = g_road.valid ? (float)(now.QuadPart - g_road.t.QuadPart) / (float)freq.QuadPart : 0.f;
    if (!g_road.valid || g_road.veh != f.veh || dt > .25f)
    {
        for (int i = 0; i < n; ++i)
            g_road.comp[i] = vs.wheel[i].compression;
        g_road.valid = true;
        g_road.veh = f.veh;
        g_road.t = now;
        g_road.detail = 0;
        return;
    }
    if (dt < .004f) // same game frame: nothing new, keep the held pull
    {
        f.constant += g_road.detail;
        return;
    }
    float v[vphys::kMaxWheels] = {};
    for (int i = 0; i < n; ++i)
    {
        v[i] = (vs.wheel[i].compression - g_road.comp[i]) / dt;
        g_road.comp[i] = vs.wheel[i].compression;
        if (fabsf(v[i]) > g_road.peakSpeed)
            g_road.peakSpeed = fabsf(v[i]);
    }
    g_road.t = now;
    if (f.speed < 1.f) // parked: getting in, doors and idle rocking are not the road
    {
        g_road.detail = 0;
        return;
    }
    // Hold the strongest recent pull and let it fade over ~60 ms, so a one-frame kerb strike is long enough to feel.
    const float target = roadDetailTarget(v, n);
    g_road.detail *= expf(-dt / .06f);
    if (fabsf(target) > fabsf(g_road.detail))
        g_road.detail = target;
    f.constant += g_road.detail;

    const DWORD knock = bumpMagnitude(bumpHit(v, n));
    const ULONGLONG nowMs = GetTickCount64();
    if (knock && nowMs - g_road.lastBumpMs >= 120)
    {
        playBump(knock);
        g_road.lastBumpMs = nowMs;
    }
}

static void applySoftLock(const DIJOYSTATE2& js, Frame& f)
{
    const float pos = steerPosition(js);
    const float prev = g_prevSteerPosValid ? g_prevSteerPos : pos;
    g_prevSteerPos = pos;
    g_prevSteerPosValid = true;
    if (!cfg.softLock || fabsf(pos) <= 1.f)
        return;
    f.constant = softLockForce(pos, f.constant);
    if ((pos - prev) * signf(pos) > 0) // still turning further past the lock: brake that movement hard
        f.damper = 100.f;
}
static void guarded(void (*part)(Frame&), Frame& f, const char* name, bool& ok)
{
    if (!ok)
        return;
    __try
    {
        part(f);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        ok = false;
        logf("%s faulted 0x%08lX: switched off for this session", name, GetExceptionCode());
    }
}
static void partNotify(Frame&) { nat::notify("G29Wheel: volante ativo"); }
static void partDiagnostics(Frame& f)
{
    diagnostics(f.veh, *f.js, f.s, f.t, f.b, f.sentS, f.sentT, f.sentB, f.speed, f.constant, f.damper,
                g_dyn.aLat / kGravity, g_dyn.lastV, g_dyn.engineOn ? 1 : 0, g_dyn.burst ? 1 : 0);
}
static void partFfbExtras(Frame& f)
{
    if (!nat::IS_VEHICLE_ON_ALL_WHEELS(f.veh))
        f.spring *= cfg.airborne;
    // In a slide the front wheels want to follow the direction of travel: move the spring centre there.
    if (cfg.slideAssist <= 0)
        return;
    const Vec3 v = nat::GET_ENTITY_SPEED_VECTOR(f.veh, true); // x = right, y = forward
    if (v.y <= 3.f)
        return;
    const float beta = atan2f(v.x, v.y), threshold = cfg.slideThresholdDeg * 0.0174533f;
    if (fabsf(beta) <= threshold)
        return;
    const float wheels = signf(beta) * (fabsf(beta) - threshold) / 0.61f; // ~35 degrees of lock
    f.offset = clampf(wheels * cfg.slideAssist, -1, 1) * cfg.steeringLock / cfg.wheelRange * steerAxisDir();
}

// Called only after valid device, supported driver seat and unpaused checks.
// The per-frame native flag expires by itself; no global re-enable overrides other scripts.
// These are GTA look inputs (also mouse look), never OpenXR head poses or UI navigation.
static void blockNativeCameraLook(bool wheelActive)
{
    if (!cfg.blockCameraLook || !wheelActive)
        return;
    for (int control = 1; control <= 6; ++control)
        nat::DISABLE_CONTROL_ACTION(control);
}

static void tick()
{
    const ULONGLONG now = GetTickCount64();
#ifdef G29_TEST
    checkHotReload(now, false);
#else
    checkHotReload(now, true);
#endif
    g_stAimFixActive.store(aim_drive_fix::isActive(), std::memory_order_release);

    const bool paused = nat::IS_PAUSE_MENU_ACTIVE();

    if (!cfg.enable)
    {
        g_active = false;
        g_stActive.store(false, std::memory_order_release);
        aim_drive_fix::clearWheelState();
        resetFfbDynamics();
        updateFfb(cfg.idleSpring, 0, cfg.damperMoving, 0); // disabled while driving: drop any held force
        if (!paused && cfg.recenterKeyVk > 0)
            processRecenterInput(false, isProcessKeyPressed(cfg.recenterKeyVk), now, triggerGtavxrRecenter);
        return;
    }

    if (!g_dev)
        deviceSearchTick(now);

    DIJOYSTATE2 js = {};
    const bool hasJs = g_dev && readDevice(js);

    if (hasJs && !paused)
        buildButtonState(js);
        recordButtonEdges(js, now);
        processSendKeys(now);

    // Recenter trigger works even when NOT driving / wheel is idle (as long as not paused).
    if (!paused)
    {
        const bool recBtnDown =
            hasJs && cfg.recenterButton >= 0 && cfg.recenterButton < kButtonCount && g_buttonsNow[cfg.recenterButton];
        const bool recKeyDown = cfg.recenterKeyVk > 0 && isProcessKeyPressed(cfg.recenterKeyVk);
        if (cfg.recenterButton >= 0 || cfg.recenterKeyVk > 0)
            processRecenterInput(recBtnDown, recKeyDown, now, triggerGtavxrRecenter);
    }

    if (!hasJs)
    {
        g_active = false;
        g_stActive.store(false, std::memory_order_release);
        aim_drive_fix::clearWheelState();
        return;
    }

    const int ped = nat::PLAYER_PED_ID();
    int veh = 0;
    bool driving = false;
    if (ped && nat::IS_PED_IN_ANY_VEHICLE(ped))
    {
        veh = nat::GET_VEHICLE_PED_IS_IN(ped);
        if (veh && nat::GET_PED_IN_VEHICLE_SEAT(veh, -1) == ped)
        {
            const int cls = nat::GET_VEHICLE_CLASS(veh);
            driving = cls != 15 && cls != 16 && cls != 21; // not helicopters, planes or trains
        }
    }
    if (!driving || paused)
    {
        if (g_wasDriving && !driving)
            logf("left the driver seat");
        if (!driving)
        {
            g_wasDriving = g_active = false;
            g_vehicle = 0;
        }
        g_stActive.store(false, std::memory_order_release);
        aim_drive_fix::clearWheelState();
        resetFfbDynamics();
        updateFfb(cfg.idleSpring, 0, cfg.damperMoving, 0);
        return;
    }

    const float s = steering(js), t = pedal(js, cfg.throttle), b = pedal(js, cfg.brake);
    const float hb = (cfg.handbrake.axis >= 0 && cfg.handbrakeControl > 0) ? pedal(js, cfg.handbrake) : 0.f;
    bool pressed = false;
    for (int i = 0; i < kButtonCount; ++i)
        if (cfg.button[i] > 0 && g_buttonsNow[i])
            pressed = true;
    if (!g_wasDriving || veh != g_vehicle)
    {
        g_wasDriving = true;
        g_vehicle = veh;
        g_active = false;
        g_refSteer = s;
        g_refThrottle = t;
        g_refBrake = b;
        g_refHandbrake = hb;
        g_lastChange = now;
        logf("driver seat: vehicle=%d class=%d wheel[s=%.3f t=%.3f b=%.3f hb=%.3f]", veh, nat::GET_VEHICLE_CLASS(veh),
             s, t, b, hb);
    }
    bool notifyNow = false;
    const bool changed = fabsf(s - g_refSteer) > .02f || fabsf(t - g_refThrottle) > .03f ||
                         fabsf(b - g_refBrake) > .03f || fabsf(hb - g_refHandbrake) > .03f || pressed;
    if (changed)
    {
        g_refSteer = s;
        g_refThrottle = t;
        g_refBrake = b;
        g_refHandbrake = hb;
        g_lastChange = now;
    }
    if (!g_active && (changed || cfg.alwaysActive))
    {
        g_active = true;
        logf("wheel took control of the vehicle");
        notifyNow = cfg.notify && !g_notified;
        g_notified = true;
    }
    else if (g_active && !cfg.alwaysActive && (float)(now - g_lastChange) > cfg.idleReleaseSec * 1000.f && t < .03f &&
             b < .03f && hb < .03f && fabsf(s) < .05f)
    {
        g_active = false;
        logf("wheel idle: control released");
    }
    g_stActive.store(g_active, std::memory_order_release);

    const float speed = nat::GET_ENTITY_SPEED(veh);
    if (!g_active)
    {
        aim_drive_fix::clearWheelState();
        resetFfbDynamics();
        updateFfb(cfg.idleSpring, 0, cfg.damperMoving, 0);
        return;
    }

    blockNativeCameraLook(g_active);

    const float sentS = withAntiDeadzone(s, cfg.steer.antiDeadzone);
    const float sentT = withAntiDeadzone(t, cfg.throttle.antiDeadzone);
    const float sentB = withAntiDeadzone(b, cfg.brake.antiDeadzone);
    nat::SET_CONTROL_VALUE_NEXT_FRAME(CTRL_VEH_MOVE_LR, sentS);
    nat::SET_CONTROL_VALUE_NEXT_FRAME(CTRL_VEH_ACCELERATE, sentT);
    nat::SET_CONTROL_VALUE_NEXT_FRAME(CTRL_VEH_BRAKE, sentB);

    float sentHb = 0.f;
    if (cfg.handbrake.axis >= 0 && cfg.handbrakeControl > 0 && hb > 0.f)
    {
        const float v = withAntiDeadzone(hb, cfg.handbrake.antiDeadzone);
        nat::SET_CONTROL_VALUE_NEXT_FRAME(cfg.handbrakeControl, v);
        if (cfg.handbrakeControl == CTRL_VEH_HANDBRAKE && v > sentHb)
            sentHb = v;
    }
    if (cfg.clutchControl > 0)
    {
        const float c = pedal(js, cfg.clutch);
        if (c > 0.f)
        {
            const float v = withAntiDeadzone(c, cfg.clutch.antiDeadzone);
            nat::SET_CONTROL_VALUE_NEXT_FRAME(cfg.clutchControl, v);
            if (cfg.clutchControl == CTRL_VEH_HANDBRAKE && v > sentHb)
                sentHb = v;
        }
    }
    for (int i = 0; i < kButtonCount; ++i)
    {
        if (cfg.button[i] > 0 && g_buttonsNow[i])
        {
            nat::SET_CONTROL_VALUE_NEXT_FRAME(cfg.button[i], 1.f);
            if (cfg.button[i] == CTRL_VEH_HANDBRAKE)
                sentHb = 1.f;
        }
    }

    aim_drive_fix::updateWheelState(true, sentS, sentT, sentB, sentHb);

    Frame f = {veh, &js, speed, s, t, b, sentS, sentT, sentB, 0, 0, 0, 0};
    if (g_hasFfb)
    {
        // Model 0: centring grows with speed. Model 1: a light fixed spring; the centring comes from the aligning
        // force (partFfbDynamics). Standing still the tyres resist turning (damper) and nothing pulls to centre.
        const float k = clampf(speed * 3.6f / cfg.springFullKmh, 0, 1);
        f.spring = cfg.ffbModel == 1 ? cfg.springMin : cfg.springMin + (cfg.springMax - cfg.springMin) * sqrtf(k);
        f.damper = cfg.damperStill + (cfg.damperMoving - cfg.damperStill) * clampf(speed / 4.f, 0, 1);
        guarded(partFfbExtras, f, "force feedback extras", g_okFfbExtras);
        guarded(partFfbDynamics, f, "force feedback dynamics", g_okFfbDynamics);
        guarded(partFfbRoad, f, "road feel", g_okFfbRoad);
        applySoftLock(js, f);
        updateFfb(f.spring, f.offset, f.damper, f.constant);
    }
    if (notifyNow)
        guarded(partNotify, f, "notification", g_okNotify);
    guarded(partDiagnostics, f, "diagnostics", g_okDiagnostics);
}
static void safeTick()
{
    __try
    {
        tick();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        if (!g_faulted)
        {
            g_faulted = true;
            aim_drive_fix::clearWheelState();
            if (g_constant)
                g_constant->Stop(); // ticks stop here: never leave the wheel pulled to one side
            logf("tick fault 0x%08lX: plugin paused for this session", GetExceptionCode());
        }
    }
}
static void scriptMain()
{
    ++g_starts;
    logf("script started (%d)", g_starts);
    scanPhysicsOffsets(); // once, while the game is still loading
    g_wasDriving = g_active = false;
    g_vehicle = 0;
    g_stActive.store(false, std::memory_order_release);
    aim_drive_fix::clearWheelState();
    for (;;)
    {
        if (!g_faulted)
            safeTick();
        scriptWait(0);
    }
}

#ifdef G29_TEST
// g29test.exe INI SECONDS [SPEED_KMH] [nofb]: prints what the plugin reads from the wheel and what it would send.
int main(int argc, char** argv)
{
    if (argc < 3)
        return 64;
    strncpy_s(g_ini, argv[1], _TRUNCATE);
    g_log = stdout;
    g_module = GetModuleHandleA(nullptr);
    if (argc > 3)
        t_speed = (float)atof(argv[3]) / 3.6f;
    loadConfig();
    recordInitialIniWriteTime();
    cfg.alwaysActive = true;
    cfg.notify = false;
    if (argc > 4 && !strcmp(argv[4], "nofb"))
        cfg.ffb = false;
    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = g_module;
    wc.lpszClassName = "g29test";
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "g29test", "g29test", WS_POPUP, 0, 0, 2, 2, nullptr,
                             nullptr, g_module, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    const ULONGLONG end = GetTickCount64() + (ULONGLONG)(atof(argv[2]) * 1000.0);
    ULONGLONG lastPrint = 0;
    int ticks = 0;
    while (GetTickCount64() < end)
    {
        MSG m;
        while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        safeTick();
        ++ticks;
        if (GetTickCount64() - lastPrint >= 500)
        {
            lastPrint = GetTickCount64();
            DIJOYSTATE2 js = {};
            unsigned buttons = 0;
            if (g_dev && SUCCEEDED(g_dev->GetDeviceState(sizeof js, &js)))
                for (int i = 0; i < 32; ++i)
                    if (js.rgbButtons[i] & 0x80)
                        buttons |= 1u << i;
            logf("bench: active=%d sent[lr=%.3f acc=%.3f brk=%.3f] buttons=0x%08X ffb[spring=%ld offset=%ld damper=%ld]",
                 g_active, t_control[CTRL_VEH_MOVE_LR], t_control[CTRL_VEH_ACCELERATE], t_control[CTRL_VEH_BRAKE],
                 buttons, g_lastSpring, g_lastOffset, g_lastDamper);
        }
        scriptWait(0);
    }
    const bool found = g_dev != nullptr;
    logf("bench done: ticks=%d faulted=%d device=%d", ticks, g_faulted, found);
    stopDeviceScan(false);
    releaseDevice();
    if (g_di)
        g_di->Release();
    return g_faulted || t_unexpected ? 2 : (found ? 0 : 1);
}
#else
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_module = module;
        DisableThreadLibraryCalls(module);
        char path[MAX_PATH] = {};
        GetModuleFileNameA(module, path, MAX_PATH);
        char* dot = strrchr(path, '.');
        if (dot)
            *dot = 0;
        snprintf(g_ini, sizeof g_ini, "%s.ini", path);
        snprintf(g_logPath, sizeof g_logPath, "%s.log", path);
        strncpy_s(g_dir, path, _TRUNCATE);
        g_log = _fsopen(g_logPath, "w", _SH_DENYNO);
        logf("G29Wheel %s loaded, settings: %s", PLUGIN_VERSION, g_ini);
        loadConfig();
        recordInitialIniWriteTime();
        syncAimDriveFix(true);
        scriptRegister(module, scriptMain);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        if (!reserved) // unloaded while the game keeps running: leave the wheel and game code pristine
        {
            aim_drive_fix::uninstall(true);
            g_stAimFixActive.store(false, std::memory_order_release);
            scriptUnregister(module);
            stopDeviceScan(true);
            releaseDevice();
            if (g_di)
            {
                g_di->Release();
                g_di = nullptr;
            }
        }
        logf("unloaded");
        if (g_log)
            fclose(g_log);
        g_log = nullptr;
    }
    return TRUE;
}
#endif
