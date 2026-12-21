#pragma once

#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>

namespace safemem {

constexpr uintptr_t kMinUserAddr = 0x00010000;
constexpr uintptr_t kMaxUserAddr = 0x7FFE0000;

void InitModulePaths(HMODULE hMod);
std::string GetModuleDir();
std::string GetPathNextToDll(const char* filename);

void LogCrash(const char* context, uintptr_t addr = 0, DWORD code = 0);
void InstallVectoredCrashLogger();
void RemoveVectoredCrashLogger();

// Reset per-frame VirtualQuery page cache at the start of each frame.
void BeginFramePageCache();

bool IsValidUserRange(uintptr_t addr, size_t size);
bool IsReadableRange(uintptr_t addr, size_t size);
bool IsWritableRange(uintptr_t addr, size_t size);
bool IsExecutableAddr(uintptr_t addr);

bool SafeReadBytes(uintptr_t addr, void* outBuf, size_t size);
bool SafeWriteBytes(uintptr_t addr, const void* inBuf, size_t size);

template <typename T>
inline bool SafeRead(uintptr_t addr, T& outVal) {
    return SafeReadBytes(addr, &outVal, sizeof(T));
}

template <typename T>
inline bool SafeWrite(uintptr_t addr, const T& val) {
    return SafeWriteBytes(addr, &val, sizeof(T));
}

// Safely reads an MSVC x86 std::string (supports both 28-byte and 24-byte SSO/heap layouts).
std::string SafeReadStdString(uintptr_t addr, size_t maxLen = 48);

// Safe __thiscall virtual method invocation helpers (x86 32-bit).
bool SafeVCallPtr0(uintptr_t objAddr, size_t vtableByteOffset, uintptr_t& outRet);
bool SafeVCallByte0(uintptr_t objAddr, size_t vtableByteOffset, uint8_t& outRet);
bool SafeVCallFloat0(uintptr_t objAddr, size_t vtableByteOffset, float& outRet);
bool SafeVCallVoidPtr1(uintptr_t objAddr, size_t vtableByteOffset, const void* arg1);
bool SafeVCallVoidFloat1(uintptr_t objAddr, size_t vtableByteOffset, float arg1);

} // namespace safemem
