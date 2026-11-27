#pragma once
// aim_drive_fix.h - Stage 3 experimental Driving-While-Aiming fix for GTAVXR.
//
// Background (verified in GTAVXR_SourceBaseline.exe, ImageBase 0x140000000):
//   - At RVA 0x9a7905 (inside CControl::UpdateInputValues), GTAVXR calls 0x12a164(CControl*, ioValue* m_Inputs).
//   - 0x12a164 -> 0x69644 overwrites m_Inputs[71] (INPUT_VEH_ACCELERATE) and m_Inputs[72] (INPUT_VEH_BRAKE)
//     via 0x62b54 -> 0x181688c (ioValue::SetValue) while aiming with right grip, and overwrites m_Inputs[76]
//     (INPUT_VEH_HANDBRAKE) at 0x6a5f1 every frame in a vehicle.
//   - SET_CONTROL_VALUE_NEXT_FRAME (0xfc3300 -> 0x99f9b8 -> 0x1816f68) writes normalized floats directly
//     ([-1..+1] for steering 59, [0..1] for throttle 71 / brake 72 / handbrake 76) with IoSource {-1, -1, -5},
//     and ioValue::Update (0x181a744) copies them unscaled into ioValue::m_Value (+0x04).
//   - ioValue::SetValue (0x181688c) also takes unscaled normalized floats (0x62b54 multiplies by [0x23c1cc4]=1.0f)
//     and respects disabled flags ([rcx+0x3c] & 1).
//
// Hook strategy:
//   - Strictly verifies 3 exact byte signatures before modifying a single byte.
//   - Allocates a 4KB trampoline within +/-2GB of the call site holding a 14-byte `jmp [rip+0]; dq target`.
//   - Replaces the 5-byte `call 0x12a164` at RVA 0x9a7905 with `call trampoline`.
//   - Our C++ hook calls original 0x12a164(control, inputs) first (preserving all GTAVXR aiming/shooting/VR logic),
//     then—only when enabled, wheel active, and state is fresh—re-applies our wheel's steer/throttle/brake/handbrake
//     to m_Inputs using the game's own ioValue::SetValue (0x181688c) with script source {-1, -1, -5}.
//   - 100% reversible: uninstall() restores the original 5 bytes cleanly.

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace aim_drive_fix
{

using LogFn = void (*)(const char* fmt, ...);

struct IoSource
{
    int32_t device;
    int32_t deviceIndex;
    int32_t parameter;
};

static constexpr IoSource kScriptSource = {-1, -1, -5};

// Verified RVAs in GTAVXR_SourceBaseline.exe
static constexpr uintptr_t kRvaHookCtx = 0x9a78fb;
static constexpr uintptr_t kRvaCallSite = 0x9a7905;
static constexpr uintptr_t kRvaOrigPostUpdate = 0x12a164;
static constexpr uintptr_t kRvaIoValueSetValue = 0x181688c;

static constexpr size_t kIoValueStride = 0x48;
static constexpr int kCtrlVehMoveLR = 59;
static constexpr int kCtrlVehAccelerate = 71;
static constexpr int kCtrlVehBrake = 72;
static constexpr int kCtrlVehHandbrake = 76;

static constexpr ULONGLONG kStateFreshMs = 250;

// Exact expected bytes from GTAVXR_SourceBaseline.exe:
// 0x9a78fb: lea rdx, [rbx+0x83a8]; mov rcx, rbx; call 0x12a164
static constexpr uint8_t kSigHookCtx[15] = {
    0x48, 0x8D, 0x93, 0xA8, 0x83, 0x00, 0x00, 0x48, 0x8B, 0xCB, 0xE8, 0x5A, 0x28, 0x78, 0xFF};
static constexpr uint8_t kOrigCallBytes[5] = {0xE8, 0x5A, 0x28, 0x78, 0xFF};

// 0x12a164: test rdx, rdx; je +0x6d; mov [rsp+8], rbx; mov [rsp+0x10], rbp; mov ...
static constexpr uint8_t kSigOrigFn[16] = {
    0x48, 0x85, 0xD2, 0x74, 0x6D, 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48};

// 0x181688c: mov al, [rcx+0x3a]; mov r9, rcx; test al, 1; je +4; test al, 2; je +6; test byte ptr [rcx+0x3c], ...
static constexpr uint8_t kSigSetValue[16] = {
    0x8A, 0x41, 0x3A, 0x4C, 0x8B, 0xC9, 0xA8, 0x01, 0x74, 0x04, 0xA8, 0x02, 0x74, 0x06, 0xF6, 0x41};

using PostUpdateFn = void(__fastcall*)(void* control, void* inputs);
using IoValueSetValueFn = void(__fastcall*)(void* ioVal, float value, const IoSource* src);

struct RuntimeState
{
    std::atomic<bool> installed{false};
    std::atomic<bool> enabled{false};
    std::atomic<bool> faulted{false};
    std::atomic<bool> wheelActive{false};
    std::atomic<float> steer{0.f};
    std::atomic<float> throttle{0.f};
    std::atomic<float> brake{0.f};
    std::atomic<float> handbrake{0.f};
    std::atomic<ULONGLONG> lastUpdateMs{0};

    uintptr_t moduleBase = 0;
    uintptr_t callSite = 0;
    PostUpdateFn origPostUpdate = nullptr;
    IoValueSetValueFn ioValueSetValue = nullptr;
    uint8_t* trampoline = nullptr;
    LogFn log = nullptr;
};

inline RuntimeState& state()
{
    static RuntimeState s;
    return s;
}

inline void applyWheelInputsGuarded(RuntimeState& st, void* inputs, float s, float t, float b, float hb)
{
    __try
    {
        uint8_t* base = static_cast<uint8_t*>(inputs);
        st.ioValueSetValue(base + kCtrlVehMoveLR * kIoValueStride, s, &kScriptSource);
        st.ioValueSetValue(base + kCtrlVehAccelerate * kIoValueStride, t, &kScriptSource);
        st.ioValueSetValue(base + kCtrlVehBrake * kIoValueStride, b, &kScriptSource);
        if (hb > 0.f)
            st.ioValueSetValue(base + kCtrlVehHandbrake * kIoValueStride, hb, &kScriptSource);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        st.faulted.store(true, std::memory_order_release);
        st.enabled.store(false, std::memory_order_release);
    }
}

inline void __fastcall hookPostControlUpdate(void* control, void* inputs)
{
    RuntimeState& st = state();
    PostUpdateFn orig = st.origPostUpdate;
    if (orig)
        orig(control, inputs);

    if (!inputs || !st.ioValueSetValue)
        return;
    if (!st.enabled.load(std::memory_order_acquire) || st.faulted.load(std::memory_order_acquire))
        return;
    if (!st.wheelActive.load(std::memory_order_acquire))
        return;

    const ULONGLONG now = GetTickCount64();
    const ULONGLONG ts = st.lastUpdateMs.load(std::memory_order_acquire);
    if (ts == 0 || (now >= ts && (now - ts) > kStateFreshMs))
        return;

    const float s = st.steer.load(std::memory_order_relaxed);
    const float t = st.throttle.load(std::memory_order_relaxed);
    const float b = st.brake.load(std::memory_order_relaxed);
    const float hb = st.handbrake.load(std::memory_order_relaxed);
    applyWheelInputsGuarded(st, inputs, s, t, b, hb);
}

inline bool safeCompareBytes(uintptr_t addr, const uint8_t* expected, size_t len)
{
    __try
    {
        return memcmp(reinterpret_cast<const void*>(addr), expected, len) == 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

inline bool safeReadPeImageSize(uintptr_t base, size_t& outSize)
{
    outSize = 0;
    __try
    {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
            return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<size_t>(dos->e_lfanew));
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return false;
        outSize = nt->OptionalHeader.SizeOfImage;
        return outSize > 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

inline uint8_t* allocNear(uintptr_t targetAddr, size_t size)
{
    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const int64_t maxDist = 0x70000000LL; // ~1.75 GB, well inside rel32 (+/- 2GB)

    const uintptr_t minAddr =
        (targetAddr > static_cast<uintptr_t>(maxDist)) ? (targetAddr - static_cast<uintptr_t>(maxDist)) : gran;
    const uintptr_t maxAddr = targetAddr + static_cast<uintptr_t>(maxDist);

    // Search upward from targetAddr first, then downward.
    for (int dir = 0; dir < 2; ++dir)
    {
        uintptr_t cur = (targetAddr & ~(gran - 1));
        if (dir == 1)
        {
            if (cur <= minAddr + gran)
                continue;
            cur -= gran;
        }
        while (cur >= minAddr && cur <= maxAddr)
        {
            MEMORY_BASIC_INFORMATION mbi = {};
            if (!VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof mbi))
                break;

            if (mbi.State == MEM_FREE && mbi.RegionSize >= size)
            {
                uintptr_t regionStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                uintptr_t regionEnd = regionStart + mbi.RegionSize;
                uintptr_t cand = (dir == 0) ? ((regionStart + gran - 1) & ~(gran - 1))
                                            : ((regionEnd - size) & ~(gran - 1));
                if (cand >= regionStart && cand + size <= regionEnd && cand >= minAddr && cand <= maxAddr)
                {
                    int64_t diff = static_cast<int64_t>(cand) - static_cast<int64_t>(targetAddr);
                    if (diff >= -maxDist && diff <= maxDist)
                    {
                        void* p = VirtualAlloc(reinterpret_cast<void*>(cand), size, MEM_RESERVE | MEM_COMMIT,
                                               PAGE_EXECUTE_READWRITE);
                        if (p)
                            return static_cast<uint8_t*>(p);
                    }
                }
            }

            if (dir == 0)
            {
                uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if (next <= cur)
                    break;
                cur = (next + gran - 1) & ~(gran - 1);
            }
            else
            {
                uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                if (base <= minAddr + gran || base <= gran)
                    break;
                cur = (base - 1) & ~(gran - 1);
            }
        }
    }
    return nullptr;
}

inline bool writeCodeBytes(uintptr_t addr, const uint8_t* src, size_t len)
{
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt))
        return false;
    memcpy(reinterpret_cast<void*>(addr), src, len);
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(addr), len);
    return true;
}

