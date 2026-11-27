// wheel_test.cpp - comprehensive unit tests for G29Wheel 1.1.1 + aim_drive_fix.h
#define G29_TEST
#define main wheel_hardware_main
#include "g29wheel.cpp"
#undef main

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

static bool nearf(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }

static void writeTextFile(const char* path, const char* content)
{
    FILE* f = nullptr;
    fopen_s(&f, path, "wb");
    assert(f != nullptr);
    fwrite(content, 1, strlen(content), f);
    fclose(f);
}

static void testPresetsAndDefaults()
{
    char tmpDir[MAX_PATH] = {};
    GetTempPathA(sizeof tmpDir, tmpDir);
    char iniPath[MAX_PATH] = {};
    snprintf(iniPath, sizeof iniPath, "%sg29wheel_test_presets.ini", tmpDir);
    strncpy_s(g_ini, iniPath, _TRUNCATE);

    // 1. LogitechPro minimal preset (all axis/range/FFB keys omitted -> must inherit LogitechPro defaults)
    writeTextFile(iniPath, "[General]\nPreset=LogitechPro\n");
    loadConfig();
    assert(_stricmp(cfg.deviceName, "PRO") == 0);
    assert(nearf(cfg.wheelRange, 1080.f));
    assert(nearf(cfg.steeringLock, 540.f));
    assert(cfg.steer.axis == 0 && cfg.steer.minV == 0 && cfg.steer.maxV == 65535);          // lX
    assert(cfg.throttle.axis == 3 && cfg.throttle.minV == 0 && cfg.throttle.maxV == 65535); // lRx
    assert(cfg.brake.axis == 4 && cfg.brake.minV == 0 && cfg.brake.maxV == 65535);          // lRy
    assert(cfg.clutch.axis == 5 && cfg.clutch.minV == 0 && cfg.clutch.maxV == 65535);       // lRz
    assert(cfg.handbrake.axis == -1 && cfg.handbrakeControl == 76);
    assert(nearf(cfg.ffbStrength, 85.f));
    assert(nearf(cfg.springMax, 70.f));
    assert(nearf(cfg.damperStill, 30.f));
    assert(nearf(cfg.damperMoving, 15.f));
    assert(nearf(cfg.idleReleaseSec, 30.f));
    assert(cfg.driveWhileAiming == true);
    assert(cfg.recenterButton == -1 && cfg.recenterKeyVk == 0);

    // 2. ThrustmasterT300RS minimal preset
    writeTextFile(iniPath, "[General]\nPreset=ThrustmasterT300RS\n");
    loadConfig();
    assert(_stricmp(cfg.deviceName, "T300") == 0);
    assert(nearf(cfg.wheelRange, 1080.f));
    assert(nearf(cfg.steeringLock, 540.f));
    assert(cfg.steer.axis == 0 && cfg.steer.minV == 0 && cfg.steer.maxV == 65535);          // lX
    assert(cfg.throttle.axis == 5 && cfg.throttle.minV == 65535 && cfg.throttle.maxV == 0); // lRz
    assert(cfg.brake.axis == 1 && cfg.brake.minV == 65535 && cfg.brake.maxV == 0);          // lY
    assert(cfg.clutch.axis == 6 && cfg.clutch.minV == 65535 && cfg.clutch.maxV == 0);       // rglSlider0
    assert(nearf(cfg.ffbStrength, 75.f));
    assert(nearf(cfg.springMax, 55.f));
    assert(nearf(cfg.damperStill, 40.f));
    assert(nearf(cfg.damperMoving, 12.f));

    // 3. LogitechG29 minimal preset
    writeTextFile(iniPath, "[General]\nPreset=LogitechG29\n");
    loadConfig();
    assert(_stricmp(cfg.deviceName, "G29") == 0);
    assert(nearf(cfg.wheelRange, 900.f));
    assert(nearf(cfg.steeringLock, 540.f));
    assert(cfg.steer.axis == 0 && cfg.steer.minV == 0 && cfg.steer.maxV == 65535);             // lX
    assert(cfg.throttle.axis == 1 && cfg.throttle.minV == 65535 && cfg.throttle.maxV == 0);    // lY
    assert(cfg.brake.axis == 5 && cfg.brake.minV == 65535 && cfg.brake.maxV == 11264);         // lRz
    assert(cfg.clutch.axis == 6 && cfg.clutch.minV == 65535 && cfg.clutch.maxV == 0);          // rglSlider0
    assert(nearf(cfg.ffbStrength, 70.f));
    assert(nearf(cfg.springMax, 55.f));
    assert(nearf(cfg.damperStill, 45.f));
    assert(nearf(cfg.damperMoving, 12.f));

    // 4. Explicit overrides on top of preset + analog handbrake
    writeTextFile(iniPath, "[General]\nPreset=LogitechPro\nRecenterButton=7\nRecenterKey=F11\n"
                           "[Steering]\nSteeringLockDegrees=360\n"
                           "[Handbrake]\nAxis=rglSlider1\nMin=0\nMax=65535\nDeadzone=0.05\nControl=76\n");
    loadConfig();
    assert(_stricmp(cfg.deviceName, "PRO") == 0);
    assert(nearf(cfg.wheelRange, 1080.f));
    assert(nearf(cfg.steeringLock, 360.f));
    assert(cfg.recenterButton == 7);
    assert(cfg.recenterKeyVk == VK_F11);
    assert(cfg.handbrake.axis == 7 && cfg.handbrake.minV == 0 && cfg.handbrake.maxV == 65535);
    assert(cfg.handbrakeControl == 76);

    // Test handbrake pedal shaping & placeholder guard
    for (bool& p : g_axisPending)
        p = true;
    DIJOYSTATE2 js = {};
    js.rglSlider[1] = 32768; // DirectInput initial placeholder
    assert(nearf(pedal(js, cfg.handbrake), 0.f));
    js.rglSlider[1] = 0; // real released report
    assert(nearf(pedal(js, cfg.handbrake), 0.f));
    js.rglSlider[1] = 65535; // fully pulled
    assert(nearf(pedal(js, cfg.handbrake), 1.f));

    // 5. Shipped G29Wheel.ini sanity check
    char shippedIni[MAX_PATH] = {};
    GetFullPathNameA("G29Wheel.ini", sizeof shippedIni, shippedIni, nullptr);
    strncpy_s(g_ini, shippedIni, _TRUNCATE);
    loadConfig();
    assert(cfg.enable == true);
    assert(nearf(cfg.idleReleaseSec, 30.f));
    assert(cfg.blockCameraLook == true);
    assert(cfg.driveWhileAiming == true);
    assert(cfg.handbrake.axis == -1);
    assert(cfg.handbrakeControl == 76);
    assert(cfg.recenterButton == -1);
    assert(cfg.recenterKeyVk == 0);

    DeleteFileA(iniPath);
    puts("PASS: presets (LogitechG29, LogitechPro, ThrustmasterT300RS, overrides, analog Handbrake, shipped INI)");
}

