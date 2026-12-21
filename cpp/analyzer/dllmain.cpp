#include "aim_analyzer.h"
#include "game_state.h"
#include "math3d.h"
#include "overlay_ui.h"
#include "raycast.h"
#include "safe_mem.h"

#include <windows.h>
#include <d3d9.h>
#include <MinHook.h>

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

#include <atomic>
#include <cstdio>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

static_assert(sizeof(void*) == 4, "bf2142_internal.dll must be compiled as 32-bit x86");

using FnEndScene = HRESULT(WINAPI*)(IDirect3DDevice9*);
using FnReset = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using FnCamSetFov = void(__thiscall*)(void*, float);
using FnCamGetMat = const void*(__thiscall*)(void*);
using FnRendSetCam = uint8_t(__thiscall*)(void*, void*);

HMODULE g_hModule = nullptr;
HWND g_gameHwnd = nullptr;
WNDPROC g_origWndProc = nullptr;

FnEndScene g_origEndScene = nullptr;
FnReset g_origReset = nullptr;
void* g_targetEndScene = nullptr;
void* g_targetReset = nullptr;

FnCamSetFov g_origCamSetFov = nullptr;
FnCamGetMat g_origCamGetProjMat = nullptr;
FnCamGetMat g_origCamGetFrustum = nullptr;
FnRendSetCam g_origRendSetCam1 = nullptr;
FnRendSetCam g_origRendSetCam2 = nullptr;
void* g_targetCamSetFov = nullptr;
void* g_targetCamGetProjMat = nullptr;
void* g_targetCamGetFrustum = nullptr;
void* g_targetRendSetCam1 = nullptr;
void* g_targetRendSetCam2 = nullptr;
uintptr_t g_activeCamVtable = 0;
bool g_camHooksInstalled = false;

std::atomic<float> g_povZoomScale{1.0f};
struct CamZoomSlot {
    uintptr_t cam = 0;
    float rawFov = game::offsets::kDefaultBaseFovRad;
    float appliedFov = game::offsets::kDefaultBaseFovRad;
    bool zoomed = false;
};
CamZoomSlot g_camSlots[16] = {};
size_t g_camSlotNextEvict = 0;

#ifndef DEMO_ONLY_BUILD
using FnSpottedExecute = uint8_t(__thiscall*)(void*, void*);
using FnHudMinimapTick = void(__thiscall*)(void*, float);

FnSpottedExecute g_origSpottedExecute = nullptr;
FnHudMinimapTick g_origHudMinimapTick = nullptr;
void* g_targetSpottedExecute = nullptr;
void* g_targetHudMinimapTick = nullptr;
bool g_diagHooksInstalled = false;

std::atomic<uint32_t> g_spottedEventHits{0};
std::atomic<uint32_t> g_spottedLastTeam{0};
std::atomic<uint32_t> g_spottedLastHudEventId{0};
std::atomic<uintptr_t> g_lastHudMinimapPtr{0};
std::atomic<uint32_t> g_hudMinimapTickCount{0};
#endif

std::atomic<bool> g_running{false};
std::atomic<bool> g_requestUnload{false};
std::atomic<bool> g_renderCleanupDone{false};
bool g_imguiInitialized = false;

game::GameReader g_reader;
aim::AimAnalyzer g_analyzer;
ui::OverlaySettings g_cfg;

int32_t g_lastDemoFollowID = -1;
bool g_hasLastDemoFollow = false;

std::atomic<bool> g_win32MouseBtnSeen{false};
bool g_wasInteractiveUI = false;
bool g_polledLmbDown = false;
bool g_polledRmbDown = false;
bool g_pendingPolledLmbRelease = false;
#ifdef DEMO_ONLY_BUILD
std::atomic<bool> g_demoOnlyLocked{true};
#endif

// Pending hotkey actions queued from WndProc and consumed on the render thread
struct PendingActions {
    std::atomic<bool> cycleNextTarget{false};
    std::atomic<bool> cyclePrevTarget{false};
    std::atomic<bool> togglePOV{false};
    std::atomic<int> povStep{0};
    std::atomic<bool> resetAnalyzer{false};
    std::atomic<bool> dumpDiagnostics{false};
    std::atomic<bool> sbConfirmEnter{false};
    std::atomic<int> sbMoveCursor{0};
} g_actions;

struct EnumWndCtx {
    DWORD pid = 0;
    HWND bestHwnd = nullptr;
    long bestArea = 0;
};

BOOL CALLBACK EnumGameWindowsCb(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumWndCtx*>(lParam);
    DWORD wndPid = 0;
    GetWindowThreadProcessId(hwnd, &wndPid);
    if (wndPid != ctx->pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) {
        return TRUE;
    }
    RECT rc{};
    if (GetClientRect(hwnd, &rc)) {
        const long w = rc.right - rc.left;
        const long h = rc.bottom - rc.top;
        if (w >= 320 && h >= 240 && (w * h) > ctx->bestArea) {
            ctx->bestArea = w * h;
            ctx->bestHwnd = hwnd;
        }
    }
    return TRUE;
}

HWND FindMainGameWindow() {
    EnumWndCtx ctx{};
    ctx.pid = GetCurrentProcessId();
    EnumWindows(EnumGameWindowsCb, reinterpret_cast<LPARAM>(&ctx));
    return ctx.bestHwnd;
}

bool QueryD3D9DeviceVTable(void** outVTable, size_t count) {
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) {
        return false;
    }

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "BF2142D3D9ProbeWnd";
    RegisterClassExA(&wc);

    HWND dummyWnd = CreateWindowExA(0, wc.lpszClassName, "", WS_OVERLAPPEDWINDOW,
                                    0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummyWnd) {
        UnregisterClassA(wc.lpszClassName, wc.hInstance);
        d3d->Release();
        return false;
    }

    D3DPRESENT_PARAMETERS d3dpp{};
    d3dpp.Windowed = TRUE;
    d3dpp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    d3dpp.hDeviceWindow = dummyWnd;
    d3dpp.BackBufferFormat = D3DFMT_UNKNOWN;

    IDirect3DDevice9* dummyDev = nullptr;
    HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dummyWnd,
                                   D3DCREATE_SOFTWARE_VERTEXPROCESSING, &d3dpp, &dummyDev);
    if (FAILED(hr)) {
        d3dpp.Windowed = FALSE;
        hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dummyWnd,
                               D3DCREATE_SOFTWARE_VERTEXPROCESSING, &d3dpp, &dummyDev);
    }

    bool ok = false;
    if (SUCCEEDED(hr) && dummyDev) {
        void** vtbl = *reinterpret_cast<void***>(dummyDev);
        std::memcpy(outVTable, vtbl, count * sizeof(void*));
        dummyDev->Release();
        ok = true;
    }

    DestroyWindow(dummyWnd);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    d3d->Release();
    return ok;
}

