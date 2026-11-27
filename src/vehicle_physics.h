#pragma once
// vehicle_physics.h - READ-ONLY access to the game's per-wheel physics (1.2.0, probe stage).
//
// The field offsets of CVehicle / CWheel are not hard-coded: at load the plugin searches the game's code for the
// instructions that access those fields and takes the offset out of each instruction (the same instruction
// sequences the Manual Transmission mod searches for, re-implemented here). A static scan of GTAVXR 1.0.2's
// GTAVXR_SourceBaseline.exe found every pattern used below exactly once.
//
// Nothing here writes game memory. Every read is guarded: a bad pointer only makes that read fail.

#include <windows.h>
#include <cstdint>
#include <cstring>

namespace vphys
{

using LogFn = void (*)(const char* fmt, ...);

struct Offsets
{
    // CVehicle
    int32_t wheelsPtr, numWheels;
    // CWheel
    int32_t compression, angularVelocity, tyreGrip, wetGrip, load, steeringAngle, flags;
};

struct Pattern
{
    const char* name;
    const char* ida;  // "8B 05 ? ? ? ?" style, ? = any byte
    int dispAt;       // where the int32 displacement sits in the match
};

// Parsed pattern: up to 32 bytes.
struct ParsedPattern
{
    uint8_t bytes[32];
    bool fixed[32];
    int len;
};

inline bool parsePattern(const char* ida, ParsedPattern& out)
{
    out.len = 0;
    const char* p = ida;
    while (*p)
    {
        while (*p == ' ')
            ++p;
        if (!*p)
            break;
        if (out.len >= 32)
            return false;
        if (*p == '?')
        {
            out.fixed[out.len] = false;
            out.bytes[out.len] = 0;
            ++out.len;
            while (*p == '?')
                ++p;
            continue;
        }
        auto hex = [](char c) -> int {
            if (c >= '0' && c <= '9')
                return c - '0';
            if (c >= 'a' && c <= 'f')
                return c - 'a' + 10;
            if (c >= 'A' && c <= 'F')
                return c - 'A' + 10;
            return -1;
        };
        const int hi = hex(p[0]), lo = p[1] ? hex(p[1]) : -1;
        if (hi < 0 || lo < 0)
            return false;
        out.fixed[out.len] = true;
        out.bytes[out.len] = (uint8_t)(hi * 16 + lo);
        ++out.len;
        p += 2;
    }
    return out.len > 0 && out.fixed[0];
}

// First match in [begin, begin+size), or nullptr. The first byte of a pattern must be fixed (memchr skips ahead).
inline const uint8_t* findPattern(const uint8_t* begin, size_t size, const ParsedPattern& pat)
{
    if (size < (size_t)pat.len)
        return nullptr;
    const uint8_t* end = begin + size - pat.len + 1;
    const uint8_t* p = begin;
    while (p < end)
    {
        p = static_cast<const uint8_t*>(memchr(p, pat.bytes[0], (size_t)(end - p)));
        if (!p)
            return nullptr;
        int i = 1;
        while (i < pat.len && (!pat.fixed[i] || p[i] == pat.bytes[i]))
            ++i;
        if (i == pat.len)
            return p;
        ++p;
    }
    return nullptr;
}

static constexpr Pattern kPatNumWheels = {"wheel count", "3B B7 ? ? ? ? 7D 0D", 2};
static constexpr Pattern kPatSuspension = {"suspension", "45 0F 57 ? F3 0F 11 ? ? ? 00 00 F3 0F 5C", 8};
static constexpr Pattern kPatMaterial = {"tyre material", "89 8B ? ? 00 00 E8 ? ? ? ? 0F 57 ?", 2};
static constexpr Pattern kPatTraction = {"traction", "0F 2F ? ? ? 00 00 0F 97 C0 EB ? D1 ?", 3};
static constexpr Pattern kPatFlags = {"wheel flags", "75 11 48 8B 01 8B 88", 7};

// Searches one pattern in the executable sections of the image; returns its displacement or 0.
inline int32_t scanDisp(const uint8_t* image, const Pattern& pat, LogFn log)
{
    ParsedPattern pp = {};
    if (!parsePattern(pat.ida, pp))
        return 0;
    __try
    {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
            return 0;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return 0;
        const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
        {
            if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) || !sec->Misc.VirtualSize)
                continue;
            const uint8_t* hit = findPattern(image + sec->VirtualAddress, sec->Misc.VirtualSize, pp);
            if (hit)
            {
                int32_t disp = 0;
                memcpy(&disp, hit + pat.dispAt, sizeof disp);
                return disp;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return 0;
}

// Offsets from the game's code. A field is 0 when its pattern was not found.
inline Offsets scanOffsets(const uint8_t* image, LogFn log)
{
    Offsets o = {};
    const int32_t numWheels = scanDisp(image, kPatNumWheels, log);
    if (numWheels > 8)
    {
        o.numWheels = numWheels;
        o.wheelsPtr = numWheels - 8;
    }
    const int32_t susp = scanDisp(image, kPatSuspension, log);
    if (susp > 0)
    {
        o.compression = susp;
        o.angularVelocity = susp + 0xC;
    }
    const int32_t mat = scanDisp(image, kPatMaterial, log);
    if (mat > 0)
    {
        o.tyreGrip = mat;
        o.wetGrip = mat + 4;
    }
    const int32_t trac = scanDisp(image, kPatTraction, log);
    if (trac > 0x10)
    {
        o.steeringAngle = trac;
        o.load = trac - 0x10;
    }
    const int32_t flags = scanDisp(image, kPatFlags, log);
    if (flags > 0)
        o.flags = flags;
    return o;
}

static constexpr int kMaxWheels = 10;

struct WheelSample
{
    float compression, angularVelocity, tyreGrip, wetGrip, load, steeringAngle;
    uint32_t flags;
};
struct VehicleSample
{
    int numWheels; // as read; samples hold min(numWheels, kMaxWheels)
    WheelSample wheel[kMaxWheels];
};

// Reads every wheel of the vehicle at `vehicle` (the CVehicle address). False if anything is missing or unreadable.
inline bool readVehicle(const uint8_t* vehicle, const Offsets& o, VehicleSample& out)
{
    memset(&out, 0, sizeof out);
    if (!vehicle || !o.wheelsPtr || !o.numWheels)
        return false;
    __try
    {
        out.numWheels = *reinterpret_cast<const int32_t*>(vehicle + o.numWheels);
        if (out.numWheels <= 0 || out.numWheels > 32)
            return false;
        const uint8_t* const* wheels = *reinterpret_cast<const uint8_t* const* const*>(vehicle + o.wheelsPtr);
        if (!wheels)
            return false;
        const int n = out.numWheels < kMaxWheels ? out.numWheels : kMaxWheels;
        for (int i = 0; i < n; ++i)
        {
            const uint8_t* w = wheels[i];
            if (!w)
                return false;
            WheelSample& s = out.wheel[i];
            auto f = [w](int32_t off) { return off ? *reinterpret_cast<const float*>(w + off) : 0.f; };
            s.compression = f(o.compression);
            s.angularVelocity = f(o.angularVelocity);
            s.tyreGrip = f(o.tyreGrip);
            s.wetGrip = f(o.wetGrip);
            s.load = f(o.load);
            s.steeringAngle = f(o.steeringAngle);
            s.flags = o.flags ? *reinterpret_cast<const uint32_t*>(w + o.flags) : 0;
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace vphys
