#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static_assert(sizeof(void*) == 4, "bf2142_injector.exe must be compiled as 32-bit x86");

namespace {

constexpr const char* kTargetProcessName = "BF2142.exe";
constexpr const char* kPluginDllName = "bf2142_internal.dll";

std::string ResolveSiblingPath(const char* filename) {
    char exePath[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exePath, MAX_PATH) == 0) {
        return filename;
    }
    std::string full(exePath);
    const size_t slash = full.find_last_of("\\/");
    if (slash != std::string::npos) {
        return full.substr(0, slash + 1) + filename;
    }
    return filename;
}

std::vector<DWORD> FindAllProcessIdsByName(const char* targetName) {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return pids;
    }

    PROCESSENTRY32 pe{};
    pe.dwSize = sizeof(pe);

    if (Process32First(snap, &pe)) {
        do {
            if (_stricmp(pe.szExeFile, targetName) == 0) {
                pids.push_back(pe.th32ProcessID);
            }
        } while (Process32Next(snap, &pe));
    }

    CloseHandle(snap);
    return pids;
}

bool IsModuleAlreadyLoaded(DWORD pid, const char* moduleName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) {
        return false;
    }

    MODULEENTRY32 me{};
    me.dwSize = sizeof(me);
    bool loaded = false;

    if (Module32First(snap, &me)) {
        do {
            if (_stricmp(me.szModule, moduleName) == 0) {
                loaded = true;
                break;
            }
        } while (Module32Next(snap, &me));
    }

    CloseHandle(snap);
    return loaded;
}

} // namespace

int main(int argc, char* argv[]) {
    std::printf("====================================================\n");
    std::printf("   BF2142 v1.51 Plugin Loader (x86)                 \n");
    std::printf("====================================================\n");

    const char* dllArg = (argc >= 2 && argv[1][0] != '\0') ? argv[1] : kPluginDllName;
    const DWORD explicitPid = (argc >= 3) ? static_cast<DWORD>(std::strtoul(argv[2], nullptr, 10)) : 0;

    std::string dllPath = dllArg;
    if (dllPath.find('\\') == std::string::npos && dllPath.find('/') == std::string::npos) {
        dllPath = ResolveSiblingPath(dllArg);
    }
    std::string baseModName = dllPath;
    const size_t slashPos = baseModName.find_last_of("\\/");
    if (slashPos != std::string::npos) {
        baseModName = baseModName.substr(slashPos + 1);
    }

    const DWORD attrs = GetFileAttributesA(dllPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        std::fprintf(stderr, "[-] Error: %s not found at:\n    %s\n", baseModName.c_str(), dllPath.c_str());
        return 1;
    }
    std::printf("[+] Plugin DLL: %s\n", dllPath.c_str());

    DWORD pid = explicitPid;
    if (pid == 0) {
        std::printf("[*] Waiting for %s...\n", kTargetProcessName);
        std::vector<DWORD> pids;
        while ((pids = FindAllProcessIdsByName(kTargetProcessName)).empty()) {
            Sleep(500);
        }
        // When multiple BF2142.exe clients are running, prefer the latest instance that doesn't already have this DLL
        pid = pids.back();
        for (auto it = pids.rbegin(); it != pids.rend(); ++it) {
            if (!IsModuleAlreadyLoaded(*it, baseModName.c_str())) {
                pid = *it;
                break;
            }
        }
        if (pids.size() > 1) {
            std::printf("[*] Detected %zu %s instances; selected PID %lu (pass explicit PID as 2nd arg to override)\n",
                        pids.size(), kTargetProcessName, static_cast<unsigned long>(pid));
        }
    }
    std::printf("[+] Target %s (PID %lu)\n", kTargetProcessName, static_cast<unsigned long>(pid));

    if (IsModuleAlreadyLoaded(pid, baseModName.c_str())) {
        std::printf("[!] %s is already loaded in PID %lu. Press [End] in-game to unload first.\n",
                    baseModName.c_str(), static_cast<unsigned long>(pid));
        return 0;
    }

    HANDLE hProc = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
        FALSE, pid);
    if (!hProc) {
        std::fprintf(stderr, "[-] OpenProcess failed (error %lu). If BF2142.exe runs elevated, launch loader as Administrator.\n",
                     static_cast<unsigned long>(GetLastError()));
        return 1;
    }

    const size_t pathBytes = dllPath.size() + 1;
    LPVOID remoteBuf = VirtualAllocEx(hProc, nullptr, pathBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteBuf) {
        std::fprintf(stderr, "[-] VirtualAllocEx failed (error %lu)\n", static_cast<unsigned long>(GetLastError()));
        CloseHandle(hProc);
        return 1;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(hProc, remoteBuf, dllPath.c_str(), pathBytes, &written) || written != pathBytes) {
        std::fprintf(stderr, "[-] WriteProcessMemory failed (error %lu)\n", static_cast<unsigned long>(GetLastError()));
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return 1;
    }

    HMODULE hKernel32 = GetModuleHandleA("kernel32.dll");
    auto loadLibFn = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        hKernel32 ? GetProcAddress(hKernel32, "LoadLibraryA") : nullptr);
    if (!loadLibFn) {
        std::fprintf(stderr, "[-] Failed to resolve kernel32!LoadLibraryA\n");
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return 1;
    }

    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, loadLibFn, remoteBuf, 0, nullptr);
    if (!hThread) {
        std::fprintf(stderr, "[-] CreateRemoteThread failed (error %lu)\n", static_cast<unsigned long>(GetLastError()));
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return 1;
    }

    WaitForSingleObject(hThread, 10000);
    DWORD remoteModBase = 0;
    GetExitCodeThread(hThread, &remoteModBase);

    CloseHandle(hThread);
    VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
    CloseHandle(hProc);

    if (remoteModBase == 0) {
        std::fprintf(stderr, "[-] LoadLibraryA returned NULL inside target process.\n");
        return 1;
    }

    std::printf("[+] Successfully loaded %s (base 0x%08lX) into %s (PID %lu)!\n",
                baseModName.c_str(), static_cast<unsigned long>(remoteModBase),
                kTargetProcessName, static_cast<unsigned long>(pid));
    std::printf("[*] Hotkeys in-game: [F1] Help | [Tab] Scoreboard | [F4] ESP | [F5] Radar | [F6] POV | [F10] Diagnostics | [End] Unload\n");
    return 0;
}