LRESULT CALLBACK HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_requestUnload.load(std::memory_order_acquire)) {
        return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
    }

#ifndef DEMO_ONLY_BUILD
    if (msg == WM_SYSKEYDOWN && wParam == VK_F10) {
        if ((lParam & (1 << 30)) == 0) {
            g_cfg.diagOpen = !g_cfg.diagOpen;
        }
        return 0;
    }
    if (msg == WM_SYSKEYUP && wParam == VK_F10) {
        return 0;
    }
#endif

    if (msg == WM_KEYDOWN) {
        const bool firstPress = ((lParam & (1 << 30)) == 0);
        if (firstPress) {
#ifdef DEMO_ONLY_BUILD
            if (g_demoOnlyLocked.load(std::memory_order_relaxed)) {
                if (wParam == VK_END) {
                    g_requestUnload.store(true, std::memory_order_release);
                    return 0;
                }
                if (wParam == VK_F1) {
                    g_cfg.showHelp = !g_cfg.showHelp;
                    return 0;
                }
                if (wParam == VK_ESCAPE && g_cfg.showHelp) {
                    g_cfg.showHelp = false;
                    return 0;
                }
                return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
            }
#endif
            switch (wParam) {
                case VK_END:
                    g_requestUnload.store(true, std::memory_order_release);
                    return 0;
                case VK_F1:
                    g_cfg.showHelp = !g_cfg.showHelp;
                    return 0;
#ifndef DEMO_ONLY_BUILD
                case VK_F2:
                    g_actions.dumpDiagnostics.store(true);
                    return 0;
#endif
                case VK_INSERT:
                    g_cfg.showHUD = !g_cfg.showHUD;
                    return 0;
                case VK_TAB:
                    g_cfg.scoreboardOpen = !g_cfg.scoreboardOpen;
                    return 0;
                case VK_ESCAPE:
                    if (g_cfg.scoreboardOpen) {
                        g_cfg.scoreboardOpen = false;
                        return 0;
                    }
#ifndef DEMO_ONLY_BUILD
                    if (g_cfg.diagOpen) {
                        g_cfg.diagOpen = false;
                        return 0;
                    }
#endif
                    break;
                case VK_NEXT: // PageDown
                    g_actions.cycleNextTarget.store(true);
                    return 0;
                case VK_PRIOR: // PageUp
                    g_actions.cyclePrevTarget.store(true);
                    return 0;
                case VK_F3:
                    g_cfg.showTelemetry = !g_cfg.showTelemetry;
                    g_cfg.SetStatus(g_cfg.showTelemetry ? "Telemetry: ON [F3]" : "Telemetry: OFF [F3]");
                    return 0;
                case VK_F4: {
                    g_cfg.espMode = (g_cfg.espMode + 1) % 4;
                    static const char* kEspToast[] = {
                        "ESP: Skeleton [F4]",
                        "ESP: Box [F4]",
                        "ESP: Both [F4]",
                        "ESP: Off [F4]"
                    };
                    g_cfg.SetStatus(kEspToast[g_cfg.espMode]);
                    return 0;
                }
                case VK_F5:
                    g_cfg.radarMode = (g_cfg.radarMode + 1) % 3;
                    return 0;
                case VK_F6:
                    g_actions.togglePOV.store(true);
                    return 0;
                case VK_OEM_4: // [
                    g_actions.povStep.fetch_sub(1);
                    return 0;
                case VK_OEM_6: // ]
                    g_actions.povStep.fetch_add(1);
                    return 0;
                case VK_F7:
                    g_cfg.laserMode = (g_cfg.laserMode + 1) % 3;
                    return 0;
                case VK_F8:
                    g_cfg.laserLength = math3d::ClampF32(g_cfg.laserLength - 10.0f, 20.0f, 300.0f);
                    return 0;
                case VK_F9:
                    g_cfg.laserLength = math3d::ClampF32(g_cfg.laserLength + 10.0f, 20.0f, 300.0f);
                    return 0;
#ifndef DEMO_ONLY_BUILD
                case VK_F10:
                    g_cfg.diagOpen = !g_cfg.diagOpen;
                    return 0;
#endif
                case VK_F11:
                    g_actions.resetAnalyzer.store(true);
                    return 0;
                case VK_OEM_PLUS:
                case VK_ADD:
                    g_cfg.fovScale = math3d::ClampF32(g_cfg.fovScale + 0.02f, 0.4f, 2.5f);
                    return 0;
                case VK_OEM_MINUS:
                case VK_SUBTRACT:
                    g_cfg.fovScale = math3d::ClampF32(g_cfg.fovScale - 0.02f, 0.4f, 2.5f);
                    return 0;
                case VK_UP:
                    if (g_cfg.scoreboardOpen) {
                        g_actions.sbMoveCursor.fetch_sub(1);
                        return 0;
                    }
                    break;
                case VK_DOWN:
                    if (g_cfg.scoreboardOpen) {
                        g_actions.sbMoveCursor.fetch_add(1);
                        return 0;
                    }
                    break;
                case VK_RETURN:
                    if (g_cfg.scoreboardOpen) {
                        g_actions.sbConfirmEnter.store(true);
                        return 0;
                    }
                    break;
                default:
                    break;
            }
        }
    }

#ifdef DEMO_ONLY_BUILD
    const bool interactiveUI = g_cfg.scoreboardOpen;
#else
    const bool interactiveUI = g_cfg.scoreboardOpen || g_cfg.diagOpen;
#endif
    if (interactiveUI && g_imguiInitialized) {
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK) {
            g_win32MouseBtnSeen.store(true, std::memory_order_relaxed);
        }
        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
            return 1;
        }
        switch (msg) {
            case WM_MOUSEMOVE:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MOUSEWHEEL:
                return 0;
            default:
                break;
        }
    }

    return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
}

