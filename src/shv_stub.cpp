// Import-library stub only: produces the .lib that makes G29Wheel.asi import the
// standard script hook API by its usual DLL name. This DLL is never shipped.
#include <windows.h>
#define EXP __declspec(dllexport)
EXP void scriptRegister(HMODULE, void (*)()) {}
EXP void scriptUnregister(HMODULE) {}
EXP void scriptWait(DWORD) {}
EXP void nativeInit(UINT64) {}
EXP void nativePush64(UINT64) {}
EXP PUINT64 nativeCall() { return nullptr; }
EXP BYTE* getScriptHandleBaseAddress(int) { return nullptr; }