static int g_recenterCount = 0;
static std::string g_lastRecenterSrc;
static bool mockRecenterTrigger(const char* src)
{
    ++g_recenterCount;
    g_lastRecenterSrc = src ? src : "";
    return true;
}

static void testRecenterAndVkParsing()
{
    assert(parseVirtualKey("0") == 0);
    assert(parseVirtualKey("Off") == 0);
    assert(parseVirtualKey("None") == 0);
    assert(parseVirtualKey("F11") == VK_F11);
    assert(parseVirtualKey("f11") == VK_F11);
    assert(parseVirtualKey("Home") == VK_HOME);
    assert(parseVirtualKey("End") == VK_END);
    assert(parseVirtualKey("Insert") == VK_INSERT);
    assert(parseVirtualKey("0x7A") == VK_F11);
    assert(parseVirtualKey("122") == VK_F11);

    g_recenterCount = 0;
    g_lastRecenterSrc.clear();
    g_lastRecenterMs = 0;
    g_prevRecenterBtn = false;
    g_prevRecenterKey = false;

    // Fresh rising edge on wheel button -> fires
    assert(processRecenterInput(true, false, 1000, mockRecenterTrigger) == true);
    assert(g_recenterCount == 1 && g_lastRecenterSrc == "wheel_button");

    // Still held -> does NOT re-trigger even after > 600ms
    assert(processRecenterInput(true, false, 1200, mockRecenterTrigger) == false);
    assert(processRecenterInput(true, false, 2000, mockRecenterTrigger) == false);
    assert(g_recenterCount == 1);

    // Released then pressed again within 600ms of last fire -> debounced!
    assert(processRecenterInput(false, false, 1100, mockRecenterTrigger) == false);
    assert(processRecenterInput(true, false, 1599, mockRecenterTrigger) == false);
    assert(g_recenterCount == 1);

    // Released then pressed at >= 600ms -> fires!
    assert(processRecenterInput(false, false, 1599, mockRecenterTrigger) == false);
    assert(processRecenterInput(true, false, 1600, mockRecenterTrigger) == true);
    assert(g_recenterCount == 2 && g_lastRecenterSrc == "wheel_button");

    // Keyboard edge within 600ms -> debounced
    assert(processRecenterInput(false, true, 2100, mockRecenterTrigger) == false);
    assert(g_recenterCount == 2);

    // Keyboard edge after 600ms -> fires with source="keyboard"
    assert(processRecenterInput(false, false, 2150, mockRecenterTrigger) == false);
    assert(processRecenterInput(false, true, 2200, mockRecenterTrigger) == true);
    assert(g_recenterCount == 3 && g_lastRecenterSrc == "keyboard");

    puts("PASS: recenter VK parsing, edge detection & 600ms debounce");
}

