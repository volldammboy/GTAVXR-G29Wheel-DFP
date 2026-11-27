# Building G29Wheel 1.2.0

Needs Visual Studio 2022 (x64 C++ tools). Run `build.cmd` in this folder. It:

1. builds an import stub named `ScriptHookV.dll` from `shv_stub.cpp` (never shipped), so `G29Wheel.asi` imports the script hook API under the standard Script Hook V name. **This is deliberate:** the GTAVXR Suite's Mods > Add mod only accepts an `.asi` that imports `ScriptHookV.dll`, and it stores a copy whose import says `GTAVXRHost.dll` (the GTAVXR Script Host). An `.asi` linked straight to `GTAVXRHost.dll` is imported as not loadable (`ASI_WITHOUT_SCRIPTHOOKV`);
2. builds `G29Wheel.asi` (static CRT; imports only ScriptHookV, DINPUT8, USER32 and KERNEL32);
3. builds and runs `camera_test.exe` and `wheel_test.exe`, the same plugin code against a fake game (G29_TEST), including the 1.1.1 background device scan;
4. writes `imports.txt` and `exports.txt` (dumpbin).

`vehicle_physics.h` (1.2.0) holds the read-only wheel physics access: the instruction patterns searched for at script start and the guarded reads.

`build.cmd` expects Visual Studio 2022 Community at its default path. Edit the vcvars64.bat line if yours is elsewhere.
Build outputs are written next to the sources. Install the result with Suite > Mods > Add mod (the .asi together with G29Wheel.ini).