inline void updateWheelState(bool active, float steer, float throttle, float brake, float handbrake)
{
    RuntimeState& st = state();
    st.steer.store(steer, std::memory_order_relaxed);
    st.throttle.store(throttle, std::memory_order_relaxed);
    st.brake.store(brake, std::memory_order_relaxed);
    st.handbrake.store(handbrake, std::memory_order_relaxed);
    st.lastUpdateMs.store(GetTickCount64(), std::memory_order_release);
    st.wheelActive.store(active, std::memory_order_release);
}

inline void clearWheelState()
{
    RuntimeState& st = state();
    st.wheelActive.store(false, std::memory_order_release);
    st.steer.store(0.f, std::memory_order_relaxed);
    st.throttle.store(0.f, std::memory_order_relaxed);
    st.brake.store(0.f, std::memory_order_relaxed);
    st.handbrake.store(0.f, std::memory_order_relaxed);
}

inline bool isActive()
{
    const RuntimeState& st = state();
    return st.installed.load(std::memory_order_acquire) && st.enabled.load(std::memory_order_acquire) &&
           !st.faulted.load(std::memory_order_acquire);
}

inline bool isInstalled()
{
    return state().installed.load(std::memory_order_acquire);
}

inline bool install(uintptr_t moduleBase, size_t moduleSize, LogFn logger)
{
    RuntimeState& st = state();
    st.log = logger;

    if (st.installed.load(std::memory_order_acquire))
    {
        st.enabled.store(true, std::memory_order_release);
        return true;
    }

    const size_t minRequired = kRvaIoValueSetValue + sizeof(kSigSetValue);
    if (!moduleBase || moduleSize < minRequired)
    {
        if (logger)
            logger("aim_drive_fix: skipped (module base=0x%llX size=0x%zX < required 0x%zX)",
                   static_cast<unsigned long long>(moduleBase), moduleSize, minRequired);
        return false;
    }

    const uintptr_t ctxAddr = moduleBase + kRvaHookCtx;
    const uintptr_t callSite = moduleBase + kRvaCallSite;
    const uintptr_t origAddr = moduleBase + kRvaOrigPostUpdate;
    const uintptr_t setValAddr = moduleBase + kRvaIoValueSetValue;

    if (!safeCompareBytes(ctxAddr, kSigHookCtx, sizeof(kSigHookCtx)))
    {
        if (logger)
            logger("aim_drive_fix: signature mismatch at hook site 0x%llX (RVA 0x%llX); disabled safely",
                   static_cast<unsigned long long>(ctxAddr), static_cast<unsigned long long>(kRvaHookCtx));
        return false;
    }
    if (!safeCompareBytes(origAddr, kSigOrigFn, sizeof(kSigOrigFn)))
    {
        if (logger)
            logger("aim_drive_fix: signature mismatch at orig fn 0x%llX (RVA 0x%llX); disabled safely",
                   static_cast<unsigned long long>(origAddr), static_cast<unsigned long long>(kRvaOrigPostUpdate));
        return false;
    }
    if (!safeCompareBytes(setValAddr, kSigSetValue, sizeof(kSigSetValue)))
    {
        if (logger)
            logger("aim_drive_fix: signature mismatch at ioValue::SetValue 0x%llX (RVA 0x%llX); disabled safely",
                   static_cast<unsigned long long>(setValAddr), static_cast<unsigned long long>(kRvaIoValueSetValue));
        return false;
    }

    if (st.trampoline)
    {
        const int64_t existingRel =
            static_cast<int64_t>(reinterpret_cast<uintptr_t>(st.trampoline)) - static_cast<int64_t>(callSite + 5);
        if (existingRel < INT32_MIN || existingRel > INT32_MAX)
        {
            VirtualFree(st.trampoline, 0, MEM_RELEASE);
            st.trampoline = nullptr;
        }
    }

    if (!st.trampoline)
    {
        st.trampoline = allocNear(callSite + 5, 4096);
        if (!st.trampoline)
        {
            if (logger)
                logger("aim_drive_fix: failed to allocate trampoline within +/-2GB of 0x%llX",
                       static_cast<unsigned long long>(callSite));
            return false;
        }
    }

    const int64_t rel64 =
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(st.trampoline)) - static_cast<int64_t>(callSite + 5);
    if (rel64 < INT32_MIN || rel64 > INT32_MAX)
    {
        if (logger)
            logger("aim_drive_fix: trampoline out of rel32 range (rel=%lld)", static_cast<long long>(rel64));
        return false;
    }

    // Populate trampoline: FF 25 00 00 00 00 <64-bit target>
    uint8_t stub[14] = {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};
    uintptr_t hookPtr = reinterpret_cast<uintptr_t>(&hookPostControlUpdate);
    memcpy(stub + 6, &hookPtr, sizeof(hookPtr));
    if (!writeCodeBytes(reinterpret_cast<uintptr_t>(st.trampoline), stub, sizeof(stub)))
    {
        if (logger)
            logger("aim_drive_fix: failed to write trampoline");
        return false;
    }

    st.moduleBase = moduleBase;
    st.callSite = callSite;
    st.origPostUpdate = reinterpret_cast<PostUpdateFn>(origAddr);
    st.ioValueSetValue = reinterpret_cast<IoValueSetValueFn>(setValAddr);
    st.faulted.store(false, std::memory_order_release);
    st.enabled.store(true, std::memory_order_release);

    uint8_t patch[5] = {0xE8, 0, 0, 0, 0};
    int32_t rel32 = static_cast<int32_t>(rel64);
    memcpy(patch + 1, &rel32, 4);
    if (!writeCodeBytes(callSite, patch, sizeof(patch)))
    {
        st.enabled.store(false, std::memory_order_release);
        if (logger)
            logger("aim_drive_fix: VirtualProtect failed at callSite 0x%llX",
                   static_cast<unsigned long long>(callSite));
        return false;
    }

    st.installed.store(true, std::memory_order_release);
    if (logger)
        logger("aim_drive_fix: installed at 0x%llX -> tramp 0x%llX (orig=0x%llX setVal=0x%llX)",
               static_cast<unsigned long long>(callSite),
               static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(st.trampoline)),
               static_cast<unsigned long long>(origAddr), static_cast<unsigned long long>(setValAddr));
    return true;
}