void InitImGuiOnRenderThread(IDirect3DDevice9* device) {
    if (g_imguiInitialized) {
        return;
    }

    D3DDEVICE_CREATION_PARAMETERS cp{};
    HWND devWnd = nullptr;
    if (SUCCEEDED(device->GetCreationParameters(&cp)) && IsWindow(cp.hFocusWindow)) {
        devWnd = cp.hFocusWindow;
    }
    if (!devWnd) {
        devWnd = FindMainGameWindow();
    }
    if (!devWnd) {
        return;
    }

    g_gameHwnd = devWnd;
    g_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookedWndProc)));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 5.0f;
    style.FrameRounding = 3.0f;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.09f, 0.11f, 0.94f);
    style.Colors[ImGuiCol_Border] = ImVec4(0.26f, 0.33f, 0.42f, 0.90f);

    // Load system Segoe UI with Cyrillic glyph support for Russian F1 help & UTF-8 nicknames
    const char* fontPath = "C:\\Windows\\Fonts\\segoeui.ttf";
    if (GetFileAttributesA(fontPath) != INVALID_FILE_ATTRIBUTES) {
        io.Fonts->AddFontFromFileTTF(fontPath, 15.0f, nullptr, io.Fonts->GetGlyphRangesCyrillic());
    } else {
        io.Fonts->AddFontDefault();
    }

    ImGui_ImplWin32_Init(g_gameHwnd);
    ImGui_ImplDX9_Init(device);
    g_imguiInitialized = true;
}

CamZoomSlot& FindOrAllocCamSlot(uintptr_t camAddr) {
    for (auto& s : g_camSlots) {
        if (s.cam == camAddr) {
            return s;
        }
    }
    for (auto& s : g_camSlots) {
        if (s.cam == 0) {
            s.cam = camAddr;
            s.rawFov = game::offsets::kDefaultBaseFovRad;
            s.appliedFov = game::offsets::kDefaultBaseFovRad;
            s.zoomed = false;
            return s;
        }
    }
    CamZoomSlot& victim = g_camSlots[g_camSlotNextEvict % 16];
    ++g_camSlotNextEvict;
    victim.cam = camAddr;
    victim.rawFov = game::offsets::kDefaultBaseFovRad;
    victim.appliedFov = game::offsets::kDefaultBaseFovRad;
    victim.zoomed = false;
    return victim;
}

void SyncPerspectiveCamZoom(void* camPtr) {
    if (!camPtr || !g_origCamSetFov || g_requestUnload.load(std::memory_order_acquire)) {
        return;
    }
    const uintptr_t addr = reinterpret_cast<uintptr_t>(camPtr);
    if (addr < safemem::kMinUserAddr || addr >= safemem::kMaxUserAddr) {
        return;
    }
    // ActiveCamera + 0x18 == 1 is orthographic (2D HUD / minimap); 0 is 3D perspective
    const int32_t projMode = *reinterpret_cast<const int32_t*>(addr + 0x18);
    if (projMode == 1) {
        return;
    }
    const float curFov = *reinterpret_cast<const float*>(addr + game::offsets::kCamFovRad24);
    if (!std::isfinite(curFov) || curFov < 0.10f || curFov > 2.60f) {
        return;
    }

    CamZoomSlot& slot = FindOrAllocCamSlot(addr);
    if (!slot.zoomed || std::fabs(curFov - slot.appliedFov) > 1e-3f) {
        if (curFov >= 0.40f && curFov <= 2.20f) {
            slot.rawFov = curFov;
            slot.zoomed = false;
        }
    }

    const float zScale = g_povZoomScale.load(std::memory_order_relaxed);
    if (zScale >= 0.05f && zScale < 0.98f) {
        const float base = (slot.rawFov >= 0.40f && slot.rawFov <= 2.20f)
                               ? slot.rawFov
                               : game::offsets::kDefaultBaseFovRad;
        const float desired = math3d::ClampF32(base * zScale, 0.14f, base);
        if (!slot.zoomed || std::fabs(curFov - desired) > 1e-4f) {
            g_origCamSetFov(camPtr, desired);
            slot.appliedFov = desired;
            slot.zoomed = true;
        }
    } else if (slot.zoomed) {
        const float restore = (slot.rawFov >= 0.40f && slot.rawFov <= 2.20f)
                                  ? slot.rawFov
                                  : game::offsets::kDefaultBaseFovRad;
        if (std::fabs(curFov - restore) > 1e-4f) {
            g_origCamSetFov(camPtr, restore);
        }
        slot.appliedFov = restore;
        slot.zoomed = false;
    }
}

void RestoreAllZoomedCameras() {
    g_povZoomScale.store(1.0f, std::memory_order_relaxed);
    if (!g_origCamSetFov) {
        return;
    }
    for (auto& slot : g_camSlots) {
        if (slot.cam == 0 || !slot.zoomed) {
            continue;
        }
        uintptr_t vt = 0;
        if (safemem::IsWritableRange(slot.cam, 0x180) &&
            safemem::SafeRead<uintptr_t>(slot.cam, vt) &&
            (g_activeCamVtable == 0 || vt == g_activeCamVtable)) {
            const float restore = (slot.rawFov >= 0.40f && slot.rawFov <= 2.20f)
                                      ? slot.rawFov
                                      : game::offsets::kDefaultBaseFovRad;
            void* camObj = reinterpret_cast<void*>(slot.cam);
            g_origCamSetFov(camObj, restore);
            if (g_origCamGetProjMat) {
                g_origCamGetProjMat(camObj);
            }
            slot.appliedFov = restore;
        }
        slot.zoomed = false;
    }
}

void __fastcall HookedCamSetFov(void* self, void* /*edx*/, float fovRad) {
    if (!self || !g_origCamSetFov || g_requestUnload.load(std::memory_order_acquire)) {
        if (g_origCamSetFov) g_origCamSetFov(self, fovRad);
        return;
    }
    const uintptr_t addr = reinterpret_cast<uintptr_t>(self);
    const int32_t projMode = *reinterpret_cast<const int32_t*>(addr + 0x18);
    if (projMode != 1 && std::isfinite(fovRad) && fovRad >= 0.35f && fovRad <= 2.20f) {
        CamZoomSlot& slot = FindOrAllocCamSlot(addr);
        slot.rawFov = fovRad;
        const float zScale = g_povZoomScale.load(std::memory_order_relaxed);
        if (zScale >= 0.05f && zScale < 0.98f) {
            const float desired = math3d::ClampF32(fovRad * zScale, 0.14f, fovRad);
            slot.appliedFov = desired;
            slot.zoomed = true;
            g_origCamSetFov(self, desired);
            return;
        }
        slot.appliedFov = fovRad;
        slot.zoomed = false;
    }
    g_origCamSetFov(self, fovRad);
}

const void* __fastcall HookedCamGetProjMat(void* self, void* /*edx*/) {
    SyncPerspectiveCamZoom(self);
    return g_origCamGetProjMat ? g_origCamGetProjMat(self) : nullptr;
}

