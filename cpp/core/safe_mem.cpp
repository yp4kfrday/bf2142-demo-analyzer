#include "safe_mem.h"

#include <csetjmp>
#include <cstdio>
#include <ctime>
#include <unordered_map>

namespace safemem {

namespace {

std::string g_moduleDir;
PVOID g_vehHandle = nullptr;

struct PageAccess {
    uint8_t readable : 1;
    uint8_t writable : 1;
    uint8_t executable : 1;
};

// Thread-local per-frame 4KB page cache (used from render/game thread).
thread_local std::unordered_map<uintptr_t, PageAccess> g_pageCache;

#if !defined(_MSC_VER)
thread_local bool g_inGuardedOp = false;
thread_local std::jmp_buf g_guardedJmpBuf;
#endif

PageAccess QueryPage(uintptr_t pageBase) {
    auto it = g_pageCache.find(pageBase);
    if (it != g_pageCache.end()) {
        return it->second;
    }

    PageAccess acc{0, 0, 0};
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(pageBase), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        if (mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0) {
            const DWORD p = (mbi.Protect & 0xFF);
            if (p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
                p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) {
                acc.readable = 1;
            }
            if (p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
                p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) {
                acc.writable = 1;
            }
            if (p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ ||
                p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY) {
                acc.executable = 1;
            }
        }
    }
    if (g_pageCache.size() > 2048) {
        g_pageCache.clear();
    }
    g_pageCache.emplace(pageBase, acc);
    return acc;
}

LONG CALLBACK VectoredCrashHandler(PEXCEPTION_POINTERS info) {
    if (!info || !info->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_ACCESS_VIOLATION ||
        code == EXCEPTION_IN_PAGE_ERROR ||
        code == EXCEPTION_ILLEGAL_INSTRUCTION ||
        code == EXCEPTION_STACK_OVERFLOW ||
        code == EXCEPTION_INT_DIVIDE_BY_ZERO) {
        const uintptr_t faultAddr = reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress);
#if !defined(_MSC_VER)
        if (g_inGuardedOp && (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR)) {
            g_inGuardedOp = false;
            LogCrash("Recovered guarded memory/vcall fault via VEH", faultAddr, code);
            std::longjmp(g_guardedJmpBuf, 1);
        }
#endif
        LogCrash("Unhandled hardware exception observed", faultAddr, code);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

using FnThisPtr0 = uintptr_t(__thiscall*)(void*);
using FnThisByte0 = uint8_t(__thiscall*)(void*);
using FnThisFloat0 = float(__thiscall*)(void*);
using FnThisVoidPtr1 = void(__thiscall*)(void*, const void*);
using FnThisVoidFloat1 = void(__thiscall*)(void*, float);

#if defined(_MSC_VER)
bool RawCopyGuarded(void* dst, const void* src, size_t size) {
    __try {
        std::memcpy(dst, src, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool RawVCallPtr0Guarded(FnThisPtr0 fn, void* self, uintptr_t& outRet) {
    __try {
        outRet = fn(self);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRet = 0;
        return false;
    }
}

bool RawVCallByte0Guarded(FnThisByte0 fn, void* self, uint8_t& outRet) {
    __try {
        outRet = fn(self);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRet = 0;
        return false;
    }
}

bool RawVCallVoidPtr1Guarded(FnThisVoidPtr1 fn, void* self, const void* arg1) {
    __try {
        fn(self, arg1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool RawVCallFloat0Guarded(FnThisFloat0 fn, void* self, float& outRet) {
    __try {
        outRet = fn(self);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRet = 0.0f;
        return false;
    }
}

bool RawVCallVoidFloat1Guarded(FnThisVoidFloat1 fn, void* self, float arg1) {
    __try {
        fn(self, arg1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
#else
bool RawCopyGuarded(void* dst, const void* src, size_t size) {
    g_inGuardedOp = true;
    if (setjmp(g_guardedJmpBuf) != 0) {
        g_inGuardedOp = false;
        return false;
    }
    std::memcpy(dst, src, size);
    g_inGuardedOp = false;
    return true;
}

bool RawVCallPtr0Guarded(FnThisPtr0 fn, void* self, uintptr_t& outRet) {
    g_inGuardedOp = true;
    if (setjmp(g_guardedJmpBuf) != 0) {
        g_inGuardedOp = false;
        outRet = 0;
        return false;
    }
    outRet = fn(self);
    g_inGuardedOp = false;
    return true;
}

bool RawVCallByte0Guarded(FnThisByte0 fn, void* self, uint8_t& outRet) {
    g_inGuardedOp = true;
    if (setjmp(g_guardedJmpBuf) != 0) {
        g_inGuardedOp = false;
        outRet = 0;
        return false;
    }
    outRet = fn(self);
    g_inGuardedOp = false;
    return true;
}

bool RawVCallFloat0Guarded(FnThisFloat0 fn, void* self, float& outRet) {
    g_inGuardedOp = true;
    if (setjmp(g_guardedJmpBuf) != 0) {
        g_inGuardedOp = false;
        outRet = 0.0f;
        return false;
    }
    outRet = fn(self);
    g_inGuardedOp = false;
    return true;
}

bool RawVCallVoidPtr1Guarded(FnThisVoidPtr1 fn, void* self, const void* arg1) {
    g_inGuardedOp = true;
    if (setjmp(g_guardedJmpBuf) != 0) {
        g_inGuardedOp = false;
        return false;
    }
    fn(self, arg1);
    g_inGuardedOp = false;
    return true;
}

bool RawVCallVoidFloat1Guarded(FnThisVoidFloat1 fn, void* self, float arg1) {
    g_inGuardedOp = true;
    if (setjmp(g_guardedJmpBuf) != 0) {
        g_inGuardedOp = false;
        return false;
    }
    fn(self, arg1);
    g_inGuardedOp = false;
    return true;
}
#endif

} // namespace

void InitModulePaths(HMODULE hMod) {
    char path[MAX_PATH] = {};
    if (GetModuleFileNameA(hMod, path, MAX_PATH) > 0) {
        std::string full(path);
        size_t pos = full.find_last_of("\\/");
        if (pos != std::string::npos) {
            g_moduleDir = full.substr(0, pos);
            return;
        }
    }
    g_moduleDir = ".";
}

std::string GetModuleDir() {
    if (g_moduleDir.empty()) {
        return ".";
    }
    return g_moduleDir;
}

std::string GetPathNextToDll(const char* filename) {
    return GetModuleDir() + "\\" + filename;
}

void LogCrash(const char* context, uintptr_t addr, DWORD code) {
    std::string path = GetPathNextToDll("crash.log");
    FILE* f = std::fopen(path.c_str(), "a");
    if (!f) {
        return;
    }
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &now);
    char ts[32] = {};
    std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tmBuf);
    std::fprintf(f, "[%s] %s | addr=0x%08X code=0x%08lX\n",
                 ts, context ? context : "Crash",
                 static_cast<unsigned>(addr), static_cast<unsigned long>(code));
    std::fflush(f);
    std::fclose(f);
}

void InstallVectoredCrashLogger() {
    if (!g_vehHandle) {
        g_vehHandle = AddVectoredExceptionHandler(0, VectoredCrashHandler);
    }
}

void RemoveVectoredCrashLogger() {
    if (g_vehHandle) {
        RemoveVectoredExceptionHandler(g_vehHandle);
        g_vehHandle = nullptr;
    }
}

void BeginFramePageCache() {
    g_pageCache.clear();
}

bool IsValidUserRange(uintptr_t addr, size_t size) {
    if (size == 0) {
        return true;
    }
    if (addr < kMinUserAddr || addr >= kMaxUserAddr) {
        return false;
    }
    if (size > kMaxUserAddr - addr) {
        return false;
    }
    return true;
}

bool IsReadableRange(uintptr_t addr, size_t size) {
    if (!IsValidUserRange(addr, size)) {
        return false;
    }
    if (size == 0) {
        return true;
    }
    const uintptr_t firstPage = addr & ~static_cast<uintptr_t>(0xFFF);
    const uintptr_t lastPage = (addr + size - 1) & ~static_cast<uintptr_t>(0xFFF);
    for (uintptr_t p = firstPage; p <= lastPage; p += 0x1000) {
        if (!QueryPage(p).readable) {
            return false;
        }
    }
    return true;
}

bool IsWritableRange(uintptr_t addr, size_t size) {
    if (!IsValidUserRange(addr, size)) {
        return false;
    }
    if (size == 0) {
        return true;
    }
    const uintptr_t firstPage = addr & ~static_cast<uintptr_t>(0xFFF);
    const uintptr_t lastPage = (addr + size - 1) & ~static_cast<uintptr_t>(0xFFF);
    for (uintptr_t p = firstPage; p <= lastPage; p += 0x1000) {
        if (!QueryPage(p).writable) {
            return false;
        }
    }
    return true;
}

bool IsExecutableAddr(uintptr_t addr) {
    if (!IsValidUserRange(addr, 4)) {
        return false;
    }
    const uintptr_t page = addr & ~static_cast<uintptr_t>(0xFFF);
    return QueryPage(page).executable != 0;
}

bool SafeReadBytes(uintptr_t addr, void* outBuf, size_t size) {
    if (!outBuf || size == 0) {
        return false;
    }
    if (!IsReadableRange(addr, size)) {
        return false;
    }
    return RawCopyGuarded(outBuf, reinterpret_cast<const void*>(addr), size);
}

bool SafeWriteBytes(uintptr_t addr, const void* inBuf, size_t size) {
    if (!inBuf || size == 0) {
        return false;
    }
    if (!IsWritableRange(addr, size)) {
        return false;
    }
    return RawCopyGuarded(reinterpret_cast<void*>(addr), inBuf, size);
}

static bool IsPrintableName(const char* s, size_t len) {
    if (len == 0 || len > 48) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        if (c < 0x20 || c == 0x7F) {
            return false;
        }
    }
    return true;
}

std::string SafeReadStdString(uintptr_t addr, size_t maxLen) {
    uint8_t raw[32] = {};
    if (!SafeReadBytes(addr, raw, sizeof(raw))) {
        return {};
    }

    auto tryLayout = [&](size_t bufOff, size_t sizeOff, size_t capOff) -> std::string {
        uint32_t sz = 0;
        uint32_t cp = 0;
        std::memcpy(&sz, raw + sizeOff, 4);
        std::memcpy(&cp, raw + capOff, 4);
        if (sz == 0 || sz > cp || sz > maxLen || cp >= 4096) {
            return {};
        }
        char tmp[64] = {};
        if (cp < 16) {
            if (bufOff + sz > sizeof(raw)) {
                return {};
            }
            std::memcpy(tmp, raw + bufOff, sz);
        } else {
            uint32_t ptr = 0;
            std::memcpy(&ptr, raw + bufOff, 4);
            if (!SafeReadBytes(ptr, tmp, sz)) {
                return {};
            }
        }
        if (!IsPrintableName(tmp, sz)) {
            return {};
        }
        return std::string(tmp, sz);
    };

    // MSVC 2005/2008 28-byte std::string (allocator/proxy at +0, buf at +4, size at +20, cap at +24)
    std::string s = tryLayout(4, 20, 24);
    if (!s.empty()) {
        return s;
    }
    // 24-byte std::string layout (buf at +0, size at +16, cap at +20)
    return tryLayout(0, 16, 20);
}

static bool ResolveVirtualFn(uintptr_t objAddr, size_t vtableByteOffset, uintptr_t& outFn) {
    outFn = 0;
    uintptr_t vtable = 0;
    if (!SafeRead<uintptr_t>(objAddr, vtable)) {
        return false;
    }
    uintptr_t fn = 0;
    if (!SafeRead<uintptr_t>(vtable + vtableByteOffset, fn)) {
        return false;
    }
    if (!IsExecutableAddr(fn)) {
        return false;
    }
    outFn = fn;
    return true;
}

bool SafeVCallPtr0(uintptr_t objAddr, size_t vtableByteOffset, uintptr_t& outRet) {
    outRet = 0;
    uintptr_t fnAddr = 0;
    if (!ResolveVirtualFn(objAddr, vtableByteOffset, fnAddr)) {
        return false;
    }
    return RawVCallPtr0Guarded(reinterpret_cast<FnThisPtr0>(fnAddr), reinterpret_cast<void*>(objAddr), outRet);
}

bool SafeVCallByte0(uintptr_t objAddr, size_t vtableByteOffset, uint8_t& outRet) {
    outRet = 0;
    uintptr_t fnAddr = 0;
    if (!ResolveVirtualFn(objAddr, vtableByteOffset, fnAddr)) {
        return false;
    }
    return RawVCallByte0Guarded(reinterpret_cast<FnThisByte0>(fnAddr), reinterpret_cast<void*>(objAddr), outRet);
}

bool SafeVCallVoidPtr1(uintptr_t objAddr, size_t vtableByteOffset, const void* arg1) {
    uintptr_t fnAddr = 0;
    if (!ResolveVirtualFn(objAddr, vtableByteOffset, fnAddr)) {
        return false;
    }
    return RawVCallVoidPtr1Guarded(reinterpret_cast<FnThisVoidPtr1>(fnAddr), reinterpret_cast<void*>(objAddr), arg1);
}

bool SafeVCallFloat0(uintptr_t objAddr, size_t vtableByteOffset, float& outRet) {
    outRet = 0.0f;
    uintptr_t fnAddr = 0;
    if (!ResolveVirtualFn(objAddr, vtableByteOffset, fnAddr)) {
        return false;
    }
    return RawVCallFloat0Guarded(reinterpret_cast<FnThisFloat0>(fnAddr), reinterpret_cast<void*>(objAddr), outRet);
}

bool SafeVCallVoidFloat1(uintptr_t objAddr, size_t vtableByteOffset, float arg1) {
    uintptr_t fnAddr = 0;
    if (!ResolveVirtualFn(objAddr, vtableByteOffset, fnAddr)) {
        return false;
    }
    return RawVCallVoidFloat1Guarded(reinterpret_cast<FnThisVoidFloat1>(fnAddr), reinterpret_cast<void*>(objAddr), arg1);
}

} // namespace safemem