static void testHotReloadAndExports()
{
    char tmpDir[MAX_PATH] = {};
    GetTempPathA(sizeof tmpDir, tmpDir);
    char iniPath[MAX_PATH] = {};
    snprintf(iniPath, sizeof iniPath, "%sg29wheel_test_reload.ini", tmpDir);
    strncpy_s(g_ini, iniPath, _TRUNCATE);

    writeTextFile(iniPath, "[General]\nEnable=1\nPreset=LogitechG29\n[Steering]\nSteeringLockDegrees=540\n");
    loadConfig();
    recordInitialIniWriteTime();
    assert(nearf(cfg.steeringLock, 540.f));

    // Export: G29Wheel_GetIniPath
    char outPath[MAX_PATH] = {};
    int len = G29Wheel_GetIniPath(outPath, sizeof outPath);
    assert(len == (int)strlen(iniPath));
    assert(strcmp(outPath, iniPath) == 0);
    char tiny[8] = {};
    int tinyLen = G29Wheel_GetIniPath(tiny, sizeof tiny);
    assert(tinyLen == 7 && tiny[7] == 0);
    assert(G29Wheel_GetIniPath(nullptr, 10) == 0);

    // Export: G29Wheel_RequestReload forces immediate reload without waiting 500ms
    writeTextFile(iniPath, "[General]\nEnable=1\nPreset=LogitechG29\n[Steering]\nSteeringLockDegrees=360\n");
    G29Wheel_RequestReload();
    ULONGLONG baseT = g_lastIniCheckMs;
    assert(checkHotReload(baseT + 10, false) == true);
    assert(nearf(cfg.steeringLock, 360.f));

    // File mtime polling every 500ms
    writeTextFile(iniPath, "[General]\nEnable=1\nPreset=LogitechG29\n[Steering]\nSteeringLockDegrees=450\n");
    // Bump write time explicitly by +2 seconds to avoid coarse FS timestamp granularity
    HANDLE h = CreateFileA(iniPath, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           0, nullptr);
    assert(h != INVALID_HANDLE_VALUE);
    ULARGE_INTEGER uli;
    uli.LowPart = g_iniWriteTime.dwLowDateTime;
    uli.HighPart = g_iniWriteTime.dwHighDateTime;
    uli.QuadPart += 20000000ULL; // +2 seconds in 100ns ticks
    FILETIME ftNew = {uli.LowPart, uli.HighPart};
    assert(SetFileTime(h, nullptr, nullptr, &ftNew) != 0);
    CloseHandle(h);

    // Before 500ms elapsed -> no reload yet
    assert(checkHotReload(baseT + 200, false) == false);
    assert(nearf(cfg.steeringLock, 360.f));
    // At >= 500ms -> reloads automatically!
    assert(checkHotReload(baseT + 600, false) == true);
    assert(nearf(cfg.steeringLock, 450.f));

    // Export: G29Wheel_GetStatus (connected, active, lastPressedButton, aimFixActive, deviceName)
    g_stConnected.store(true);
    g_stActive.store(true);
    g_stAimFixActive.store(true);
    setConnectedDeviceName("Logitech PRO Racing Wheel");
    memset(g_prevButtons, 0, sizeof g_prevButtons);
    DIJOYSTATE2 js = {};
    js.rgbButtons[11] = 0x80;
    recordButtonEdges(js, GetTickCount64());

    int conn = 0, act = 0, lastBtn = -99, aimAct = 0;
    char devName[128] = {};
    assert(G29Wheel_GetStatus(&conn, &act, &lastBtn, &aimAct, devName, sizeof devName) == 1);
    assert(conn == 1 && act == 1 && lastBtn == 11 && aimAct == 1);
    assert(strcmp(devName, "Logitech PRO Racing Wheel") == 0);

    // Expired lastPressedButton (> 5s ago) -> must report -1
    g_stLastBtnMs.store(GetTickCount64() - 6000ULL);
    assert(G29Wheel_GetStatus(nullptr, nullptr, &lastBtn, nullptr, nullptr, 0) == 1);
    assert(lastBtn == -1);

    DeleteFileA(iniPath);
    puts("PASS: hot-reload (RequestReload + 500ms mtime) & exported C API (GetIniPath, GetStatus, RequestReload)");
}

// Real position-independent ioValue::SetValue machine code (117 bytes) from GTAVXR_SourceBaseline.exe @ 0x181688c
static const uint8_t kRealIoValueSetValueCode[117] = {
    0x8A, 0x41, 0x3A, 0x4C, 0x8B, 0xC9, 0xA8, 0x01, 0x74, 0x04, 0xA8, 0x02, 0x74, 0x06, 0xF6, 0x41, 0x3C, 0x01,
    0x75, 0x60, 0x8B, 0x41, 0x34, 0x83, 0xF8, 0xFF, 0x74, 0x05, 0x41, 0x3B, 0x00, 0x74, 0x53, 0x48, 0x8B, 0x51,
    0x40, 0xF3, 0x0F, 0x11, 0x49, 0x04, 0x41, 0x8B, 0x00, 0x89, 0x41, 0x10, 0x41, 0x8B, 0x40, 0x04, 0x89, 0x41,
    0x14, 0x41, 0x8B, 0x40, 0x08, 0x89, 0x41, 0x18, 0x48, 0x85, 0xD2, 0x74, 0x31, 0x0F, 0xB6, 0x41, 0x39, 0x48,
    0x8D, 0x0C, 0x80, 0xF3, 0x0F, 0x11, 0x0C, 0x8A, 0x41, 0x0F, 0xB6, 0x41, 0x39, 0x49, 0x8B, 0x49, 0x40, 0x48,
    0x8D, 0x14, 0x80, 0x41, 0x8B, 0x00, 0x89, 0x44, 0x91, 0x08, 0x41, 0x8B, 0x40, 0x04, 0x89, 0x44, 0x91, 0x0C,
    0x41, 0x8B, 0x40, 0x08, 0x89, 0x44, 0x91, 0x10, 0xC3};

#pragma pack(push, 1)
struct MockIoValue
{
    float scale;            // +0x00
    float value;            // +0x04
    float lastValue;        // +0x08
    float nextValue;        // +0x0C
    int32_t srcDevice;      // +0x10
    int32_t srcDeviceIndex; // +0x14
    int32_t srcParam;       // +0x18
    uint8_t pad1[0x18];     // +0x1C..+0x33
    int32_t blockedDevice;  // +0x34 (-1 = none)
    uint8_t frameByte;      // +0x38
    uint8_t histIdx;        // +0x39
    uint8_t flags3a;        // +0x3A
    uint8_t pad2;           // +0x3B
    uint32_t disableFlags;  // +0x3C (bit 0 = disabled)
    void* history;          // +0x40
};
#pragma pack(pop)
static_assert(sizeof(MockIoValue) == 0x48, "MockIoValue must match RAGE ioValue size 0x48");