inline bool installOnMainModule(LogFn logger)
{
    HMODULE mainMod = GetModuleHandleA(nullptr);
    if (!mainMod)
        return false;
    size_t imgSize = 0;
    if (!safeReadPeImageSize(reinterpret_cast<uintptr_t>(mainMod), imgSize))
    {
        if (logger)
            logger("aim_drive_fix: could not read main module PE header");
        return false;
    }
    return install(reinterpret_cast<uintptr_t>(mainMod), imgSize, logger);
}

inline bool uninstall(bool freeTrampoline = false)
{
    RuntimeState& st = state();
    st.enabled.store(false, std::memory_order_release);
    st.wheelActive.store(false, std::memory_order_release);

    bool restored = true;
    if (st.installed.load(std::memory_order_acquire) && st.callSite)
    {
        restored = writeCodeBytes(st.callSite, kOrigCallBytes, sizeof(kOrigCallBytes));
        st.installed.store(false, std::memory_order_release);
        if (st.log)
            st.log("aim_drive_fix: uninstalled (restored=%d)", restored ? 1 : 0);
    }

    if (freeTrampoline && st.trampoline)
    {
        VirtualFree(st.trampoline, 0, MEM_RELEASE);
        st.trampoline = nullptr;
    }
    return restored;
}

} // namespace aim_drive_fix