const void* __fastcall HookedCamGetFrustum(void* self, void* /*edx*/) {
    SyncPerspectiveCamZoom(self);
    return g_origCamGetFrustum ? g_origCamGetFrustum(self) : nullptr;
}

uint8_t __fastcall HookedRendSetCam1(void* rend, void* /*edx*/, void* cam) {
    const uint8_t ok = g_origRendSetCam1 ? g_origRendSetCam1(rend, cam) : 0;
    SyncPerspectiveCamZoom(cam);
    return ok;
}

uint8_t __fastcall HookedRendSetCam2(void* rend, void* /*edx*/, void* cam) {
    const uint8_t ok = g_origRendSetCam2 ? g_origRendSetCam2(rend, cam) : 0;
    SyncPerspectiveCamZoom(cam);
    return ok;
}

void EnsureEngineCamHooksInstalled(uintptr_t renderer, uintptr_t activeCam) {
    if (g_camHooksInstalled || renderer == 0 || activeCam == 0) {
        return;
    }
    uintptr_t rendVt = 0, camVt = 0;
    if (!safemem::SafeRead<uintptr_t>(renderer, rendVt) ||
        !safemem::SafeRead<uintptr_t>(activeCam, camVt)) {
        return;
    }

    uintptr_t fnSetFov = 0, fnGetProj = 0, fnGetFrustum = 0, fnSetCam1 = 0, fnSetCam2 = 0;
    safemem::SafeRead<uintptr_t>(camVt + game::offsets::kVtCamSetFov, fnSetFov);
    safemem::SafeRead<uintptr_t>(camVt + game::offsets::kVtCamGetProjMat, fnGetProj);
    safemem::SafeRead<uintptr_t>(camVt + 0x78, fnGetFrustum);
    safemem::SafeRead<uintptr_t>(rendVt + 0x50, fnSetCam1);
    safemem::SafeRead<uintptr_t>(rendVt + 0x58, fnSetCam2);

    if (!safemem::IsExecutableAddr(fnSetFov) || !safemem::IsExecutableAddr(fnGetProj)) {
        return;
    }
    g_activeCamVtable = camVt;

    auto installOne = [](uintptr_t targetAddr, LPVOID detour, LPVOID* origOut, void*& savedTarget) {
        if (!safemem::IsExecutableAddr(targetAddr)) return;
        void* tgt = reinterpret_cast<void*>(targetAddr);
        if (MH_CreateHook(tgt, detour, origOut) == MH_OK) {
            if (MH_EnableHook(tgt) == MH_OK) {
                savedTarget = tgt;
            }
        }
    };

    installOne(fnSetFov, reinterpret_cast<LPVOID>(&HookedCamSetFov),
               reinterpret_cast<LPVOID*>(&g_origCamSetFov), g_targetCamSetFov);
    installOne(fnGetProj, reinterpret_cast<LPVOID>(&HookedCamGetProjMat),
               reinterpret_cast<LPVOID*>(&g_origCamGetProjMat), g_targetCamGetProjMat);
    installOne(fnGetFrustum, reinterpret_cast<LPVOID>(&HookedCamGetFrustum),
               reinterpret_cast<LPVOID*>(&g_origCamGetFrustum), g_targetCamGetFrustum);
    installOne(fnSetCam1, reinterpret_cast<LPVOID>(&HookedRendSetCam1),
               reinterpret_cast<LPVOID*>(&g_origRendSetCam1), g_targetRendSetCam1);
    if (fnSetCam2 != fnSetCam1) {
        installOne(fnSetCam2, reinterpret_cast<LPVOID>(&HookedRendSetCam2),
                   reinterpret_cast<LPVOID*>(&g_origRendSetCam2), g_targetRendSetCam2);
    }

    g_camHooksInstalled = (g_targetCamSetFov != nullptr);
}

#ifndef DEMO_ONLY_BUILD
uint8_t __fastcall HookedSpottedExecute(void* self, void* /*edx*/, void* arg) {
    g_spottedEventHits.fetch_add(1, std::memory_order_relaxed);
    if (self) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(self);
        uint8_t team = 0;
        uint32_t hudEvtId = 0;
        if (safemem::SafeRead<uint8_t>(addr + 0x10, team)) {
            g_spottedLastTeam.store(team, std::memory_order_relaxed);
        }
        if (safemem::SafeRead<uint32_t>(addr + 0x20, hudEvtId)) {
            g_spottedLastHudEventId.store(hudEvtId, std::memory_order_relaxed);
        }
    }
    return g_origSpottedExecute ? g_origSpottedExecute(self, arg) : 1;
}

void __fastcall HookedHudMinimapTick(void* self, void* /*edx*/, float dt) {
    g_lastHudMinimapPtr.store(reinterpret_cast<uintptr_t>(self), std::memory_order_relaxed);
    g_hudMinimapTickCount.fetch_add(1, std::memory_order_relaxed);
    if (g_origHudMinimapTick) {
        g_origHudMinimapTick(self, dt);
    }
}

void EnsureDiagProbeHooksInstalled(uintptr_t bf2142Base) {
    if (g_diagHooksInstalled || bf2142Base == 0) {
        return;
    }
    // BF2142.exe v1.51 RVAs (ImageBase 0x00400000):
    // - SpottedEvent::execute = 0x0050E910 (RVA 0x10E910)
    // - HudMinimap::tickSpottedIcons = 0x007840C0 (RVA 0x3840C0)
    const uintptr_t addrSpotted = bf2142Base + 0x10E910;
    const uintptr_t addrMinimap = bf2142Base + 0x3840C0;

    if (safemem::IsExecutableAddr(addrSpotted)) {
        void* tgt = reinterpret_cast<void*>(addrSpotted);
        if (MH_CreateHook(tgt, reinterpret_cast<LPVOID>(&HookedSpottedExecute),
                          reinterpret_cast<LPVOID*>(&g_origSpottedExecute)) == MH_OK) {
            if (MH_EnableHook(tgt) == MH_OK) {
                g_targetSpottedExecute = tgt;
            }
        }
    }
    if (safemem::IsExecutableAddr(addrMinimap)) {
        void* tgt = reinterpret_cast<void*>(addrMinimap);
        if (MH_CreateHook(tgt, reinterpret_cast<LPVOID>(&HookedHudMinimapTick),
                          reinterpret_cast<LPVOID*>(&g_origHudMinimapTick)) == MH_OK) {
            if (MH_EnableHook(tgt) == MH_OK) {
                g_targetHudMinimapTick = tgt;
            }
        }
    }
    g_diagHooksInstalled = true;
}
#endif