struct MockControl
{
    uint32_t origCalls;
    uint8_t pad[0x83a8 - 4];
    MockIoValue inputs[100];
};

static void testLog(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("  [aim_fix] ");
    vprintf(fmt, ap);
    putchar('\n');
    va_end(ap);
}

static void testAimDriveFix()
{
    const size_t mockSize = 0x1820000;
    uint8_t* mock = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, mockSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    assert(mock != nullptr);

    // Populate caller stub at 0x9a78f0..0x9a790f wrapping exact 15-byte kSigHookCtx at 0x9a78fb
    const uint8_t callerPrefix[11] = {
        0x53,                   // push rbx
        0x48, 0x83, 0xEC, 0x20, // sub rsp, 0x20
        0x48, 0x89, 0xCB,       // mov rbx, rcx
        0x90, 0x90, 0x90        // nop x3
    };
    const uint8_t callerSuffix[6] = {
        0x48, 0x83, 0xC4, 0x20, // add rsp, 0x20
        0x5B,                   // pop rbx
        0xC3                    // ret
    };
    memcpy(mock + 0x9a78f0, callerPrefix, sizeof callerPrefix);
    memcpy(mock + aim_drive_fix::kRvaHookCtx, aim_drive_fix::kSigHookCtx, sizeof aim_drive_fix::kSigHookCtx);
    memcpy(mock + 0x9a790a, callerSuffix, sizeof callerSuffix);

    // Populate mock 0x12a164 with exact 16-byte prologue + body that simulates GTAVXR aiming clobbering [71],[72] to 0
    memcpy(mock + aim_drive_fix::kRvaOrigPostUpdate, aim_drive_fix::kSigOrigFn, sizeof aim_drive_fix::kSigOrigFn);
    const uint8_t origBody[] = {
        0x89, 0x74, 0x24, 0x18,                         // finish mov [rsp+0x18], rsi
        0xC7, 0x82, 0xFC, 0x13, 0x00, 0x00, 0, 0, 0, 0, // mov dword ptr [rdx + 71*0x48 + 4], 0.0f
        0xC7, 0x82, 0x44, 0x14, 0x00, 0x00, 0, 0, 0, 0, // mov dword ptr [rdx + 72*0x48 + 4], 0.0f
        0xFF, 0x01,                                     // inc dword ptr [rcx] (origCalls++)
        0xC3                                            // ret
    };
    memcpy(mock + aim_drive_fix::kRvaOrigPostUpdate + sizeof aim_drive_fix::kSigOrigFn, origBody, sizeof origBody);
    mock[0x12a1d6] = 0xC3; // target of je +0x6d

    // Populate real ioValue::SetValue machine code at 0x181688c
    memcpy(mock + aim_drive_fix::kRvaIoValueSetValue, kRealIoValueSetValueCode, sizeof kRealIoValueSetValueCode);
    FlushInstructionCache(GetCurrentProcess(), mock, mockSize);

    // 1. Signature mismatch check: flip 1 byte at hook context -> must refuse and leave bytes untouched
    mock[aim_drive_fix::kRvaHookCtx + 3] ^= 0xFF;
    assert(aim_drive_fix::install(reinterpret_cast<uintptr_t>(mock), mockSize, testLog) == false);
    assert(aim_drive_fix::isInstalled() == false && aim_drive_fix::isActive() == false);
    assert(memcmp(mock + aim_drive_fix::kRvaCallSite, aim_drive_fix::kOrigCallBytes, 5) == 0);
    mock[aim_drive_fix::kRvaHookCtx + 3] ^= 0xFF; // restore

    // 2. Signature mismatch at ioValue::SetValue -> must refuse
    mock[aim_drive_fix::kRvaIoValueSetValue + 2] ^= 0xFF;
    assert(aim_drive_fix::install(reinterpret_cast<uintptr_t>(mock), mockSize, testLog) == false);
    assert(aim_drive_fix::isInstalled() == false);
    mock[aim_drive_fix::kRvaIoValueSetValue + 2] ^= 0xFF; // restore

    // 3. Matching signature -> installs cleanly!
    assert(aim_drive_fix::install(reinterpret_cast<uintptr_t>(mock), mockSize, testLog) == true);
    assert(aim_drive_fix::isInstalled() == true && aim_drive_fix::isActive() == true);
    assert(mock[aim_drive_fix::kRvaCallSite] == 0xE8);
    assert(memcmp(mock + aim_drive_fix::kRvaCallSite, aim_drive_fix::kOrigCallBytes, 5) != 0);

    // 4. Execute patched call site on a real MockControl!
    auto* ctrl = new MockControl();
    memset(ctrl, 0, sizeof(MockControl));
    for (int i = 0; i < 100; ++i)
    {
        ctrl->inputs[i].scale = 1.f;
        ctrl->inputs[i].blockedDevice = -1;
    }

    using MockCallerFn = void(__fastcall*)(void*);
    MockCallerFn invokeUpdate = reinterpret_cast<MockCallerFn>(mock + 0x9a78f0);

    // 4a. Wheel ACTIVE while aiming: origPostUpdate zeros [71],[72], then our hook restores wheel values!
    ctrl->inputs[71].value = 0.5f;
    ctrl->inputs[72].value = 0.5f;
    aim_drive_fix::updateWheelState(true, -0.65f, 0.80f, 0.20f, 0.90f);
    invokeUpdate(ctrl);
    assert(ctrl->origCalls == 1);
    assert(nearf(ctrl->inputs[59].value, -0.65f));
    assert(nearf(ctrl->inputs[71].value, 0.80f));
    assert(nearf(ctrl->inputs[72].value, 0.20f));
    assert(nearf(ctrl->inputs[76].value, 0.90f));
    assert(ctrl->inputs[71].srcDevice == -1 && ctrl->inputs[71].srcDeviceIndex == -1 && ctrl->inputs[71].srcParam == -5);

    // 4b. Handbrake == 0.0f must NOT clobber existing [76]
    ctrl->inputs[76].value = 0.55f;
    aim_drive_fix::updateWheelState(true, 0.15f, 0.40f, 0.0f, 0.0f);
    invokeUpdate(ctrl);
    assert(ctrl->origCalls == 2);
    assert(nearf(ctrl->inputs[59].value, 0.15f));
    assert(nearf(ctrl->inputs[71].value, 0.40f));
    assert(nearf(ctrl->inputs[72].value, 0.0f));
    assert(nearf(ctrl->inputs[76].value, 0.55f)); // untouched!

    // 4c. Disabled control ([71].disableFlags = 1) must be respected by real ioValue::SetValue
    ctrl->inputs[71].disableFlags = 1;
    ctrl->inputs[71].value = 0.0f;
    aim_drive_fix::updateWheelState(true, 0.25f, 0.95f, 0.0f, 0.0f);
    invokeUpdate(ctrl);
    assert(ctrl->origCalls == 3);
    assert(nearf(ctrl->inputs[71].value, 0.0f)); // respected disable flag!
    ctrl->inputs[71].disableFlags = 0;

    // 4d. Wheel INACTIVE: origPostUpdate runs and zeros [71], hook does NOT inject!
    ctrl->inputs[71].value = 0.9f;
    aim_drive_fix::clearWheelState();
    invokeUpdate(ctrl);
    assert(ctrl->origCalls == 4);
    assert(nearf(ctrl->inputs[71].value, 0.0f));

    // 5. Uninstall restores EXACT original 5 bytes!
    assert(aim_drive_fix::uninstall(true) == true);
    assert(aim_drive_fix::isInstalled() == false && aim_drive_fix::isActive() == false);
    assert(memcmp(mock + aim_drive_fix::kRvaCallSite, aim_drive_fix::kOrigCallBytes, 5) == 0);

    // Calling restored original code still works cleanly!
    ctrl->inputs[71].value = 0.77f;
    aim_drive_fix::updateWheelState(true, 0.5f, 1.0f, 0.0f, 0.0f);
    invokeUpdate(ctrl);
    assert(ctrl->origCalls == 5);
    assert(nearf(ctrl->inputs[71].value, 0.0f)); // orig ran directly, hook is gone!

    delete ctrl;
    VirtualFree(mock, 0, MEM_RELEASE);
    puts("PASS: aim_drive_fix signature verify, +/-2GB trampoline, live mock ioValue::SetValue, disable-flag respect & clean byte restoration");
}

