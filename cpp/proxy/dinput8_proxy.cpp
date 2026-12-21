#include <windows.h>
#include <unknwn.h>

#include <cstdio>
#include <cstring>

namespace {

using FnDirectInput8Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using FnDllCanUnloadNow = HRESULT(WINAPI*)();
using FnDllGetClassObject = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
using FnDllRegisterServer = HRESULT(WINAPI*)();
using FnDllUnregisterServer = HRESULT(WINAPI*)();
using FnGetdfDIJoystick = const void*(WINAPI*)();

HMODULE g_selfMod = nullptr;
HMODULE g_realDInput8 = nullptr;
INIT_ONCE g_initOnce = INIT_ONCE_STATIC_INIT;

FnDirectInput8Create g_pDirectInput8Create = nullptr;
FnDllCanUnloadNow g_pDllCanUnloadNow = nullptr;
FnDllGetClassObject g_pDllGetClassObject = nullptr;
FnDllRegisterServer g_pDllRegisterServer = nullptr;
FnDllUnregisterServer g_pDllUnregisterServer = nullptr;
FnGetdfDIJoystick g_pGetdfDIJoystick = nullptr;

BOOL CALLBACK InitRealDInput8Once(PINIT_ONCE /*initOnce*/, PVOID /*param*/, PVOID* /*ctx*/) {
    char sysDir[MAX_PATH] = {};
    const UINT len = GetSystemDirectoryA(sysDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH - 16) {
        return TRUE;
    }

    char realPath[MAX_PATH] = {};
    std::snprintf(realPath, sizeof(realPath), "%s\\dinput8.dll", sysDir);
    g_realDInput8 = LoadLibraryA(realPath);
    if (g_realDInput8) {
        g_pDirectInput8Create = reinterpret_cast<FnDirectInput8Create>(GetProcAddress(g_realDInput8, "DirectInput8Create"));
        g_pDllCanUnloadNow = reinterpret_cast<FnDllCanUnloadNow>(GetProcAddress(g_realDInput8, "DllCanUnloadNow"));
        g_pDllGetClassObject = reinterpret_cast<FnDllGetClassObject>(GetProcAddress(g_realDInput8, "DllGetClassObject"));
        g_pDllRegisterServer = reinterpret_cast<FnDllRegisterServer>(GetProcAddress(g_realDInput8, "DllRegisterServer"));
        g_pDllUnregisterServer = reinterpret_cast<FnDllUnregisterServer>(GetProcAddress(g_realDInput8, "DllUnregisterServer"));
        g_pGetdfDIJoystick = reinterpret_cast<FnGetdfDIJoystick>(GetProcAddress(g_realDInput8, "GetdfDIJoystick"));
    }
    return TRUE;
}

void EnsureRealDInput8Loaded() {
    InitOnceExecuteOnce(&g_initOnce, InitRealDInput8Once, nullptr, nullptr);
}

bool FileExistsA(const char* path) {
    const DWORD attrs = GetFileAttributesA(path);
    return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

DWORD WINAPI PluginLoaderThread(LPVOID lpParam) {
    HMODULE selfMod = static_cast<HMODULE>(lpParam);
    char modPath[MAX_PATH] = {};
    if (GetModuleFileNameA(selfMod, modPath, MAX_PATH) == 0) {
        return 0;
    }

    char* lastSlash = std::strrchr(modPath, '\\');
    char* lastFwd = std::strrchr(modPath, '/');
    if (lastFwd && (!lastSlash || lastFwd > lastSlash)) {
        lastSlash = lastFwd;
    }
    if (!lastSlash) {
        return 0;
    }
    *(lastSlash + 1) = '\0';

    // Prefer bf2142_internal_shared.dll next to dinput8.dll; fallback to bf2142_internal.dll
    char candidate[MAX_PATH] = {};
    std::snprintf(candidate, sizeof(candidate), "%sbf2142_internal_shared.dll", modPath);
    if (!FileExistsA(candidate)) {
        std::snprintf(candidate, sizeof(candidate), "%sbf2142_internal.dll", modPath);
        if (!FileExistsA(candidate)) {
            return 0;
        }
    }

    LoadLibraryA(candidate);
    return 0;
}

} // namespace

extern "C" {

HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter) {
    EnsureRealDInput8Loaded();
    if (!g_pDirectInput8Create) {
        return E_FAIL;
    }
    return g_pDirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
}

HRESULT WINAPI DllCanUnloadNow() {
    EnsureRealDInput8Loaded();
    if (!g_pDllCanUnloadNow) {
        return S_FALSE;
    }
    return g_pDllCanUnloadNow();
}

HRESULT WINAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    EnsureRealDInput8Loaded();
    if (!g_pDllGetClassObject) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    return g_pDllGetClassObject(rclsid, riid, ppv);
}

HRESULT WINAPI DllRegisterServer() {
    EnsureRealDInput8Loaded();
    if (!g_pDllRegisterServer) {
        return E_FAIL;
    }
    return g_pDllRegisterServer();
}

HRESULT WINAPI DllUnregisterServer() {
    EnsureRealDInput8Loaded();
    if (!g_pDllUnregisterServer) {
        return E_FAIL;
    }
    return g_pDllUnregisterServer();
}

const void* WINAPI GetdfDIJoystick() {
    EnsureRealDInput8Loaded();
    if (!g_pGetdfDIJoystick) {
        return nullptr;
    }
    return g_pGetdfDIJoystick();
}

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*lpReserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_selfMod = hModule;
        DisableThreadLibraryCalls(hModule);
        HANDLE hThread = CreateThread(nullptr, 0, PluginLoaderThread, hModule, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        }
    }
    return TRUE;
}