void CleanupOnRenderThread() {
    RestoreAllZoomedCameras();
    g_reader.RestoreCameraDefaultFOV();
    if (g_cfg.povEnabled) {
        if (g_cfg.povRestoreCamMode != 0 && g_cfg.hasSelectedTarget) {
            g_reader.SetDemoFollowPlayer(g_cfg.selectedTargetID, false);
        } else {
            g_reader.SetDemoCameraMode(g_cfg.povRestoreCamMode);
        }
        g_cfg.povEnabled = false;
        g_cfg.povActive = false;
    }

    g_analyzer.FlushAndClose();

    if (g_origWndProc && g_gameHwnd && IsWindow(g_gameHwnd)) {
        SetWindowLongPtrA(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
    }

    if (g_imguiInitialized) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imguiInitialized = false;
    }

    g_renderCleanupDone.store(true, std::memory_order_release);
}

void UpdateFrameLogicAndRender(IDirect3DDevice9* device) {
    safemem::BeginFramePageCache();

    D3DVIEWPORT9 vp{};
    float screenW = 1280.0f;
    float screenH = 720.0f;
    if (SUCCEEDED(device->GetViewport(&vp)) && vp.Width > 100 && vp.Height > 100) {
        screenW = static_cast<float>(vp.Width);
        screenH = static_cast<float>(vp.Height);
    }

    // Apply queued POV offset steps
    const int povDelta = g_actions.povStep.exchange(0);
    if (povDelta != 0) {
        const int dir = (povDelta > 0) ? 1 : -1;
        for (int i = 0; i < std::abs(povDelta); ++i) {
            g_cfg.povForwardOffset = game::GameReader::StepPOVOffset(g_cfg.povForwardOffset, dir);
        }
        char msg[48];
        std::snprintf(msg, sizeof(msg), "POV Offset: +%.2fm", g_cfg.povForwardOffset);
        g_cfg.SetStatus(msg);
    }

    ui::FrameSnapshot snap{};
    snap.screenW = screenW;
    snap.screenH = screenH;

    g_reader.ResolveManagers(snap.classMgr, snap.playerMgr, snap.renderer);
    snap.bf2142Base = g_reader.BF2142Base();
#ifndef DEMO_ONLY_BUILD
    EnsureDiagProbeHooksInstalled(snap.bf2142Base);
    snap.spottedEventHits = g_spottedEventHits.load(std::memory_order_relaxed);
    snap.spottedLastTeam = g_spottedLastTeam.load(std::memory_order_relaxed);
    snap.spottedLastHudEventId = g_spottedLastHudEventId.load(std::memory_order_relaxed);
    snap.hudMinimapPtr = g_lastHudMinimapPtr.load(std::memory_order_relaxed);
    snap.hudMinimapTickCount = g_hudMinimapTickCount.load(std::memory_order_relaxed);
#endif
    snap.activeCam = g_reader.ReadCamera(snap.renderer, snap.cam);
    EnsureEngineCamHooksInstalled(snap.renderer, snap.activeCam);
    if (snap.cam.vpWidth <= 100.0f || snap.cam.vpHeight <= 100.0f) {
        snap.cam.vpWidth = screenW;
        snap.cam.vpHeight = screenH;
    }
    snap.demoState = g_reader.ReadDemoState();

#ifdef DEMO_ONLY_BUILD
    const bool demoLocked = !snap.demoState.demoActive;
    g_demoOnlyLocked.store(demoLocked, std::memory_order_relaxed);
    if (demoLocked) {
        g_cfg.espMode = 3;   // Off
        g_cfg.radarMode = 2; // Off
        g_cfg.laserMode = 2; // Off
        g_cfg.showTelemetry = false;
        g_cfg.povEnabled = false;
        g_cfg.povActive = false;
        g_cfg.scoreboardOpen = false;
        RestoreAllZoomedCameras();
        g_reader.RestoreCameraDefaultFOV(snap.activeCam);
        g_actions.cycleNextTarget.store(false);
        g_actions.cyclePrevTarget.store(false);
        g_actions.togglePOV.store(false);
        g_actions.povStep.store(0);
        g_actions.resetAnalyzer.store(false);
        g_actions.dumpDiagnostics.store(false);
        g_actions.sbConfirmEnter.store(false);
        g_actions.sbMoveCursor.store(0);
    }
#else
    constexpr bool demoLocked = false;
#endif

    if (!demoLocked) {
    // Handle F6 POV toggle
    if (g_actions.togglePOV.exchange(false)) {
        if (!g_cfg.povEnabled) {
            if (!snap.demoState.demoActive) {
                g_cfg.SetStatus("POV: Demo Not Active");
            } else {
                g_cfg.povRestoreCamMode = (snap.demoState.cameraMode != 0) ? snap.demoState.cameraMode : 1;
                g_cfg.povEnabled = true;
                char msg[48];
                std::snprintf(msg, sizeof(msg), "POV ON (+%.2fm)", g_cfg.povForwardOffset);
                g_cfg.SetStatus(msg);
            }
        } else {
            g_cfg.povEnabled = false;
            g_cfg.povActive = false;
            RestoreAllZoomedCameras();
            g_reader.RestoreCameraDefaultFOV(snap.activeCam);
            if (snap.demoState.demoActive) {
                if (g_cfg.povRestoreCamMode != 0 && g_cfg.hasSelectedTarget) {
                    g_reader.SetDemoFollowPlayer(g_cfg.selectedTargetID, false);
                } else {
                    g_reader.SetDemoCameraMode(g_cfg.povRestoreCamMode);
                }
            }
            g_cfg.SetStatus("POV OFF");
        }
    }

    snap.players = g_reader.ReadPlayers(snap.playerMgr, snap.cam.pos);
    const auto& allPlayers = snap.players.allPlayers;
    const auto& alivePlayers = snap.players.alivePlayers;

    bool targetChanged = false;
    const char* resetReason = "";
    bool userSwitchedCam = false;

    // Scoreboard arrow navigation + Enter
    const int sbMove = g_actions.sbMoveCursor.exchange(0);
    if (g_cfg.scoreboardOpen && !g_cfg.flatOrder.empty() && sbMove != 0) {
        const int sz = static_cast<int>(g_cfg.flatOrder.size());
        g_cfg.scoreboardCursorIdx = ((g_cfg.scoreboardCursorIdx + sbMove) % sz + sz) % sz;
    }
    if (g_actions.sbConfirmEnter.exchange(false)) {
        if (g_cfg.scoreboardOpen && !g_cfg.flatOrder.empty()) {
            const int idx = std::clamp(g_cfg.scoreboardCursorIdx, 0, static_cast<int>(g_cfg.flatOrder.size()) - 1);
            const int32_t pickID = g_cfg.flatOrder[idx];
            if (!g_cfg.hasSelectedTarget || g_cfg.selectedTargetID != pickID) {
                g_cfg.selectedTargetID = pickID;
                g_cfg.selectedTargetAddr = 0;
                g_cfg.selectedTargetName.clear();
                g_cfg.hasSelectedTarget = true;
                targetChanged = true;
                resetReason = "TARGET SWITCH";
            }
            userSwitchedCam = true;
            g_cfg.scoreboardOpen = false;
        }
    }

    // PageUp / PageDown alive target cycling
    const bool nextTgt = g_actions.cycleNextTarget.exchange(false);
    const bool prevTgt = g_actions.cyclePrevTarget.exchange(false);
    if ((nextTgt || prevTgt) && !alivePlayers.empty()) {
        int aliveIdx = -1;
        for (size_t i = 0; i < alivePlayers.size(); ++i) {
            if (alivePlayers[i].id == g_cfg.selectedTargetID) {
                aliveIdx = static_cast<int>(i);
                break;
            }
        }
        const int nAlive = static_cast<int>(alivePlayers.size());
        if (nextTgt) {
            aliveIdx = (aliveIdx < 0) ? 0 : ((aliveIdx + 1) % nAlive);
        } else {
            aliveIdx = (aliveIdx < 0) ? (nAlive - 1) : ((aliveIdx - 1 + nAlive) % nAlive);
        }
        const auto& chosen = alivePlayers[aliveIdx];
        if (!g_cfg.hasSelectedTarget || g_cfg.selectedTargetID != chosen.id) {
            g_cfg.selectedTargetID = chosen.id;
            g_cfg.selectedTargetAddr = chosen.addr;
            g_cfg.selectedTargetName = chosen.name;
            g_cfg.hasSelectedTarget = true;
            targetChanged = true;
            resetReason = "TARGET SWITCH";
        }
        userSwitchedCam = true;
    }

    // Sync BattleRecorder follow camera (without 1-frame CameraMode=1 reset when POV is active!)
    if (userSwitchedCam && g_cfg.hasSelectedTarget) {
        if (g_reader.SetDemoFollowPlayer(g_cfg.selectedTargetID, g_cfg.povEnabled)) {
            g_lastDemoFollowID = g_cfg.selectedTargetID;
            g_hasLastDemoFollow = true;
        }
    } else if (!g_cfg.povEnabled && snap.demoState.demoActive &&
               snap.demoState.cameraMode != 0 && snap.demoState.followedPlayerID >= 0) {
        if (!g_hasLastDemoFollow || snap.demoState.followedPlayerID != g_lastDemoFollowID) {
            if (!g_cfg.hasSelectedTarget || g_cfg.selectedTargetID != snap.demoState.followedPlayerID) {
                g_cfg.selectedTargetID = snap.demoState.followedPlayerID;
                g_cfg.selectedTargetAddr = 0;
                g_cfg.selectedTargetName.clear();
                g_cfg.hasSelectedTarget = true;
                targetChanged = true;
                resetReason = "TARGET SWITCH";
            }
            g_lastDemoFollowID = snap.demoState.followedPlayerID;
            g_hasLastDemoFollow = true;
        }
    }

    // Initial target bootstrap
    if (!g_cfg.hasSelectedTarget && snap.players.validList) {
        if (!alivePlayers.empty()) {
            g_cfg.selectedTargetID = alivePlayers[0].id;
            g_cfg.selectedTargetAddr = alivePlayers[0].addr;
            g_cfg.selectedTargetName = alivePlayers[0].name;
            g_cfg.hasSelectedTarget = true;
            targetChanged = true;
            resetReason = "INITIAL TARGET";
        } else if (!allPlayers.empty()) {
            g_cfg.selectedTargetID = allPlayers[0].id;
            g_cfg.selectedTargetAddr = allPlayers[0].addr;
            g_cfg.selectedTargetName = allPlayers[0].name;
            g_cfg.hasSelectedTarget = true;
            targetChanged = true;
            resetReason = "INITIAL TARGET";
        }
    }

    // Resolve targetPlayer by stable CPlayer+0xB8 ID first, with CPlayer* pointer fallback
    if (g_cfg.hasSelectedTarget) {
        for (const auto& p : allPlayers) {
            if (p.id == g_cfg.selectedTargetID) {
                snap.targetPlayer = &p;
                break;
            }
        }
        if (!snap.targetPlayer && g_cfg.selectedTargetAddr != 0) {
            for (const auto& p : allPlayers) {
                if (p.addr == g_cfg.selectedTargetAddr) {
                    snap.targetPlayer = &p;
                    g_cfg.selectedTargetID = p.id;
                    break;
                }
            }
        }
        if (snap.targetPlayer) {
            g_cfg.selectedTargetAddr = snap.targetPlayer->addr;
            if (!snap.targetPlayer->name.empty()) {
                g_cfg.selectedTargetName = snap.targetPlayer->name;
            }
        }
    }

    const bool manualReset = g_actions.resetAnalyzer.exchange(false);
    if (manualReset || targetChanged) {
        std::string tName = g_cfg.selectedTargetName;
        if (snap.targetPlayer && !snap.targetPlayer->name.empty()) {
            tName = snap.targetPlayer->name;
        }
        if (tName.empty()) {
            char idBuf[32];
            std::snprintf(idBuf, sizeof(idBuf), "ID %d", g_cfg.selectedTargetID);
            tName = idBuf;
        }
        if (manualReset) {
            resetReason = "MANUAL RESET (F11)";
        }
        g_analyzer.Reset(g_cfg.selectedTargetID, tName, resetReason);
    }

    // Apply First-Person POV directly on the render/game thread
    g_cfg.povActive = false;
    if (g_cfg.povEnabled && snap.demoState.demoActive &&
        snap.targetPlayer && snap.targetPlayer->isAlive && snap.targetPlayer->hasPose) {
        if (g_reader.ApplyFirstPersonPOV(snap.demoState, snap.activeCam, *snap.targetPlayer, g_cfg.povForwardOffset)) {
            g_cfg.povActive = true;
            const math3d::Mat4 renderedProj = snap.cam.projMatrix;
            const bool hadRenderedProj = snap.cam.hasValidProj;
            const float renderedFov1C = snap.cam.fovRad1C;
            const float renderedFov24 = snap.cam.fovRad24;

            snap.activeCam = g_reader.ReadCamera(snap.renderer, snap.cam);
            if (snap.cam.vpWidth <= 100.0f || snap.cam.vpHeight <= 100.0f) {
                snap.cam.vpWidth = screenW;
                snap.cam.vpHeight = screenH;
            }
            if (hadRenderedProj) {
                snap.cam.projMatrix = renderedProj;
                snap.cam.hasValidProj = true;
                snap.cam.fovRad1C = renderedFov1C;
                snap.cam.fovRad24 = renderedFov24;
            }
            snap.demoState = g_reader.ReadDemoState();
        }
    }
    if (g_cfg.povActive && snap.targetPlayer && snap.targetPlayer->isAlive &&
        std::isfinite(snap.targetPlayer->zoomFactor) &&
        snap.targetPlayer->zoomFactor >= 0.05f && snap.targetPlayer->zoomFactor < 0.98f) {
        g_povZoomScale.store(snap.targetPlayer->zoomFactor, std::memory_order_relaxed);
    } else if (g_povZoomScale.load(std::memory_order_relaxed) < 0.999f) {
        RestoreAllZoomedCameras();
    }

    math3d::Vec3 aimPt{};
    snap.bf2142Base = g_reader.BF2142Base();
    snap.closestEnemy = aim::AimAnalyzer::FindClosestEnemy(
        snap.targetPlayer, alivePlayers, aimPt, snap.minAngle, snap.closestDist);
    if (snap.players.validList) {
#ifdef DEMO_ONLY_BUILD
        const bool allowLos = snap.demoState.demoActive;
#else
        const bool allowLos = true;
#endif
        g_analyzer.SetLosContext(snap.bf2142Base, allowLos);
        g_analyzer.ProcessFrame(snap.targetPlayer, snap.closestEnemy, snap.minAngle, snap.closestDist, snap.demoState.demoActive);
        g_analyzer.TrackKills(snap.targetPlayer, allPlayers, snap.closestEnemy, snap.minAngle, snap.closestDist);
    }

#ifndef DEMO_ONLY_BUILD
    const bool wantDump = g_actions.dumpDiagnostics.exchange(false);
    if ((g_cfg.diagOpen || wantDump) && snap.targetPlayer && snap.targetPlayer->soldierPtr != 0) {
        g_reader.InspectSoldierBones(snap.targetPlayer->soldierPtr, snap.targetBoneDiag);
    }

    if (wantDump) {
        std::string dumpPath;
        if (ui::WriteDiagnosticDumpFile(g_cfg, snap, dumpPath)) {
            g_cfg.lastDumpStatus = "Saved snapshot to: " + dumpPath;
            g_cfg.SetStatus("Dumped to dump.txt [F2]");
        } else {
            g_cfg.lastDumpStatus = "ERROR: Failed to write dump.txt";
            g_cfg.SetStatus("Dump failed!");
        }
    }
#endif
    } // end if (!demoLocked)

    // Begin ImGui frame
    ImGuiIO& io = ImGui::GetIO();
#ifdef DEMO_ONLY_BUILD
    const bool interactiveUI = g_cfg.scoreboardOpen;
#else
    const bool interactiveUI = (g_cfg.scoreboardOpen || g_cfg.diagOpen);
#endif
    io.MouseDrawCursor = interactiveUI;

    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();

    // DirectInput8 in BF2142 can swallow WM_LBUTTONDOWN/WM_LBUTTONUP while the OS cursor
    // still moves. Keep mouse position and button state synced when an interactive panel is open.
    if (interactiveUI && g_gameHwnd && GetForegroundWindow() == g_gameHwnd) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(g_gameHwnd, &pt)) {
            RECT rc{};
            if (GetClientRect(g_gameHwnd, &rc) && (rc.right - rc.left) > 0 && (rc.bottom - rc.top) > 0) {
                const float mx = static_cast<float>(pt.x) * (io.DisplaySize.x / static_cast<float>(rc.right - rc.left));
                const float my = static_cast<float>(pt.y) * (io.DisplaySize.y / static_cast<float>(rc.bottom - rc.top));
                io.AddMousePosEvent(mx, my);
            } else {
                io.AddMousePosEvent(static_cast<float>(pt.x), static_cast<float>(pt.y));
            }
        }

        if (!g_win32MouseBtnSeen.load(std::memory_order_relaxed)) {
            const SHORT lmbState = GetAsyncKeyState(VK_LBUTTON);
            const SHORT rmbState = GetAsyncKeyState(VK_RBUTTON);
            const bool lmbNow = (lmbState & 0x8000) != 0;
            const bool rmbNow = (rmbState & 0x8000) != 0;

            if (!g_wasInteractiveUI) {
                g_polledLmbDown = lmbNow;
                g_polledRmbDown = rmbNow;
                g_pendingPolledLmbRelease = false;
            } else {
                if (g_pendingPolledLmbRelease) {
                    io.AddMouseButtonEvent(0, false);
                    g_polledLmbDown = false;
                    g_pendingPolledLmbRelease = false;
                } else if (lmbNow != g_polledLmbDown) {
                    io.AddMouseButtonEvent(0, lmbNow);
                    g_polledLmbDown = lmbNow;
                } else if (!lmbNow && !g_polledLmbDown && (lmbState & 0x0001) != 0) {
                    // Fast click-and-release between two frames
                    io.AddMouseButtonEvent(0, true);
                    g_polledLmbDown = true;
                    g_pendingPolledLmbRelease = true;
                }

                if (rmbNow != g_polledRmbDown) {
                    io.AddMouseButtonEvent(1, rmbNow);
                    g_polledRmbDown = rmbNow;
                }
            }
        }
        g_wasInteractiveUI = true;
    } else if (g_wasInteractiveUI) {
        if (g_polledLmbDown) {
            io.AddMouseButtonEvent(0, false);
            g_polledLmbDown = false;
        }
        if (g_polledRmbDown) {
            io.AddMouseButtonEvent(1, false);
            g_polledRmbDown = false;
        }
        g_pendingPolledLmbRelease = false;
        g_wasInteractiveUI = false;
    }

    ImGui::NewFrame();

    int32_t clickedTargetID = -1;
    bool uiSwitchedTarget = false;
    bool closeScoreboard = false;
    ui::RenderAll(g_cfg, snap, g_analyzer, clickedTargetID, uiSwitchedTarget, closeScoreboard);

    ImGui::EndFrame();

    // Preserve DX9 render state sensitivity while drawing ImGui
    DWORD prevSrgb = 0;
    device->GetRenderState(D3DRS_SRGBWRITEENABLE, &prevSrgb);
    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());

    device->SetRenderState(D3DRS_SRGBWRITEENABLE, prevSrgb);

    if (!demoLocked && uiSwitchedTarget && clickedTargetID >= 0) {
        if (!g_cfg.hasSelectedTarget || g_cfg.selectedTargetID != clickedTargetID) {
            g_cfg.selectedTargetID = clickedTargetID;
            g_cfg.selectedTargetAddr = 0;
            g_cfg.selectedTargetName.clear();
            for (const auto& p : snap.players.allPlayers) {
                if (p.id == clickedTargetID) {
                    g_cfg.selectedTargetAddr = p.addr;
                    g_cfg.selectedTargetName = p.name;
                    break;
                }
            }
            g_cfg.hasSelectedTarget = true;
            g_analyzer.Reset(g_cfg.selectedTargetID,
                             g_cfg.selectedTargetName.empty() ? "Target" : g_cfg.selectedTargetName,
                             "TARGET SWITCH");
        }
        if (g_reader.SetDemoFollowPlayer(g_cfg.selectedTargetID, g_cfg.povEnabled)) {
            g_lastDemoFollowID = g_cfg.selectedTargetID;
            g_hasLastDemoFollow = true;
        }
    }
    if (closeScoreboard) {
        g_cfg.scoreboardOpen = false;
    }
}