// ---- 1.1.1: wheel absent -> the game thread never enumerates DirectInput again ----
static std::atomic<int> f_syncOpens{0}, f_knownOpens{0}, f_scans{0};
static std::atomic<bool> f_present{false}, f_openOk{false}, f_openedOk{false};
static int f_scanSleepMs = 140;
static bool fakeScan(Candidate& c)
{
    ++f_scans;
    Sleep(f_scanSleepMs); // what EnumDevices costs on the user's PC with the G29 off
    if (f_present)
    {
        c.found = true;
        c.score = 50;
        strncpy_s(c.name, "G29 Driving Force Racing Wheel", _TRUNCATE);
        c.devices = 1;
        snprintf(c.seen[0], sizeof c.seen[0], "device: 'G29 (fake)' score=50");
    }
    return true;
}
static bool fakeOpen(const Candidate* known)
{
    g_lastInitTry = GetTickCount64();
    if (!known)
    {
        ++f_syncOpens;
        Sleep(140); // 1.1.0 path: enumerate on the game thread
        return false;
    }
    ++f_knownOpens;
    Sleep(5); // CreateDevice/Acquire without enumeration
    if (f_openOk)
        f_openedOk = true;
    return f_openOk;
}
struct TickStats
{
    double maxMs = 0, firstMs = 0;
    int ticks = 0;
};
static TickStats runTicks(int ms, bool (*until)() = nullptr)
{
    TickStats st;
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    const ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end)
    {
        QueryPerformanceCounter(&a);
        tick();
        QueryPerformanceCounter(&b);
        const double t = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart;
        if (st.ticks == 0)
            st.firstMs = t;
        else if (t > st.maxMs)
            st.maxMs = t;
        ++st.ticks;
        if (until && until())
            break;
        Sleep(11); // ~ one game frame
    }
    return st;
}
static void resetSearch()
{
    g_dev = nullptr;
    g_syncInitPending = true;
    g_absentLogged = false;
    g_lastScanSubmit = 0;
    g_nextOpenAllowed = 0;
    g_openFailures = 0;
    g_scanReady = false;
    g_scanStop = false;
}

static void testAbsentWheelBackgroundScan()
{
    char tmpDir[MAX_PATH] = {}, iniPath[MAX_PATH] = {};
    GetTempPathA(sizeof tmpDir, tmpDir);
    snprintf(iniPath, sizeof iniPath, "%sg29wheel_test_absent.ini", tmpDir);
    writeTextFile(iniPath, "[General]\nEnable=1\nPreset=LogitechG29\nRecenterButton=19\n");
    strncpy_s(g_ini, iniPath, _TRUNCATE);
    loadConfig();
    recordInitialIniWriteTime();
    g_scanFn = fakeScan;
    g_openFn = fakeOpen;
    g_scanIntervalMs = 100;
    g_openBackoffBaseMs = 400;
    resetSearch();

    // 1. Wheel absent for 3 s: one synchronous attempt at start (as 1.1.0 at load), then only background scans.
    TickStats st = runTicks(3000);
    printf("  absent 3s: ticks=%d first=%.1fms max(after first)=%.2fms syncOpens=%d knownOpens=%d scans=%d\n", st.ticks,
           st.firstMs, st.maxMs, f_syncOpens.load(), f_knownOpens.load(), f_scans.load());
    assert(f_syncOpens == 1);
    assert(f_knownOpens == 0);
    assert(f_scans >= 8);
    assert(st.maxMs < 20.0); // 1.1.0: a 140 ms tick every 3 s

    // 2. Wheel plugged in, but opening fails: one open per backoff step, never a burst, ticks stay light
    //    except the open itself (~5 ms here).
    f_present = true;
    f_openOk = false;
    st = runTicks(1500);
    printf("  present, open fails 1.5s: knownOpens=%d (backoff 400/800 ms) max=%.2fms\n", f_knownOpens.load(), st.maxMs);
    assert(f_knownOpens >= 1 && f_knownOpens <= 3);
    assert(f_syncOpens == 1);
    assert(st.maxMs < 30.0);

    // 3. Opening works: the wheel is opened from the scan result, no enumeration on the game thread.
    f_openOk = true;
    g_nextOpenAllowed = 0;
    st = runTicks(3000, [] { return f_openedOk.load(); });
    printf("  connect: opened=%d knownOpens=%d syncOpens=%d max=%.2fms\n", (int)f_openedOk.load(), f_knownOpens.load(),
           f_syncOpens.load(), st.maxMs);
    assert(f_openedOk);
    assert(f_syncOpens == 1);

    // 4. Device changed in the INI: exactly one synchronous attempt again (1.1.0 behaviour), then background.
    f_present = false;
    f_openOk = false;
    resetSearch();
    g_syncInitPending = false;
    g_absentLogged = true;
    writeTextFile(iniPath, "[General]\nEnable=1\nPreset=LogitechG29\nDeviceName=T300\n");
    G29Wheel_RequestReload();
    const int syncBefore = f_syncOpens;
    st = runTicks(600);
    assert(f_syncOpens == syncBefore + 1);
    assert(st.maxMs < 20.0);

    // 5. A stale scan result from before a device change is ignored.
    f_present = true;
    while (g_scanBusy)
        Sleep(5);
    submitScan(GetTickCount64());
    while (g_scanBusy)
        Sleep(5);
    assert(g_scanReady);
    restartDeviceSearch();
    g_syncInitPending = false;
    g_absentLogged = true; // exercise the generation check itself
    const int knownBefore = f_knownOpens;
    deviceSearchTick(GetTickCount64());
    assert(f_knownOpens == knownBefore); // result was from the old generation

    // 6. Unload while a scan is running (outside DllMain): waits for it, nothing fires afterwards.
    while (g_scanBusy)
        Sleep(5);
    f_scanSleepMs = 300;
    g_scanReady = false;
    submitScan(GetTickCount64());
    Sleep(20);
    const ULONGLONG t0 = GetTickCount64();
    stopDeviceScan(false);
    const ULONGLONG waited = GetTickCount64() - t0;
    printf("  stop with scan in flight: returned after %llu ms, busy=%d ready=%d\n", waited, (int)g_scanBusy.load(),
           (int)g_scanReady.load());
    assert(waited < 1000);
    assert(!g_scanBusy && g_scanWork == nullptr);
    assert(!g_scanReady); // the late result is dropped once stop was requested

    DeleteFileA(iniPath);
    f_scanSleepMs = 140;
    puts("PASS: wheel absent -> no DirectInput enumeration on the game thread (1 sync try, background scans, backoff, "
         "connect, INI device change, stale result, stop)");
}