HRESULT WINAPI HookedReset(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* pPresentationParameters) {
    if (g_imguiInitialized) {
        ImGui_ImplDX9_InvalidateDeviceObjects();
    }
    const HRESULT hr = g_origReset(device, pPresentationParameters);
    if (SUCCEEDED(hr) && g_imguiInitialized) {
        ImGui_ImplDX9_CreateDeviceObjects();
    }
    return hr;
}

HRESULT WINAPI HookedEndScene(IDirect3DDevice9* device) {
    if (g_requestUnload.load(std::memory_order_acquire)) {
        if (!g_renderCleanupDone.load(std::memory_order_acquire)) {
            CleanupOnRenderThread();
        }
        return g_origEndScene(device);
    }

    InitImGuiOnRenderThread(device);
    if (g_imguiInitialized) {
        UpdateFrameLogicAndRender(device);
    }
    return g_origEndScene(device);
}

DWORD WINAPI MainWorkerThread(LPVOID lpParam) {
    HMODULE selfMod = static_cast<HMODULE>(lpParam);
    safemem::InitModulePaths(selfMod);
    safemem::InstallVectoredCrashLogger();
    raycast::InstallVehGuard();

    g_analyzer.OpenLog(safemem::GetPathNextToDll("aim_log.txt"));

    // Wait for RendDX9.dll and main game window to initialize
    for (int tries = 0; tries < 300; ++tries) {
        if (GetModuleHandleA("RendDX9.dll") != nullptr && FindMainGameWindow() != nullptr) {
            break;
        }
        Sleep(100);
    }

    void* d3d9Vtbl[119] = {};
    if (!QueryD3D9DeviceVTable(d3d9Vtbl, 119)) {
        safemem::LogCrash("Failed to query IDirect3DDevice9 vtable");
        g_analyzer.FlushAndClose();
        raycast::RemoveVehGuard();
        safemem::RemoveVectoredCrashLogger();
        FreeLibraryAndExitThread(selfMod, 1);
        return 1;
    }

    g_targetReset = d3d9Vtbl[16];
    g_targetEndScene = d3d9Vtbl[42];

    if (MH_Initialize() != MH_OK) {
        safemem::LogCrash("MH_Initialize failed");
        g_analyzer.FlushAndClose();
        raycast::RemoveVehGuard();
        safemem::RemoveVectoredCrashLogger();
        FreeLibraryAndExitThread(selfMod, 1);
        return 1;
    }

    if (MH_CreateHook(g_targetReset, reinterpret_cast<LPVOID>(&HookedReset), reinterpret_cast<LPVOID*>(&g_origReset)) != MH_OK ||
        MH_CreateHook(g_targetEndScene, reinterpret_cast<LPVOID>(&HookedEndScene), reinterpret_cast<LPVOID*>(&g_origEndScene)) != MH_OK ||
        MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        safemem::LogCrash("MH_CreateHook / MH_EnableHook failed");
        MH_Uninitialize();
        g_analyzer.FlushAndClose();
        raycast::RemoveVehGuard();
        safemem::RemoveVectoredCrashLogger();
        FreeLibraryAndExitThread(selfMod, 1);
        return 1;
    }

    g_running.store(true, std::memory_order_release);

    // Wait until End hotkey signals clean unload
    while (!g_requestUnload.load(std::memory_order_acquire)) {
        Sleep(50);
    }

    // Give EndScene up to 1.5s to perform render-thread cleanup (restore camera, WndProc, ImGui)
    for (int i = 0; i < 150 && !g_renderCleanupDone.load(std::memory_order_acquire); ++i) {
        Sleep(10);
    }
    if (!g_renderCleanupDone.load(std::memory_order_acquire)) {
        // Fallback if window is minimized and EndScene is paused
        CleanupOnRenderThread();
    }

    MH_DisableHook(MH_ALL_HOOKS);
#ifndef DEMO_ONLY_BUILD
    if (g_targetHudMinimapTick) MH_RemoveHook(g_targetHudMinimapTick);
    if (g_targetSpottedExecute) MH_RemoveHook(g_targetSpottedExecute);
#endif
    if (g_targetRendSetCam2) MH_RemoveHook(g_targetRendSetCam2);
    if (g_targetRendSetCam1) MH_RemoveHook(g_targetRendSetCam1);
    if (g_targetCamGetFrustum) MH_RemoveHook(g_targetCamGetFrustum);
    if (g_targetCamGetProjMat) MH_RemoveHook(g_targetCamGetProjMat);
    if (g_targetCamSetFov) MH_RemoveHook(g_targetCamSetFov);
    MH_RemoveHook(g_targetEndScene);
    MH_RemoveHook(g_targetReset);
    Sleep(40); // Ensure no thread is inside hook trampoline before uninitializing
    MH_Uninitialize();

    raycast::RemoveVehGuard();
    safemem::RemoveVectoredCrashLogger();
    g_running.store(false, std::memory_order_release);

    FreeLibraryAndExitThread(selfMod, 0);
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
        HANDLE hThread = CreateThread(nullptr, 0, MainWorkerThread, hModule, 0, nullptr);
        if (hThread) {
            CloseHandle(hThread);
        }
    }
    return TRUE;
}