// The real DirectInput enumeration on this PC, on the worker, while the game thread ticks. The result is thrown
// away so the plugin keeps behaving as "wheel absent" (the G29 may be plugged in on the test PC).
static std::atomic<int> f_realFound{0};
static std::atomic<ULONGLONG> f_realMaxMs{0};
static bool realScanButAbsent(Candidate& c)
{
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    const bool ok = scanAttachedWheel(c);
    QueryPerformanceCounter(&b);
    const ULONGLONG ms = (ULONGLONG)((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart);
    if (ms > f_realMaxMs)
        f_realMaxMs = ms;
    if (c.found)
        ++f_realFound;
    c.found = false;
    return ok;
}
static void testRealBackgroundScanOffThread()
{
    resetSearch();
    g_scanFn = realScanButAbsent; // real EnumDevices, result discarded
    g_openFn = fakeOpen;          // never grab the real wheel in a test
    f_openOk = false;
    g_syncInitPending = false;    // skip the synchronous try: measure only the steady state
    g_absentLogged = true;
    g_scanIntervalMs = 200;
    g_openBackoffBaseMs = 60000;
    {
        Candidate probe = {};
        setCandidateTarget(probe, cfg.deviceName, cfg.deviceGuid);
        probe.quiet = true;
        LARGE_INTEGER f, a, b;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        const bool ok = scanAttachedWheel(probe);
        QueryPerformanceCounter(&b);
        printf("  direct scanAttachedWheel: ok=%d found=%d devices=%d '%s' %.1f ms (this is what 1.1.0 paid on the game "
               "thread every 3 s)\n",
               ok, probe.found, probe.devices, probe.name, (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart);
        assert(ok);
    }
    const int knownBeforeReal = f_knownOpens;
    const int scansBefore = (int)g_scanCount.load();
    TickStats st = runTicks(2500);
    const int scans = (int)g_scanCount.load() - scansBefore;
    printf("  real DirectInput scans on the worker: %d (slowest %llu ms, a wheel was attached in %d of them); "
           "game-thread ticks=%d max=%.2fms; opens attempted=%d\n",
           scans, f_realMaxMs.load(), f_realFound.load(), st.ticks, st.maxMs, f_knownOpens.load() - knownBeforeReal);
    assert(scans >= 5);
    assert(f_realMaxMs >= 20); // the enumeration really ran (and really is slow)
    assert(f_knownOpens == knownBeforeReal);
    assert(st.maxMs < 20.0);
    stopDeviceScan(false);
    puts("PASS: real EnumDevices runs on the thread pool; the ticking thread never pays for it");
}

// ---- 1.2.0: dynamic force feedback math (no hardware, no game) ----
static void testDynamicFfbMath()
{
    char tmpDir[MAX_PATH] = {}, iniPath[MAX_PATH] = {};
    GetTempPathA(sizeof tmpDir, tmpDir);
    snprintf(iniPath, sizeof iniPath, "%sg29wheel_test_ffb.ini", tmpDir);
    writeTextFile(iniPath, "[General]\nPreset=LogitechG29\n");
    strncpy_s(g_ini, iniPath, _TRUNCATE);
    loadConfig();
    assert(cfg.ffbModel == 1 && cfg.softLock && !cfg.invertForce);
    assert(nearf(cfg.satStrength, 60.f) && nearf(cfg.satFullG, 1.f));
    assert(nearf(cfg.collisionStrength, 60.f) && nearf(cfg.collisionMinG, 5.f));
    assert(nearf(cfg.softLockStrength, 100.f) && nearf(cfg.softLockRampDeg, 6.f));

    // Lateral acceleration: heading north at 20 m/s and gaining 1 m/s eastwards in 0.1 s = curving right (+).
    Vec3 v0 = {}, v1 = {};
    v0.y = 20.f;
    v1.x = 1.f;
    v1.y = 20.f;
    const float right = lateralAccel(v0, v1, .1f);
    assert(right > 9.9f && right < 10.1f);
    v1.x = -1.f;
    assert(lateralAccel(v0, v1, .1f) < -9.9f);
    v1.x = 0.f;
    v1.y = 18.f; // straight-line braking is not lateral
    assert(nearf(lateralAccel(v0, v1, .1f), 0.f));
    const Vec3 still = {};
    assert(nearf(lateralAccel(still, still, .1f), 0.f));

    // Wheel position (G29: 900 deg wheel, 540 deg car lock -> 180 deg past the lock on each side).
    DIJOYSTATE2 js = {};
    js.lX = 32767;
    assert(fabsf(steerPosition(js)) < .001f);
    assert(nearf(softLockForce(steerPosition(js), 12.f), 12.f)); // inside the lock: untouched
    js.lX = 65535;
    assert(nearf(steerPosition(js), 900.f / 540.f));
    assert(nearf(softLockForce(steerPosition(js), 0.f), -100.f)); // far past the right lock: full force to the left
    js.lX = 0;
    assert(nearf(softLockForce(steerPosition(js), 0.f), 100.f));
    // 3 deg past the right lock = half of the 6 deg ramp, blended with the force already there
    assert(nearf(softLockForce(1.f + 3.f / 270.f, 0.f), -50.f, .01f));
    assert(nearf(softLockForce(1.f + 3.f / 270.f, 20.f), -40.f, .01f));
    cfg.softLock = false;
    assert(nearf(softLockForce(1.5f, 7.f), 7.f));
    cfg.softLock = true;

    // Game force -> DirectInput magnitude: on Logitech wheels + magnitude turns the wheel left.
    assert(constantMagnitude(-100.f) == 10000); // push left
    assert(constantMagnitude(25.f) == -2500);   // push right
    assert(constantMagnitude(500.f) == -10000); // clamped
    cfg.invertForce = true;
    assert(constantMagnitude(-100.f) == -10000);
    cfg.invertForce = false;
    cfg.steerInvert = true; // a reversed steering axis reverses the force with it
    assert(constantMagnitude(-100.f) == -10000);
    cfg.steerInvert = false;

    DeleteFileA(iniPath);
    puts("PASS: dynamic FFB (lateral acceleration sign, soft lock ramp/blend, force direction & invert)");
}

// ---- 1.2.0: physics offset discovery and guarded wheel reads (synthetic memory, no game) ----
static void testPhysicsProbe()
{
    vphys::ParsedPattern pp = {};
    assert(vphys::parsePattern("3B B7 ? ? ? ? 7D 0D", pp) && pp.len == 8 && !pp.fixed[2] && pp.fixed[6]);
    vphys::ParsedPattern bad = {};
    assert(!vphys::parsePattern("? 7D", bad)); // first byte must be fixed

    // A fake code buffer with the wheel-count instruction (cmp esi,[rdi+0xBF8]; jge) after some noise.
    uint8_t code[64] = {};
    memset(code, 0x3B, 10); // decoys starting with the same byte
    const uint8_t ins[8] = {0x3B, 0xB7, 0xF8, 0x0B, 0x00, 0x00, 0x7D, 0x0D};
    memcpy(code + 20, ins, sizeof ins);
    const uint8_t* hit = vphys::findPattern(code, sizeof code, pp);
    assert(hit == code + 20);
    int32_t disp = 0;
    memcpy(&disp, hit + vphys::kPatNumWheels.dispAt, 4);
    assert(disp == 0xBF8);
    assert(vphys::findPattern(code, 25, pp) == nullptr); // match cut off by the end of the range

    // Guarded reads: a fake vehicle with 2 wheels.
    alignas(16) uint8_t wheelA[0x300] = {}, wheelB[0x300] = {};
    const float compA = .12f, loadB = 3.5f;
    memcpy(wheelA + 0x164, &compA, 4);
    memcpy(wheelB + 0x1BC, &loadB, 4);
    uint8_t* wheelPtrs[2] = {wheelA, wheelB};
    alignas(16) uint8_t vehicle[0xC00] = {};
    uint8_t** arr = wheelPtrs;
    memcpy(vehicle + 0xBF0, &arr, sizeof arr);
    const int32_t count = 2;
    memcpy(vehicle + 0xBF8, &count, 4);
    vphys::Offsets o = {};
    o.wheelsPtr = 0xBF0;
    o.numWheels = 0xBF8;
    o.compression = 0x164;
    o.load = 0x1BC;
    vphys::VehicleSample vs;
    assert(vphys::readVehicle(vehicle, o, vs));
    assert(vs.numWheels == 2 && nearf(vs.wheel[0].compression, .12f) && nearf(vs.wheel[1].load, 3.5f));

    // A wrong offset that points at garbage must fail cleanly, never crash.
    o.wheelsPtr = 0x10; // reads a null pointer
    assert(!vphys::readVehicle(vehicle, o, vs));
    const uintptr_t bogus = 0x10;
    memcpy(vehicle + 0x20, &bogus, sizeof bogus);
    o.wheelsPtr = 0x20; // reads a pointer to unmapped memory
    assert(!vphys::readVehicle(vehicle, o, vs));
    assert(!vphys::readVehicle(nullptr, o, vs));

    // Road feel (defaults: RoadDetailStrength=50, BumpStrength=50, BumpSensitivity=1).
    cfg.roadDetailStrength = 50.f;
    cfg.bumpStrength = 50.f;
    cfg.bumpSensitivity = 1.f;
    const float leftKerb[4] = {2.f, 0.f, 0.f, 0.f};  // front-left wheel thrown up at 2 m/s
    const float rightKerb[4] = {0.f, .75f, 0.f, 0.f};
    const float bothFront[4] = {1.f, 1.f, 0.f, 0.f}; // speed bump: no tug, only a knock
    const float rearOnly[4] = {0.f, 0.f, 1.f, 1.f};
    const float smooth[4] = {.2f, -.1f, .1f, 0.f};   // body roll / normal road
    assert(nearf(roadDetailTarget(leftKerb, 4), -50.f));  // tugs left, saturated
    assert(nearf(roadDetailTarget(rightKerb, 4), 25.f));  // tugs right, half way
    assert(nearf(roadDetailTarget(bothFront, 4), 0.f));
    assert(nearf(roadDetailTarget(leftKerb, 2), 0.f));    // 2-wheelers: no left/right pair
    assert(nearf(bumpHit(bothFront, 4), 1.f) && nearf(bumpHit(rearOnly, 4), .5f) && nearf(bumpHit(rearOnly, 2), 0.f));
    assert(bumpMagnitude(bumpHit(smooth, 4)) == 0);       // below 0.6 m/s: nothing
    assert(bumpMagnitude(.5f) == 0);
    assert(bumpMagnitude(.6f) == 1500);                    // threshold: 30% of 50%
    assert(bumpMagnitude(3.f) == 5000 && bumpMagnitude(9.f) == 5000); // full: 50%
    cfg.bumpSensitivity = 2.f;                             // twice as sensitive: half the speed is enough
    assert(bumpMagnitude(.3f) == 1500 && nearf(roadDetailTarget(rightKerb, 4), 50.f));
    cfg.bumpSensitivity = 1.f;
    cfg.bumpStrength = 0.f;
    assert(bumpMagnitude(3.f) == 0);
    cfg.bumpStrength = 50.f;

    // The test exe has none of the game's instructions: the scan must simply come back empty.
    const vphys::Offsets none = vphys::scanOffsets(reinterpret_cast<const uint8_t*>(GetModuleHandleA(nullptr)), nullptr);
    printf("  scan of the test exe: wheelsPtr=0x%X compression=0x%X load=0x%X (expected 0)\n", none.wheelsPtr,
           none.compression, none.load);
    puts("PASS: physics probe (pattern parse/search, displacement, guarded reads incl. bad pointers)");
}

int main()
{
    g_module = GetModuleHandleA(nullptr); // the ASI always has its own HMODULE; DirectInput8Create needs one
    testPresetsAndDefaults();
    testRecenterAndVkParsing();
    testDynamicFfbMath();
    testPhysicsProbe();
    testHotReloadAndExports();
    testAimDriveFix();
    testAbsentWheelBackgroundScan();
    testRealBackgroundScanOffThread();
    puts("ALL_WHEEL_TESTS_PASSED");
    return 0;
}
