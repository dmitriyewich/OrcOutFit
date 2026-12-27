#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <d3d9.h>
#include <tlhelp32.h>

#include <atomic>
#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>

#include "overlay.h"

#include "orc_app.h"
#include "orc_cursor_patches.h"
#include "orc_log.h"
#include "samp_bridge.h"
#include "external/MinHook/include/MinHook.h"

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"

#include "game_sa/CPad.h"
#include "game_sa/CMenuManager.h"
#include "game_sa/rw/skeleton.h"
#include "game_sa/rw/rwcore.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

extern RsGlobalType& RsGlobal;

namespace overlay {
namespace {

constexpr char kDummyWindowClassName[] = "OrcOutFitD3D9DummyWindow";
constexpr float kUiFontDefaultSize = 15.0f;
constexpr float kUiFontMinSize = 13.0f;
constexpr float kUiFontMaxSize = 22.0f;
constexpr float kUiManualScaleMin = 0.75f;
constexpr float kUiManualScaleMax = 1.60f;
constexpr float kUiLayoutScaleMin = 0.70f;
constexpr float kUiLayoutScaleMax = 1.80f;
constexpr float kUiAutoScaleMin = 0.85f;
constexpr float kUiAutoScaleMax = 1.35f;
constexpr float kUiReferenceWidth = 1366.0f;
constexpr float kUiReferenceHeight = 768.0f;
constexpr uintptr_t kGtaWindowHandleAddress = 0x00C8CF88u;
// Outside GTA's named CPad disable flags. GTA gates controls on the entire field.
constexpr unsigned short kOverlayControlBlock = 0x8000u;

using EndSceneFn = HRESULT(__stdcall*)(IDirect3DDevice9*);
using PresentFn = HRESULT(__stdcall*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using ResetFn = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);

std::atomic_bool g_attachStarted{ false };
std::atomic_bool g_shutdownRequested{ false };
std::atomic_bool g_hooksInstalled{ false };

HANDLE  g_initThread     = nullptr;
bool    g_imguiInited    = false;
bool    g_menuOpen       = false;
bool    g_renderFaulted  = false;
bool    g_deviceObjectsLost = false;
bool    g_uiHasInput = false;
bool    g_gameLocked = false;
bool    g_keepLockForExternalMenu = false;
bool    g_ownsControlBit = false;
bool    g_ownsCapture = false;
unsigned g_uiMouseButtons = 0;
POINT   g_previewCursor{};
bool    g_restorePreviewCursor = false;
std::uint64_t g_nextPatchAttemptMs = 0;
int     g_pressedToggleVk = 0;
UINT    g_pressedToggleScan = 0;
bool    g_activationKeyCapture = false;
int     g_capturedActivationVk = 0;
// 0..511: physical scan codes (including E0), 512..767: VK fallback for messages without a scan code.
std::bitset<768> g_captureKeysDown;
// TranslateMessage may queue character messages behind the associated key-up.
std::bitset<512> g_captureCharacters;
HWND    g_hwnd           = nullptr;
WNDPROC g_origProc       = nullptr;
IDirect3DDevice9* g_imguiDevice = nullptr; // Reference owned by the DX9 backend.
DrawFn  g_drawFn         = nullptr;
int     g_toggleVk       = VK_F7;
bool    g_hotkeyEnabled  = true;
float   g_currentUiScale = 1.0f;
float   g_currentUiAutoScale = 1.0f;
bool    g_styleApplied = false;
int     g_styleDisplayW = 0;
int     g_styleDisplayH = 0;
bool    g_styleAutoScale = true;
float   g_styleManualScale = 0.0f;
float   g_styleFontSize = 0.0f;

void* g_endSceneTarget = nullptr;
void* g_presentTarget  = nullptr;
void* g_resetTarget    = nullptr;

EndSceneFn g_originalEndScene = nullptr;
PresentFn  g_originalPresent  = nullptr;
ResetFn    g_originalReset    = nullptr;

OrcCursorPatches g_spPatches;
std::uint64_t g_nextPatchReleaseMs = 0;
std::array<const volatile BYTE*, 2> g_externalMenuFlags{};
IDirect3DDevice9* g_lastRwDevice = nullptr;
IDirect3DDevice9* g_lastDetourDevice = nullptr;

const volatile BYTE* g_nativePanelFlag = nullptr;
using IsBrowserControlledFn = unsigned char (__cdecl*)();
HMODULE g_browserModule = nullptr;
IsBrowserControlledFn g_isBrowserControlled = nullptr;

struct ExternalMenuBuild {
    DWORD timeStamp;
    DWORD imageSize;
    DWORD entryPoint;
    DWORD menuRead;
    DWORD menuFlag;
    bool nativeCursor = false;
};
constexpr ExternalMenuBuild kExternalMenuBuilds[] = {
    {0x6B22D82D, 0x6CE000, 0x1135C0, 0xC00E6, 0x5175EC}, // 1.1
    {0x6B234123, 0x6D5000, 0x117290, 0xC37D6, 0x51E65C}, // 1.2
    {0x6AE678FC, 0x1CF000, 0xC5D89, 0x1587C, 0xF0A8F, true}, // Chat settings, owns native mode 2
};

const volatile BYTE* FindExternalMenuFlag(const MODULEENTRY32W& module, bool& nativeCursor) {
    for (const auto& build : kExternalMenuBuilds) {
        if (module.modBaseSize != build.imageSize)
            continue;
        __try {
            const auto* base = module.modBaseAddr;
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0
                || static_cast<DWORD>(dos->e_lfanew) > build.imageSize - sizeof(IMAGE_NT_HEADERS32))
                return nullptr;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC
                || nt->FileHeader.TimeDateStamp != build.timeStamp
                || nt->OptionalHeader.AddressOfEntryPoint != build.entryPoint)
                return nullptr;

            // Match the instruction and its relocated operand, even for renamed modules.
            const BYTE* read = base + build.menuRead;
            if (build.nativeCursor ? (read[0] != 0x80 || read[1] != 0x3D || read[6] != 0) : read[0] != 0xA0)
                return nullptr;
            std::uint32_t target = 0;
            std::memcpy(&target, read + (build.nativeCursor ? 2 : 1), sizeof(target));
            const BYTE* flag = base + build.menuFlag;
            if (target == reinterpret_cast<std::uintptr_t>(flag)) {
                nativeCursor = build.nativeCursor;
                return flag;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }
    return nullptr;
}

void BindExternalMenuFlags() {
    HANDLE modules = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (modules == INVALID_HANDLE_VALUE)
        return;
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    std::size_t count = 0;
    for (BOOL found = Module32FirstW(modules, &module); found;
         found = Module32NextW(modules, &module)) {
        bool nativeCursor = false;
        if (const auto* flag = FindExternalMenuFlag(module, nativeCursor)) {
            if (nativeCursor)
                g_nativePanelFlag = flag;
            else if (count < g_externalMenuFlags.size())
                g_externalMenuFlags[count++] = flag;
            OrcLogInfo("overlay: external menu state bound native=%d", nativeCursor);
        }
    }
    CloseHandle(modules);
}

bool MenuFlagSet(const volatile BYTE* flag) {
    __try {
        return flag && *flag != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsExternalMenuOpen() {
    return MenuFlagSet(g_externalMenuFlags[0]) || MenuFlagSet(g_externalMenuFlags[1]);
}

// This CEF build controls GTA independently of SA:MP. Bind its read-only
// query only for the verified x86 exports. Never load a browser ourselves.
void BindBrowserInput() {
    HMODULE module = nullptr;
    if (g_browserModule || !samp_bridge::IsSampBuildKnown() || !GetModuleHandleExW(0, L"loader.dll", &module))
        return;
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto query = GetProcAddress(module, "isAnyControlled");
    if (reinterpret_cast<std::uintptr_t>(query) != base + 0x14B104
        || reinterpret_cast<std::uintptr_t>(GetProcAddress(module, "getBrowserControlState")) != base + 0x14AFC4
        || reinterpret_cast<std::uintptr_t>(GetProcAddress(module, "hideAllCursors")) != base + 0x14B094) {
        FreeLibrary(module);
        return;
    }
    g_browserModule = module;
    g_isBrowserControlled = reinterpret_cast<IsBrowserControlledFn>(query);
    OrcLogInfo("overlay: browser input query bound");
}

bool BrowserOwnsInput() {
    if (!g_isBrowserControlled)
        return false;
    __try {
        return g_isBrowserControlled() != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        g_isBrowserControlled = nullptr;
        OrcLogError("overlay: browser input query disabled ex=0x%08X", GetExceptionCode());
        return false;
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
void ClearUiInput();
HRESULT __stdcall EndSceneDetour(IDirect3DDevice9* device);
HRESULT __stdcall PresentDetour(
    IDirect3DDevice9* device,
    const RECT* sourceRect,
    const RECT* destRect,
    HWND overrideWindow,
    const RGNDATA* dirtyRegion);
HRESULT __stdcall ResetDetour(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params);

bool IsMouseMsg(UINT message) {
    switch (message) {
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP:
    case WM_XBUTTONDBLCLK:
        return true;
    default:
        return false;
    }
}

bool IsRightMouseButtonMsg(UINT message) {
    return message == WM_RBUTTONDOWN || message == WM_RBUTTONUP || message == WM_RBUTTONDBLCLK;
}

bool IsKeyMsg(UINT message) {
    switch (message) {
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_IME_CHAR:
    case WM_IME_COMPOSITION:
        return true;
    default:
        return false;
    }
}

bool IsWindowChromeMsg(UINT message, WPARAM wparam) {
    if (message == WM_CLOSE)
        return true;
    if (message == WM_SYSCOMMAND && (wparam & 0xFFF0) == SC_CLOSE)
        return true;
    switch (message) {
    case WM_NCHITTEST:
    case WM_NCMOUSEMOVE:
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONUP:
    case WM_NCLBUTTONDBLCLK:
    case WM_NCRBUTTONDOWN:
    case WM_NCRBUTTONUP:
    case WM_NCRBUTTONDBLCLK:
    case WM_NCMBUTTONDOWN:
    case WM_NCMBUTTONUP:
    case WM_NCMBUTTONDBLCLK:
        return true;
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
        return wparam == VK_F4 || wparam == VK_TAB || wparam == VK_RETURN;
    default:
        return false;
    }
}

bool HasGameFocus() {
    return g_hwnd && GetForegroundWindow() == g_hwnd && GetFocus() == g_hwnd;
}

bool CanCaptureActivationKey() {
    return g_menuOpen && g_uiHasInput && !FrontEndMenuManager.m_bMenuActive && HasGameFocus()
        && !IsExternalMenuOpen() && !MenuFlagSet(g_nativePanelFlag) && !BrowserOwnsInput()
        && !samp_bridge::IsSampInputBusy();
}

bool IsActivationKeyCandidate(WPARAM vk) {
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
    case VK_PROCESSKEY: case VK_PACKET:
        return false;
    default:
        return vk >= VK_BACK && vk < 0xFF;
    }
}

bool HandleActivationKeyCapture(UINT message, WPARAM wparam, LPARAM lparam) {
    const bool character = message == WM_CHAR || message == WM_SYSCHAR
        || message == WM_DEADCHAR || message == WM_SYSDEADCHAR;
    if (!character && !IsKeyMsg(message))
        return false;

    const bool keyDown = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const bool keyUp = message == WM_KEYUP || message == WM_SYSKEYUP;
    const UINT flags = HIWORD(lparam);
    const UINT scan = flags & (0xFF | KF_EXTENDED);
    const size_t keyIndex = scan ? scan : 512 + (wparam & 0xFF);
    // Drain the captured press even after the popup has closed or the binding has changed.
    if (keyDown || keyUp) {
        if (g_captureKeysDown.test(keyIndex)) {
            if (keyUp) {
                g_captureKeysDown.reset(keyIndex);
                return true;
            }
            if (flags & KF_REPEAT)
                return true;
            // A fresh press also recovers if Windows never delivered the previous release.
            g_captureKeysDown.reset(keyIndex);
        }
        if (keyDown && !(flags & KF_REPEAT) && scan)
            g_captureCharacters.reset(scan);
    } else if (character && scan && g_captureCharacters.test(scan)) {
        return true;
    }

    if (!g_activationKeyCapture)
        return false;
    if (!CanCaptureActivationKey()) {
        CancelActivationKeyCapture();
        return false;
    }
    if (IsWindowChromeMsg(message, wparam) || (flags & KF_ALTDOWN)
        || ((keyDown || keyUp) && (wparam == VK_LWIN || wparam == VK_RWIN)))
        return false;

    if (keyDown) {
        if (flags & KF_REPEAT)
            return true;
        g_captureKeysDown.set(keyIndex);
        if (scan)
            g_captureCharacters.set(scan);
        if (wparam == VK_ESCAPE) {
            CancelActivationKeyCapture();
        } else if (!g_capturedActivationVk && IsActivationKeyCandidate(wparam)
            && !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_SHIFT) & 0x8000)
            && !(GetKeyState(VK_MENU) & 0x8000)
            && !(GetKeyState(VK_LWIN) & 0x8000) && !(GetKeyState(VK_RWIN) & 0x8000)) {
            g_capturedActivationVk = static_cast<int>(wparam);
        }
        return true;
    }
    // Let releases of keys held before capture reach their original input handler.
    return !keyUp;
}

void EndUiCapture() {
    g_uiMouseButtons = 0;
    if (g_ownsCapture) {
        g_ownsCapture = false; // ReleaseCapture can synchronously send WM_CAPTURECHANGED.
        if (GetCapture() == g_hwnd)
            ReleaseCapture();
    }
}

// GTA and ImGui share an HWND. The stock backend releases its capture even
// on an unmatched button-up. Pair only buttons that started in our UI.
bool HandleUiMouse(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    int button;
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP:
        button = ImGuiMouseButton_Left;
        break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP:
        button = ImGuiMouseButton_Middle;
        break;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP:
        button = GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? 3 : 4;
        break;
    default:
        ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam);
        return true;
    }

    const unsigned mask = 1u << button;
    const bool down = message != WM_LBUTTONUP && message != WM_MBUTTONUP && message != WM_XBUTTONUP;
    if (!down && !(g_uiMouseButtons & mask))
        return false;
    if (down) {
        if (!g_uiMouseButtons && !GetCapture()) {
            SetCapture(hwnd);
            g_ownsCapture = GetCapture() == hwnd;
        }
        g_uiMouseButtons |= mask;
    } else {
        g_uiMouseButtons &= ~mask;
        if (!g_uiMouseButtons)
            EndUiCapture();
    }
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)));
    io.AddMouseButtonEvent(button, down);
    return true;
}

void RememberPreviewCursor() {
    RECT client{};
    g_restorePreviewCursor = GetCursorPos(&g_previewCursor) && ScreenToClient(g_hwnd, &g_previewCursor)
        && GetClientRect(g_hwnd, &client) && PtInRect(&client, g_previewCursor);
}

void RestorePreviewCursor() {
    g_restorePreviewCursor = false;
    RECT client{};
    POINT pt = g_previewCursor;
    if (!GetClientRect(g_hwnd, &client) || client.right <= 0 || client.bottom <= 0)
        return;
    pt.x = (std::min)(pt.x, client.right - 1);
    pt.y = (std::min)(pt.y, client.bottom - 1);
    if (ClientToScreen(g_hwnd, &pt) && HasGameFocus())
        SetCursorPos(pt.x, pt.y);
}

struct FontCandidate {
    const char* registryName;
    const char* fallbackFileName;
};

bool FileExists(const std::string& path) {
    const DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool IsAbsolutePath(const std::string& path) {
    if (path.size() >= 3 && path[1] == ':' && (path[2] == '\\' || path[2] == '/'))
        return true;
    return path.size() >= 2 && path[0] == '\\' && path[1] == '\\';
}

std::string JoinPath(const std::string& dir, const std::string& name) {
    if (dir.empty())
        return name;
    if (dir.back() == '\\' || dir.back() == '/')
        return dir + name;
    return dir + "\\" + name;
}

std::string GetFontsDirectory() {
    char path[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_FONTS, nullptr, SHGFP_TYPE_CURRENT, path)))
        return path;

    char windowsDir[MAX_PATH] = {};
    const UINT length = GetWindowsDirectoryA(windowsDir, MAX_PATH);
    if (length > 0 && length < MAX_PATH)
        return JoinPath(windowsDir, "Fonts");

    return {};
}

std::string GetUserFontsDirectory() {
    char path[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path)))
        return JoinPath(JoinPath(path, "Microsoft"), "Windows\\Fonts");

    char localAppData[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableA("LOCALAPPDATA", localAppData, MAX_PATH);
    if (length > 0 && length < MAX_PATH)
        return JoinPath(JoinPath(localAppData, "Microsoft"), "Windows\\Fonts");

    return {};
}

bool QueryInstalledFontFile(HKEY root, const char* registryName, std::string& fileName) {
    static constexpr const char* kFontsKey = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts";
    static constexpr REGSAM kAccessModes[] = {
        KEY_READ | KEY_WOW64_64KEY,
        KEY_READ,
    };

    for (REGSAM access : kAccessModes) {
        HKEY key = nullptr;
        if (RegOpenKeyExA(root, kFontsKey, 0, access, &key) != ERROR_SUCCESS)
            continue;

        DWORD type = 0;
        char value[1024] = {};
        DWORD valueBytes = sizeof(value);
        const LONG queryResult = RegQueryValueExA(
            key,
            registryName,
            nullptr,
            &type,
            reinterpret_cast<BYTE*>(value),
            &valueBytes);
        RegCloseKey(key);

        if (queryResult != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
            continue;

        value[sizeof(value) - 1] = '\0';
        if (type == REG_EXPAND_SZ) {
            char expanded[1024] = {};
            const DWORD expandedLen = ExpandEnvironmentStringsA(value, expanded, sizeof(expanded));
            if (expandedLen > 0 && expandedLen < sizeof(expanded))
                fileName = expanded;
            else
                fileName = value;
        } else {
            fileName = value;
        }
        return !fileName.empty();
    }

    return false;
}

std::string ResolveFontFilePath(const std::string& fileName, const std::string& preferredDir, const std::string& fallbackDir) {
    if (fileName.empty())
        return {};
    if (IsAbsolutePath(fileName))
        return FileExists(fileName) ? fileName : std::string{};

    if (!preferredDir.empty()) {
        const std::string preferredPath = JoinPath(preferredDir, fileName);
        if (FileExists(preferredPath))
            return preferredPath;
    }
    if (!fallbackDir.empty()) {
        const std::string fallbackPath = JoinPath(fallbackDir, fileName);
        if (FileExists(fallbackPath))
            return fallbackPath;
    }

    return {};
}

std::string ResolveInstalledFontPath(const FontCandidate& candidate, const std::string& systemFontsDir, const std::string& userFontsDir) {
    std::string fileName;
    if (QueryInstalledFontFile(HKEY_LOCAL_MACHINE, candidate.registryName, fileName)) {
        const std::string path = ResolveFontFilePath(fileName, systemFontsDir, userFontsDir);
        if (!path.empty())
            return path;
    }
    if (QueryInstalledFontFile(HKEY_CURRENT_USER, candidate.registryName, fileName)) {
        const std::string path = ResolveFontFilePath(fileName, userFontsDir, systemFontsDir);
        if (!path.empty())
            return path;
    }

    if (candidate.fallbackFileName) {
        const std::string path = ResolveFontFilePath(candidate.fallbackFileName, systemFontsDir, userFontsDir);
        if (!path.empty())
            return path;
    }

    return {};
}

float ClampFloat(float value, float minValue, float maxValue, float fallback) {
    if (!std::isfinite(value))
        value = fallback;
    if (value < minValue)
        return minValue;
    if (value > maxValue)
        return maxValue;
    return value;
}

float ClampUiFontSize(float value) {
    return ClampFloat(value, kUiFontMinSize, kUiFontMaxSize, kUiFontDefaultSize);
}

float ComputeAutoUiScale(const ImVec2& displaySize) {
    if (displaySize.x <= 0.0f || displaySize.y <= 0.0f)
        return 1.0f;

    const float widthScale = displaySize.x / kUiReferenceWidth;
    const float heightScale = displaySize.y / kUiReferenceHeight;
    const float baseScale = std::min(widthScale, heightScale);
    float autoScale = 1.0f;
    if (baseScale >= 1.0f)
        autoScale = 1.0f + (baseScale - 1.0f) * 0.45f;
    else
        autoScale = baseScale;
    return ClampFloat(autoScale, kUiAutoScaleMin, kUiAutoScaleMax, 1.0f);
}

float ComputeUiLayoutScale(const ImVec2& displaySize) {
    const float autoScale = g_uiAutoScale ? ComputeAutoUiScale(displaySize) : 1.0f;
    const float manualScale = ClampFloat(g_uiScale, kUiManualScaleMin, kUiManualScaleMax, 1.0f);
    g_currentUiAutoScale = autoScale;
    g_currentUiScale = ClampFloat(autoScale * manualScale, kUiLayoutScaleMin, kUiLayoutScaleMax, 1.0f);
    return g_currentUiScale;
}

void LoadUiFont(ImGuiIO& io) {
    static constexpr FontCandidate kFontCandidates[] = {
        { "Arial (TrueType)", "arial.ttf" },
        { "Segoe UI (TrueType)", "segoeui.ttf" },
        { "Tahoma (TrueType)", "tahoma.ttf" },
        { "Calibri (TrueType)", "calibri.ttf" },
    };
    const std::string systemFontsDir = GetFontsDirectory();
    const std::string userFontsDir = GetUserFontsDirectory();
    const ImWchar* ranges = io.Fonts->GetGlyphRangesCyrillic();
    const float fontSize = ClampUiFontSize(g_uiFontSize);
    for (const FontCandidate& candidate : kFontCandidates) {
        const std::string path = ResolveInstalledFontPath(candidate, systemFontsDir, userFontsDir);
        if (path.empty())
            continue;
        if (ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), fontSize, nullptr, ranges)) {
            io.FontDefault = font;
            OrcLogInfo("overlay: loaded UI font %s from %s", candidate.registryName, path.c_str());
            return;
        }
    }

    ImFontConfig cfg{};
    cfg.SizePixels = fontSize;
    io.FontDefault = io.Fonts->AddFontDefault(&cfg);
    OrcLogError("overlay: failed to load Cyrillic UI font, using ImGui default");
}

void ApplyOrcOutfitStyle(const ImVec2& displaySize) {
    const int displayW = static_cast<int>(displaySize.x + 0.5f);
    const int displayH = static_cast<int>(displaySize.y + 0.5f);
    const bool autoScale = g_uiAutoScale;
    const float manualScale = ClampFloat(g_uiScale, kUiManualScaleMin, kUiManualScaleMax, 1.0f);
    const float fontSize = ClampUiFontSize(g_uiFontSize);
    if (g_styleApplied &&
        g_styleDisplayW == displayW &&
        g_styleDisplayH == displayH &&
        g_styleAutoScale == autoScale &&
        std::fabs(g_styleManualScale - manualScale) <= 0.001f &&
        std::fabs(g_styleFontSize - fontSize) <= 0.001f) {
        return;
    }

    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    ImGui::StyleColorsDark();
    const float layoutScale = ComputeUiLayoutScale(displaySize);

    st.Alpha = 1.0f;
    st.DisabledAlpha = 0.52f;
    st.FontSizeBase = ClampUiFontSize(g_uiFontSize);
    st.FontScaleMain = 1.0f;
    st.FontScaleDpi = 1.0f;
    st.WindowPadding = ImVec2(5.0f, 5.0f);
    st.WindowRounding = 6.0f;
    st.WindowBorderSize = 2.0f;
    st.WindowBorderHoverPadding = 3.0f;
    st.WindowMinSize = ImVec2(1.0f, 1.0f);
    st.WindowTitleAlign = ImVec2(0.5f, 0.5f);
    st.WindowMenuButtonPosition = ImGuiDir_Left;
    st.ChildRounding = 6.0f;
    st.ChildBorderSize = 1.0f;
    st.PopupRounding = 5.0f;
    st.PopupBorderSize = 2.0f;
    st.FramePadding = ImVec2(5.0f, 3.0f);
    st.FrameRounding = 4.0f;
    st.FrameBorderSize = 2.0f;
    st.ItemSpacing = ImVec2(5.0f, 4.0f);
    st.ItemInnerSpacing = ImVec2(3.0f, 3.0f);
    st.CellPadding = ImVec2(4.0f, 3.0f);
    st.TouchExtraPadding = ImVec2(0.0f, 0.0f);
    st.IndentSpacing = 8.0f;
    st.ColumnsMinSpacing = 5.0f;
    st.ScrollbarSize = 10.0f;
    st.ScrollbarRounding = 4.0f;
    st.ScrollbarPadding = 2.0f;
    st.GrabMinSize = 12.0f;
    st.GrabRounding = 4.0f;
    st.LogSliderDeadzone = 4.0f;
    st.ImageRounding = 4.0f;
    st.ImageBorderSize = 1.0f;
    st.TabRounding = 4.0f;
    st.TabBorderSize = 1.5f;
    st.TabBarBorderSize = 1.0f;
    st.TabBarOverlineSize = 1.0f;
    st.TreeLinesSize = 1.0f;
    st.TreeLinesRounding = 4.0f;
    st.DragDropTargetRounding = 4.0f;
    st.DragDropTargetBorderSize = 1.0f;
    st.DragDropTargetPadding = 2.0f;
    st.ColorMarkerSize = 7.0f;
    st.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    st.SelectableTextAlign = ImVec2(0.5f, 0.5f);
    st.SeparatorSize = 1.0f;
    st.SeparatorTextBorderSize = 3.0f;
    st.SeparatorTextAlign = ImVec2(0.0f, 0.5f);
    st.SeparatorTextPadding = ImVec2(8.0f, st.FramePadding.y);
    st.ScaleAllSizes(layoutScale);
    // ImGui truncates this field to zero for layouts smaller than 100%.
    st.MouseCursorScale = std::max(1.0f, layoutScale);
    st.WindowBorderSize = std::max(1.0f, st.WindowBorderSize);
    st.PopupBorderSize = std::max(1.0f, st.PopupBorderSize);
    st.FrameBorderSize = std::max(1.0f, st.FrameBorderSize);
    st.ChildBorderSize = std::max(1.0f, st.ChildBorderSize);

    auto C = [](float r, float g, float b, float a) {
        return ImVec4(r, g, b, a);
    };
    ImVec4* colors = st.Colors;
    const ImVec4 accent = C(0.47f, 0.60f, 0.80f, 1.00f);
    const ImVec4 accentLight = C(0.62f, 0.72f, 0.92f, 1.00f);

    colors[ImGuiCol_Text] = C(0.90f, 0.92f, 0.97f, 1.00f);
    colors[ImGuiCol_TextDisabled] = C(0.36f, 0.39f, 0.46f, 1.00f);
    colors[ImGuiCol_WindowBg] = C(0.10f, 0.12f, 0.15f, 1.00f);
    colors[ImGuiCol_ChildBg] = C(0.12f, 0.14f, 0.18f, 0.98f);
    colors[ImGuiCol_PopupBg] = C(0.14f, 0.16f, 0.20f, 0.97f);
    colors[ImGuiCol_Border] = C(0.34f, 0.39f, 0.48f, 0.82f);
    colors[ImGuiCol_BorderShadow] = C(0.00f, 0.00f, 0.00f, 0.30f);
    colors[ImGuiCol_FrameBg] = C(0.19f, 0.20f, 0.24f, 1.00f);
    colors[ImGuiCol_FrameBgHovered] = C(0.23f, 0.28f, 0.38f, 1.00f);
    colors[ImGuiCol_FrameBgActive] = C(0.27f, 0.36f, 0.51f, 1.00f);
    colors[ImGuiCol_TitleBg] = C(0.13f, 0.16f, 0.21f, 1.00f);
    colors[ImGuiCol_TitleBgActive] = C(0.19f, 0.22f, 0.28f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed] = C(0.13f, 0.16f, 0.21f, 0.75f);
    colors[ImGuiCol_MenuBarBg] = C(0.13f, 0.15f, 0.19f, 1.00f);
    colors[ImGuiCol_ScrollbarBg] = C(0.17f, 0.19f, 0.23f, 0.90f);
    colors[ImGuiCol_ScrollbarGrab] = C(0.26f, 0.29f, 0.38f, 0.75f);
    colors[ImGuiCol_ScrollbarGrabHovered] = C(0.34f, 0.39f, 0.48f, 0.90f);
    colors[ImGuiCol_ScrollbarGrabActive] = accent;
    colors[ImGuiCol_CheckMark] = accentLight;
    colors[ImGuiCol_SliderGrab] = accent;
    colors[ImGuiCol_SliderGrabActive] = accentLight;
    colors[ImGuiCol_Button] = C(0.20f, 0.22f, 0.26f, 1.00f);
    colors[ImGuiCol_ButtonHovered] = C(0.34f, 0.39f, 0.48f, 1.00f);
    colors[ImGuiCol_ButtonActive] = accent;
    colors[ImGuiCol_Header] = C(0.22f, 0.26f, 0.34f, 0.78f);
    colors[ImGuiCol_HeaderHovered] = C(0.34f, 0.41f, 0.58f, 0.90f);
    colors[ImGuiCol_HeaderActive] = C(0.47f, 0.60f, 0.80f, 0.96f);
    colors[ImGuiCol_Separator] = C(0.27f, 0.33f, 0.44f, 1.00f);
    colors[ImGuiCol_SeparatorHovered] = accent;
    colors[ImGuiCol_SeparatorActive] = accentLight;
    colors[ImGuiCol_ResizeGrip] = C(0.47f, 0.60f, 0.80f, 0.25f);
    colors[ImGuiCol_ResizeGripHovered] = C(0.47f, 0.60f, 0.80f, 0.67f);
    colors[ImGuiCol_ResizeGripActive] = C(0.62f, 0.72f, 0.92f, 0.95f);
    colors[ImGuiCol_InputTextCursor] = accentLight;
    colors[ImGuiCol_Tab] = C(0.15f, 0.17f, 0.21f, 1.00f);
    colors[ImGuiCol_TabHovered] = C(0.34f, 0.39f, 0.48f, 0.90f);
    colors[ImGuiCol_TabSelected] = accent;
    colors[ImGuiCol_TabSelectedOverline] = accentLight;
    colors[ImGuiCol_TabDimmed] = C(0.13f, 0.14f, 0.17f, 1.00f);
    colors[ImGuiCol_TabDimmedSelected] = C(0.16f, 0.20f, 0.29f, 1.00f);
    colors[ImGuiCol_TabDimmedSelectedOverline] = C(0.47f, 0.60f, 0.80f, 0.70f);
    colors[ImGuiCol_PlotLines] = accent;
    colors[ImGuiCol_PlotLinesHovered] = accentLight;
    colors[ImGuiCol_PlotHistogram] = accent;
    colors[ImGuiCol_PlotHistogramHovered] = accentLight;
    colors[ImGuiCol_TableHeaderBg] = C(0.14f, 0.17f, 0.22f, 1.00f);
    colors[ImGuiCol_TableBorderStrong] = C(0.24f, 0.29f, 0.38f, 1.00f);
    colors[ImGuiCol_TableBorderLight] = C(0.17f, 0.20f, 0.25f, 1.00f);
    colors[ImGuiCol_TableRowBg] = C(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_TableRowBgAlt] = C(1.00f, 1.00f, 1.00f, 0.035f);
    colors[ImGuiCol_TextLink] = accent;
    colors[ImGuiCol_TextSelectedBg] = C(0.47f, 0.60f, 0.80f, 0.35f);
    colors[ImGuiCol_TreeLines] = C(0.27f, 0.33f, 0.44f, 0.72f);
    colors[ImGuiCol_DragDropTarget] = accent;
    colors[ImGuiCol_DragDropTargetBg] = C(0.47f, 0.60f, 0.80f, 0.16f);
    colors[ImGuiCol_UnsavedMarker] = accentLight;
    colors[ImGuiCol_NavCursor] = accent;
    colors[ImGuiCol_NavWindowingHighlight] = C(0.47f, 0.60f, 0.80f, 0.70f);
    colors[ImGuiCol_NavWindowingDimBg] = C(0.15f, 0.18f, 0.22f, 0.20f);
    colors[ImGuiCol_ModalWindowDimBg] = C(0.15f, 0.18f, 0.22f, 0.70f);

    g_styleApplied = true;
    g_styleDisplayW = displayW;
    g_styleDisplayH = displayH;
    g_styleAutoScale = autoScale;
    g_styleManualScale = manualScale;
    g_styleFontSize = fontSize;
}

bool ReadCursorBytes(std::uintptr_t address, OrcCursorPatches::Bytes& bytes, std::size_t size) {
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data(), size, &read)
        && read == size;
}

std::size_t ReplaceCursorBytes(std::uintptr_t address, const OrcCursorPatches::Bytes& expected,
    const OrcCursorPatches::Bytes& replacement, std::size_t size) {
    void* target = reinterpret_cast<void*>(address);
    DWORD protection = 0;
    if (!VirtualProtect(target, size, PAGE_EXECUTE_READWRITE, &protection))
        return 0;

    SIZE_T written = 0;
    OrcCursorPatches::Bytes current{};
    if (ReadCursorBytes(address, current, size) && current == expected) {
        WriteProcessMemory(GetCurrentProcess(), target, replacement.data(), size, &written);
        if (written)
            FlushInstructionCache(GetCurrentProcess(), target, written);
    }
    DWORD unused = 0;
    if (!VirtualProtect(target, size, protection, &unused))
        OrcLogError("overlay: cursor patch protection restore failed at %p", target);
    return written;
}

bool IsRedirectedMouseCall(std::uintptr_t address, const OrcCursorPatches::Bytes& bytes) {
    if (bytes[0] != 0xE8)
        return false;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, bytes.data() + 1, sizeof(displacement));
    const auto target = reinterpret_cast<const void*>(address + bytes.size() + displacement);
    MEMORY_BASIC_INFORMATION memory{};
    if (!VirtualQuery(target, &memory, sizeof(memory)) || memory.State != MEM_COMMIT)
        return false;
    constexpr DWORD executable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (memory.Protect & executable) && !(memory.Protect & PAGE_GUARD);
}

bool RestoreSpCursorPatches() {
    if (!g_spPatches.HasWrites())
        return false;
    const auto now = GetTickCount64();
    if (now < g_nextPatchReleaseMs)
        return false;
    const auto result = g_spPatches.Release(ReadCursorBytes, ReplaceCursorBytes);
    if (result.changedByOther)
        OrcLogInfo("overlay: SP cursor release preserved bytes changed by another writer");
    if (!result.pending)
        OrcLogInfo("overlay: SP cursor patches released");
    else if (!g_nextPatchReleaseMs)
        OrcLogError("overlay: SP cursor rollback incomplete; retrying remaining owned writes");
    g_nextPatchReleaseMs = result.pending ? now + 250 : 0;
    return !result.pending && !result.changedByOther;
}

void ResetPadMouseState(bool drainMovement) {
    // UpdatePads also shifts keyboard history and updates both players. Only
    // drain the SP mouse once after restoring its reader, outside the UI lock.
    if (drainMovement) {
        __try {
            if (CPad* pad = CPad::GetPad(0))
                pad->UpdateMouse();
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            OrcLogError("overlay: mouse drain failed ex=0x%08X", GetExceptionCode());
        }
    }
    CPad::PCTempMouseControllerState = {};
    CPad::NewMouseControllerState = {};
    CPad::OldMouseControllerState = {};
}

void SetPlayerControlsBlocked(bool blocked) {
    if (!blocked && !g_ownsControlBit)
        return;
    CPad* pad = CPad::GetPad(0);
    if (!pad)
        return;
    if (blocked) {
        if (!(pad->DisablePlayerControls & kOverlayControlBlock)) {
            pad->DisablePlayerControls |= kOverlayControlBlock;
            g_ownsControlBit = true;
        }
        return;
    }
    // GTA saves the whole word on entering the front end and restores it
    // verbatim on exit. The live pad alone no longer contains our bit.
    pad->DisablePlayerControls &= static_cast<unsigned short>(~kOverlayControlBlock);
    if (FrontEndMenuManager.m_bMenuActive && FrontEndMenuManager.m_nPlayerNumber == 0)
        FrontEndMenuManager.m_nSavedPlayerControlsDisabledFlag &= ~kOverlayControlBlock;
    g_ownsControlBit = false;
}

bool SyncSpCursor(bool wantLock) {
    if (wantLock && g_gameLocked)
        return true;
    if (RestoreSpCursorPatches() && g_gameLocked)
        ResetPadMouseState(!FrontEndMenuManager.m_bMenuActive && HasGameFocus());
    if (!wantLock) {
        g_nextPatchAttemptMs = 0;
        return false;
    }
    if (g_spPatches.HasWrites() || GetTickCount64() < g_nextPatchAttemptMs)
        return false;

    const auto result = g_spPatches.Acquire(ReadCursorBytes, ReplaceCursorBytes, IsRedirectedMouseCall);
    if (result == OrcCursorPatches::AcquireResult::Acquired) {
        g_nextPatchAttemptMs = 0;
        ResetPadMouseState(false);
        OrcLogInfo("overlay: SP cursor patches acquired");
        return true;
    }
    if (!g_nextPatchAttemptMs) {
        if (result == OrcCursorPatches::AcquireResult::Unavailable)
            OrcLogInfo("overlay: waiting for SP input code to become available");
        else
            OrcLogError("overlay: SP cursor patch write failed, rolling back");
    }
    RestoreSpCursorPatches();
    g_nextPatchAttemptMs = GetTickCount64() + 250;
    return false;
}

void UpdateCursorState(bool suspend = false, bool preview = false) {
    const bool focused = !suspend && !FrontEndMenuManager.m_bMenuActive && HasGameFocus();
    const bool external = IsExternalMenuOpen();
    const bool samp = samp_bridge::IsSampBuildKnown();
    const bool browser = samp && focused && BrowserOwnsInput();
    const bool panel = samp && MenuFlagSet(g_nativePanelFlag);
    const bool rmb = preview || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    const bool available = focused && g_menuOpen && !external && !browser && !panel;

    if (!available)
        g_restorePreviewCursor = false;
    else if (rmb && g_uiHasInput)
        RememberPreviewCursor();

    // F12 may borrow our existing lock even after our own window closes.
    // CEF has its own lock. Never start or refresh a native mode underneath it.
    if (!external)
        g_keepLockForExternalMenu = false;
    else if (g_gameLocked)
        g_keepLockForExternalMenu = true;

    const bool wantInput = available && !rmb;
    const bool wantLock = wantInput || (focused && g_keepLockForExternalMenu)
        || (browser && g_menuOpen && g_gameLocked);
    bool locked = false;
    if (samp) {
        RestoreSpCursorPatches();
        if (wantLock || g_gameLocked) {
            using Request = samp_bridge::CursorRequest;
            auto request = wantLock ? Request::Acquire : Request::Release;
            if (panel)
                request = Request::YieldToPanel;
            else if (browser && wantLock)
                request = Request::KeepExisting;
            locked = samp_bridge::SyncSampOverlayCursor(request);
        }
    } else {
        locked = SyncSpCursor(wantLock);
    }

    const bool input = wantInput && locked;
    if (g_uiHasInput && !input)
        ClearUiInput();
    if (g_restorePreviewCursor && !rmb) {
        if (input)
            RestorePreviewCursor();
        else
            g_restorePreviewCursor = false;
    }
    if (g_uiHasInput != input || g_gameLocked != locked) {
        OrcLogInfo("overlay: cursor menu=%d focus=%d pause=%d rmb=%d external=%d browser=%d panel=%d samp=%d input=%d lock=%d",
            g_menuOpen, focused, FrontEndMenuManager.m_bMenuActive, rmb, external, browser, panel, samp, input, locked);
    }
    SetPlayerControlsBlocked(locked);
    g_uiHasInput = input;
    g_gameLocked = locked;
}

bool TryGetModuleForAddress(const void* address, HMODULE* outModule, wchar_t* outPath, DWORD outPathCapacity) {
    if (outModule)
        *outModule = nullptr;
    if (outPath && outPathCapacity > 0)
        outPath[0] = L'\0';
    if (!address)
        return false;

    HMODULE module = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address),
            &module)) {
        return false;
    }

    if (outModule)
        *outModule = module;
    if (outPath && outPathCapacity > 0) {
        GetModuleFileNameW(module, outPath, outPathCapacity);
        outPath[outPathCapacity - 1] = L'\0';
    }
    return true;
}

const wchar_t* BaseNameFromPath(const wchar_t* path) {
    if (!path)
        return L"";
    const wchar_t* base = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/')
            base = p + 1;
    }
    return base;
}

bool IsAddressInModuleNamed(const void* address, const wchar_t* expectedBaseName, wchar_t* outPath, DWORD outPathCapacity) {
    HMODULE module = nullptr;
    if (!TryGetModuleForAddress(address, &module, outPath, outPathCapacity))
        return false;
    return lstrcmpiW(BaseNameFromPath(outPath), expectedBaseName) == 0;
}

void TraceModuleForAddress(const char* label, const void* address) {
    HMODULE module = nullptr;
    wchar_t path[MAX_PATH] = {};
    if (TryGetModuleForAddress(address, &module, path, MAX_PATH)) {
        const auto rva = reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(module);
        OrcLogInfo("overlay: d3d target %s=%p module=%ls rva=0x%X", label, address, path, static_cast<unsigned>(rva));
        return;
    }
    OrcLogInfo("overlay: d3d target %s=%p module=<unknown>", label, address);
}

void TraceD3DDeviceSlots(const char* source, IDirect3DDevice9* device) {
    OrcLogInfo("overlay: D3D %s device=%p", source, device);
    if (!device)
        return;
    __try {
        void** table = *reinterpret_cast<void***>(device);
        TraceModuleForAddress("Reset", table[16]);
        TraceModuleForAddress("Present", table[17]);
        TraceModuleForAddress("EndScene", table[42]);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("overlay: D3D %s device vtable read failed ex=0x%08X", source, GetExceptionCode());
    }
}

void TraceD3DDevices(const char* event, IDirect3DDevice9* detourDevice = nullptr, bool reset = false) {
    if (g_orcLogLevel != OrcLogLevel::Info)
        return;
    auto* rwDevice = static_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!reset && rwDevice == g_lastRwDevice && (!detourDevice || detourDevice == g_lastDetourDevice))
        return;
    g_lastRwDevice = rwDevice;
    if (detourDevice)
        g_lastDetourDevice = detourDevice;
    OrcLogInfo("overlay: D3D %s rw=%p detour=%p imgui=%p", event, rwDevice, g_lastDetourDevice, g_imguiDevice);
    TraceD3DDeviceSlots("RenderWare", rwDevice);
    if (detourDevice && detourDevice != rwDevice)
        TraceD3DDeviceSlots("detour", detourDevice);
}

bool IsProcessWindow(HWND hwnd) {
    DWORD pid = 0;
    return hwnd && IsWindow(hwnd) && GetWindowThreadProcessId(hwnd, &pid)
        && pid == GetCurrentProcessId();
}

HWND ReadGtaWindowHandle() {
    HWND hwnd = nullptr;
    SIZE_T bytesRead = 0;
    if (!ReadProcessMemory(
            GetCurrentProcess(),
            reinterpret_cast<LPCVOID>(kGtaWindowHandleAddress),
            &hwnd,
            sizeof(hwnd),
            &bytesRead) || bytesRead != sizeof(hwnd)) {
        return nullptr;
    }
    return IsProcessWindow(hwnd) ? hwnd : nullptr;
}

HWND ResolveGameWindow(IDirect3DDevice9* device) {
    if (IsProcessWindow(g_hwnd))
        return g_hwnd;

    if (RsGlobal.ps && IsProcessWindow(RsGlobal.ps->window))
        return RsGlobal.ps->window;

    if (HWND gtaWindow = ReadGtaWindowHandle())
        return gtaWindow;

    if (device) {
        D3DDEVICE_CREATION_PARAMETERS params = {};
        if (SUCCEEDED(device->GetCreationParameters(&params)) && IsProcessWindow(params.hFocusWindow))
            return params.hFocusWindow;
    }

    HWND foreground = GetForegroundWindow();
    if (IsProcessWindow(foreground))
        return foreground;

    return nullptr;
}

void DestroyDummyWindow(HWND window, bool registeredWindowClass) {
    if (window)
        DestroyWindow(window);
    if (registeredWindowClass)
        UnregisterClassA(kDummyWindowClassName, GetModuleHandleA(nullptr));
}

bool CreateDummyDevice(IDirect3DDevice9** outDevice, HWND* outWindow, bool* outRegisteredWindowClass) {
    if (!outDevice || !outWindow || !outRegisteredWindowClass)
        return false;

    *outDevice = nullptr;
    *outWindow = nullptr;
    *outRegisteredWindowClass = false;

    WNDCLASSEXA wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = kDummyWindowClassName;

    SetLastError(0);
    const ATOM atom = RegisterClassExA(&wc);
    const DWORD registerError = GetLastError();
    if (!atom && registerError != ERROR_CLASS_ALREADY_EXISTS) {
        OrcLogError("overlay: RegisterClassExA failed gle=%lu", registerError);
        return false;
    }
    *outRegisteredWindowClass = atom != 0;

    HWND window = CreateWindowExA(
        0,
        kDummyWindowClassName,
        kDummyWindowClassName,
        WS_OVERLAPPEDWINDOW,
        0,
        0,
        100,
        100,
        nullptr,
        nullptr,
        wc.hInstance,
        nullptr);
    if (!window) {
        OrcLogError("overlay: CreateWindowExA failed gle=%lu", GetLastError());
        DestroyDummyWindow(nullptr, *outRegisteredWindowClass);
        *outRegisteredWindowClass = false;
        return false;
    }

    IDirect3D9* d3d9 = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d9) {
        OrcLogError("overlay: Direct3DCreate9 failed");
        DestroyDummyWindow(window, *outRegisteredWindowClass);
        *outRegisteredWindowClass = false;
        return false;
    }

    D3DPRESENT_PARAMETERS params = {};
    params.Windowed = TRUE;
    params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    params.hDeviceWindow = window;
    params.BackBufferFormat = D3DFMT_UNKNOWN;

    struct Attempt {
        D3DDEVTYPE type;
        DWORD flags;
        const char* label;
    };
    static const Attempt attempts[] = {
        { D3DDEVTYPE_NULLREF, D3DCREATE_SOFTWARE_VERTEXPROCESSING, "nullref" },
        { D3DDEVTYPE_HAL, D3DCREATE_SOFTWARE_VERTEXPROCESSING, "hal" },
    };

    HRESULT hr = D3DERR_INVALIDCALL;
    const char* selected = nullptr;
    for (const Attempt& attempt : attempts) {
        hr = d3d9->CreateDevice(
            D3DADAPTER_DEFAULT,
            attempt.type,
            window,
            attempt.flags,
            &params,
            outDevice);
        if (SUCCEEDED(hr) && *outDevice) {
            selected = attempt.label;
            break;
        }
        if (*outDevice) {
            (*outDevice)->Release();
            *outDevice = nullptr;
        }
    }

    d3d9->Release();

    if (FAILED(hr) || !*outDevice) {
        OrcLogError("overlay: dummy IDirect3D9::CreateDevice failed hr=0x%08lX", static_cast<unsigned long>(hr));
        DestroyDummyWindow(window, *outRegisteredWindowClass);
        *outRegisteredWindowClass = false;
        return false;
    }

    OrcLogInfo("overlay: dummy D3D9 device created via %s", selected ? selected : "<unknown>");
    *outWindow = window;
    return true;
}

template <typename Fn>
bool CreateAndEnableHook(void* target, void* detour, Fn* original, const char* label) {
    if (!target || !detour || !original)
        return false;

    MH_STATUS st = MH_CreateHook(target, detour, reinterpret_cast<void**>(original));
    if (st != MH_OK) {
        OrcLogError("overlay: MH_CreateHook %s -> %s", label, MH_StatusToString(st));
        *original = nullptr;
        return false;
    }

    st = MH_EnableHook(target);
    if (st != MH_OK && st != MH_ERROR_ENABLED) {
        OrcLogError("overlay: MH_EnableHook %s -> %s", label, MH_StatusToString(st));
        MH_RemoveHook(target);
        *original = nullptr;
        return false;
    }

    return true;
}

bool InstallGraphicsHooks() {
    if (g_hooksInstalled.load())
        return true;
    if (g_shutdownRequested.load())
        return false;

    MH_STATUS mh = MH_Initialize();
    if (mh != MH_OK && mh != MH_ERROR_ALREADY_INITIALIZED) {
        OrcLogError("overlay: MH_Initialize -> %s", MH_StatusToString(mh));
        return false;
    }

    IDirect3DDevice9* dummyDevice = nullptr;
    HWND dummyWindow = nullptr;
    bool dummyClassRegistered = false;
    if (!CreateDummyDevice(&dummyDevice, &dummyWindow, &dummyClassRegistered))
        return false;

    auto cleanupDummy = [&]() {
        if (dummyDevice) {
            dummyDevice->Release();
            dummyDevice = nullptr;
        }
        DestroyDummyWindow(dummyWindow, dummyClassRegistered);
        dummyWindow = nullptr;
        dummyClassRegistered = false;
    };

    if (g_shutdownRequested.load()) {
        cleanupDummy();
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(dummyDevice);
    if (!vtable) {
        OrcLogError("overlay: dummy D3D9 vtable is null");
        cleanupDummy();
        return false;
    }

    g_resetTarget = vtable[16];
    g_presentTarget = vtable[17];
    g_endSceneTarget = vtable[42];
    OrcLogInfo(
        "overlay: D3D9 vtable Reset=%p Present=%p EndScene=%p",
        g_resetTarget,
        g_presentTarget,
        g_endSceneTarget);
    TraceModuleForAddress("Reset", g_resetTarget);
    TraceModuleForAddress("Present", g_presentTarget);
    TraceModuleForAddress("EndScene", g_endSceneTarget);

    bool anyRenderHook = false;
    if (CreateAndEnableHook(g_endSceneTarget, reinterpret_cast<void*>(&EndSceneDetour), &g_originalEndScene, "EndScene")) {
        anyRenderHook = true;
    } else {
        g_endSceneTarget = nullptr;
    }

    if (CreateAndEnableHook(g_presentTarget, reinterpret_cast<void*>(&PresentDetour), &g_originalPresent, "Present")) {
        anyRenderHook = true;
    } else {
        g_presentTarget = nullptr;
    }

    // A Reset-only detour is not a usable overlay. Never leave one behind when
    // both render hooks fail: the next attempt would lose its trampoline.
    if (!anyRenderHook) {
        g_resetTarget = nullptr;
        g_originalReset = nullptr;
        cleanupDummy();
        OrcLogError("overlay: no D3D9 render hook installed");
        return false;
    }

    wchar_t resetModulePath[MAX_PATH] = {};
    const bool skipResetHook = IsAddressInModuleNamed(g_resetTarget, L"apphelp.dll", resetModulePath, MAX_PATH);
    if (skipResetHook) {
        OrcLogError(
            "overlay: Reset hook skipped because target is apphelp.dll (%ls); Present/EndScene remain active",
            resetModulePath);
        g_resetTarget = nullptr;
        g_originalReset = nullptr;
    } else if (!CreateAndEnableHook(g_resetTarget, reinterpret_cast<void*>(&ResetDetour), &g_originalReset, "Reset")) {
        OrcLogError("overlay: Reset hook unavailable; Present/EndScene remain active");
        g_resetTarget = nullptr;
        g_originalReset = nullptr;
    }

    cleanupDummy();

    g_hooksInstalled.store(true);
    OrcLogInfo(
        "overlay: D3D9 hooks installed Present=%d EndScene=%d Reset=%d",
        g_originalPresent ? 1 : 0,
        g_originalEndScene ? 1 : 0,
        g_originalReset ? 1 : 0);
    return true;
}

DWORD WINAPI InitializeThread(LPVOID) {
    OrcLogInfo("overlay: D3D hook thread started after game startup");
    for (int attempt = 1; attempt <= 30 && !g_shutdownRequested.load(); ++attempt) {
        if (InstallGraphicsHooks()) {
            OrcLogInfo("overlay: D3D hook thread finished");
            return 0;
        }
        if (attempt == 1 || attempt % 5 == 0)
            OrcLogError("overlay: D3D hook attempt %d failed, retrying", attempt);
        Sleep(1000);
    }
    OrcLogError("overlay: D3D hooks were not installed");
    return 0;
}

bool EnsureWndProcHookInstalled() {
    if (g_origProc || !g_hwnd)
        return g_origProc != nullptr;

    SetLastError(0);
    const LONG_PTR previous = SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WndProc));
    if (previous == 0 && GetLastError() != 0) {
        OrcLogError("overlay: SetWindowLongPtrA failed gle=%lu", GetLastError());
        return false;
    }

    g_origProc = reinterpret_cast<WNDPROC>(previous);
    OrcLogInfo("overlay: WndProc hook installed hwnd=%p", g_hwnd);
    return true;
}

void RestoreWndProc() {
    if (!g_hwnd || !g_origProc)
        return;

    if (GetWindowLongPtrA(g_hwnd, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(&WndProc)) {
        SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origProc));
        g_origProc = nullptr;
    }
}

bool IsPrimaryRenderTarget(IDirect3DDevice9* device) {
    if (!device)
        return false;

    IDirect3DSurface9* current = nullptr;
    IDirect3DSurface9* backBuffer = nullptr;
    IUnknown* currentIdentity = nullptr;
    IUnknown* backBufferIdentity = nullptr;
    const HRESULT currentHr = device->GetRenderTarget(0, &current);
    const HRESULT backHr = device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer);
    bool primary = false;
    if (SUCCEEDED(currentHr) && SUCCEEDED(backHr) && current && backBuffer) {
        if (SUCCEEDED(current->QueryInterface(__uuidof(IUnknown), reinterpret_cast<void**>(&currentIdentity)))
            && SUCCEEDED(backBuffer->QueryInterface(__uuidof(IUnknown), reinterpret_cast<void**>(&backBufferIdentity)))) {
            primary = currentIdentity == backBufferIdentity;
        }
    }
    if (currentIdentity)
        currentIdentity->Release();
    if (backBufferIdentity)
        backBufferIdentity->Release();
    if (current)
        current->Release();
    if (backBuffer)
        backBuffer->Release();
    return primary;
}

bool InitializeImGuiIfNeeded(IDirect3DDevice9* device) {
    if (g_imguiInited)
        return device == g_imguiDevice;
    if (!device)
        return false;

    g_hwnd = ResolveGameWindow(device);
    if (!g_hwnd) {
        static DWORD s_lastLog = 0;
        const DWORD now = GetTickCount();
        if (now - s_lastLog >= 1000) {
            s_lastLog = now;
            OrcLogInfo("overlay: waiting for game window");
        }
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigNavCaptureKeyboard = false;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange | ImGuiConfigFlags_NavEnableKeyboard;
    io.MouseDrawCursor = false;

    ImGui::GetStyle().FontSizeBase = ClampUiFontSize(g_uiFontSize);
    LoadUiFont(io);

    ApplyOrcOutfitStyle(io.DisplaySize);

    if (!ImGui_ImplWin32_Init(g_hwnd)) {
        OrcLogError("overlay: ImGui_ImplWin32_Init failed");
        ImGui::DestroyContext();
        return false;
    }
    if (!ImGui_ImplDX9_Init(device)) {
        OrcLogError("overlay: ImGui_ImplDX9_Init failed");
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        return false;
    }
    if (!EnsureWndProcHookInstalled()) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        return false;
    }

    BindExternalMenuFlags();
    BindBrowserInput();
    g_imguiDevice = device;
    g_imguiInited = true;
    OrcLogInfo("overlay: ImGui initialized hwnd=%p", g_hwnd);
    return true;
}

void RenderImGuiFrame(IDirect3DDevice9* device) {
    if (!InitializeImGuiIfNeeded(device))
        return;

    // Idle skips drawingEvent while the GTA front end is visible.
    if (FrontEndMenuManager.m_bMenuActive) {
        if (g_gameLocked || g_spPatches.HasWrites())
            UpdateCursorState(true);
        return;
    }
    if (!g_menuOpen)
        return;

    if (g_deviceObjectsLost) {
        if (device->TestCooperativeLevel() != D3D_OK || !ImGui_ImplDX9_CreateDeviceObjects())
            return;
        g_deviceObjectsLost = false;
        OrcLogInfo("overlay: ImGui device objects restored");
    }

    const bool wantCursor = g_uiHasInput && !IsExternalMenuOpen();
    ImGuiIO& io = ImGui::GetIO();
    constexpr auto disabled = ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;
    if (wantCursor)
        io.ConfigFlags &= ~disabled;
    else
        io.ConfigFlags |= disabled;
    io.MouseDrawCursor = wantCursor && !samp_bridge::IsSampBuildKnown();

    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    if (!std::isfinite(io.DisplaySize.x) || !std::isfinite(io.DisplaySize.y)
        || io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f)
        return;
    ApplyOrcOutfitStyle(io.DisplaySize);

    IDirect3DStateBlock9* stateBlock = nullptr;
    IDirect3DVertexDeclaration9* vertexDecl = nullptr;
    IDirect3DVertexShader9* vertexShader = nullptr;
    bool stateCaptured = false;
    bool declarationCaptured = false;
    bool shaderCaptured = false;

    // SEH in a custom UI callback must not leak COM references or leave the
    // game's renderer in ImGui state. A null original shader is valid state.
    __try {
        if (SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL, &stateBlock)) && stateBlock)
            stateCaptured = SUCCEEDED(stateBlock->Capture());
        declarationCaptured = SUCCEEDED(device->GetVertexDeclaration(&vertexDecl));
        shaderCaptured = SUCCEEDED(device->GetVertexShader(&vertexShader));

        if (wantCursor) {
            POINT pt = {};
            if (GetCursorPos(&pt) && ScreenToClient(g_hwnd, &pt))
                io.AddMousePosEvent(static_cast<float>(pt.x), static_cast<float>(pt.y));
        }

        ImGui::SetNextFrameWantCaptureMouse(wantCursor);
        ImGui::NewFrame();
        if (g_drawFn)
            g_drawFn();
        ImGui::EndFrame();
        ImGui::Render();
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    }
    __finally {
        if (stateBlock) {
            if (stateCaptured) stateBlock->Apply();
            stateBlock->Release();
        }
        if (shaderCaptured) device->SetVertexShader(vertexShader);
        if (declarationCaptured) device->SetVertexDeclaration(vertexDecl);
        if (vertexShader) vertexShader->Release();
        if (vertexDecl) vertexDecl->Release();
    }
}

void CleanupImGui() {
    if (!g_imguiInited)
        return;

    RestoreWndProc();
    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    g_imguiInited = false;
    g_hwnd = nullptr;
    g_imguiDevice = nullptr;
    g_deviceObjectsLost = false;
    g_styleApplied = false;
}

void ClearUiInput() {
    CancelActivationKeyCapture();
    EndUiCapture();
    if (!g_imguiInited)
        return;
    ImGuiIO& io = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();
    io.WantTextInput = false;
}

void SafeRenderImGuiFrame(IDirect3DDevice9* device) {
    if (g_renderFaulted)
        return;
    __try {
        RenderImGuiFrame(device);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("overlay: RenderImGuiFrame SEH ex=0x%08X; overlay disabled", GetExceptionCode());
        g_renderFaulted = true;
        SetOpen(false);
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    const auto forward = [&]() -> LRESULT {
        if (g_origProc)
            return CallWindowProcA(g_origProc, hwnd, message, wparam, lparam);
        return DefWindowProcA(hwnd, message, wparam, lparam);
    };
    if (g_imguiInited && ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        const bool keyDown = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        const bool keyUp = message == WM_KEYUP || message == WM_SYSKEYUP;
        const UINT scanCode = HIWORD(lparam) & (0xFF | KF_EXTENDED);
        const bool repeat = (HIWORD(lparam) & KF_REPEAT) != 0;
        if (g_pressedToggleVk != 0 && (keyDown || keyUp) && static_cast<int>(wparam) == g_pressedToggleVk) {
            if (keyUp || !repeat)
                g_pressedToggleVk = 0;
            if (keyUp || repeat)
                return forward();
        }
        // TranslateMessage can post characters after the key-up. Keep routing
        // them to the game until a fresh press of that physical key.
        if (scanCode && scanCode == g_pressedToggleScan) {
            if (keyDown && !repeat)
                g_pressedToggleScan = 0;
            else if (message == WM_CHAR || message == WM_SYSCHAR || message == WM_DEADCHAR || message == WM_SYSDEADCHAR)
                return forward();
        }
        if (HandleActivationKeyCapture(message, wparam, lparam))
            return TRUE;

        const bool paused = FrontEndMenuManager.m_bMenuActive;
        if (!paused && !g_activationKeyCapture && g_hotkeyEnabled && !g_renderFaulted && keyDown
            && (HIWORD(lparam) & (KF_REPEAT | KF_ALTDOWN)) == 0 && !IsWindowChromeMsg(message, wparam)
            && static_cast<int>(wparam) == g_toggleVk
            && (!g_uiHasInput || !io.WantTextInput || IsExternalMenuOpen()) && HasGameFocus()
            && !MenuFlagSet(g_nativePanelFlag) && !BrowserOwnsInput() && !samp_bridge::IsSampInputBusy()) {
            const int activationVk = g_toggleVk;
            g_pressedToggleVk = activationVk;
            g_pressedToggleScan = scanCode;
            // Let the game open its own UI before OrcOutFit updates cursor ownership.
            const LRESULT result = forward();
            Toggle();
            OrcLogInfo("overlay: activation key vk=%d menu=%d", activationVk, g_menuOpen);
            return result;
        }

        if (message == WM_KILLFOCUS || (message == WM_ACTIVATEAPP && !wparam)) {
            g_pressedToggleVk = 0;
            g_pressedToggleScan = 0;
            CancelActivationKeyCapture();
            g_captureKeysDown.reset();
            g_captureCharacters.reset();
            if (g_menuOpen || g_gameLocked)
                UpdateCursorState(true);
        }
        if (message == WM_CANCELMODE || (message == WM_CAPTURECHANGED && g_ownsCapture)) {
            if (message == WM_CANCELMODE)
                CancelActivationKeyCapture();
            if (g_uiMouseButtons)
                ClearUiInput();
        }

        if (!IsWindowChromeMsg(message, wparam)) {
            const bool mouse = IsMouseMsg(message);
            const bool key = IsKeyMsg(message);
            if (!mouse && !key) {
                ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam);
            } else if (g_uiHasInput && !paused && !IsExternalMenuOpen() && !MenuFlagSet(g_nativePanelFlag)
                && (message == WM_MOUSEMOVE || (!BrowserOwnsInput() && !samp_bridge::IsSampInputBusy()))) {
                if (mouse) {
                    if (IsRightMouseButtonMsg(message)) {
                        if (message != WM_RBUTTONUP)
                            UpdateCursorState(false, true);
                    } else if (HandleUiMouse(hwnd, message, wparam, lparam)) {
                        return TRUE;
                    }
                } else {
                    const bool tab = wparam == VK_TAB
                        && (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR);
                    const bool chat = message == WM_CHAR && (wparam == 't' || wparam == 'T' || wparam == '`');
                    if (!((tab || chat) && samp_bridge::IsSampBuildKnown() && !io.WantTextInput)) {
                        ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam);
                        if (io.WantCaptureKeyboard)
                            return TRUE;
                    }
                }
            }
        }
    }

    return forward();
}

HRESULT __stdcall EndSceneDetour(IDirect3DDevice9* device) {
    if (!g_shutdownRequested.load() && !g_originalPresent
        && (!g_imguiInited || g_menuOpen || g_gameLocked) && IsPrimaryRenderTarget(device)) {
        TraceD3DDevices("EndScene", device);
        SafeRenderImGuiFrame(device);
    }
    return g_originalEndScene ? g_originalEndScene(device) : D3D_OK;
}

HRESULT __stdcall PresentDetour(
    IDirect3DDevice9* device,
    const RECT* sourceRect,
    const RECT* destRect,
    HWND overrideWindow,
    const RGNDATA* dirtyRegion) {
    if (!g_shutdownRequested.load() && (!g_imguiInited || g_menuOpen || g_gameLocked) && IsPrimaryRenderTarget(device)) {
        TraceD3DDevices("Present", device);
        SafeRenderImGuiFrame(device);
    }
    return g_originalPresent ? g_originalPresent(device, sourceRect, destRect, overrideWindow, dirtyRegion) : D3D_OK;
}

void InvalidateDeviceObjects(IDirect3DDevice9* resetDevice) {
    if (!g_imguiInited || g_deviceObjectsLost)
        return;
    ImGui_ImplDX9_InvalidateDeviceObjects();
    g_deviceObjectsLost = true;
    samp_bridge::RefreshSampOverlayCursorAfterReset();
    TraceD3DDevices("Reset", resetDevice, true);
    OrcLogInfo("overlay: ImGui device objects invalidated");
}

HRESULT __stdcall ResetDetour(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
    if (device == g_imguiDevice)
        InvalidateDeviceObjects(device);
    return g_originalReset ? g_originalReset(device, params) : D3DERR_INVALIDCALL;
}

} // namespace

void Init() {
    if (g_hooksInstalled.load() || g_attachStarted.exchange(true))
        return;

    g_shutdownRequested.store(false);
    OrcLogInfo("overlay: D3D hook install requested after game startup");
    g_initThread = CreateThread(nullptr, 0, &InitializeThread, nullptr, 0, nullptr);
    if (!g_initThread) {
        OrcLogError("overlay: CreateThread failed gle=%lu; installing hooks synchronously", GetLastError());
        InstallGraphicsHooks();
    }
}

void DrawFrame() {
    if (g_hooksInstalled.load())
        TraceD3DDevices("drawing");
    if (g_imguiInited && (g_menuOpen || g_gameLocked || g_keepLockForExternalMenu || g_spPatches.HasWrites()))
        UpdateCursorState();
}

void OnResetBefore() {
    InvalidateDeviceObjects(nullptr);
}

void OnResetAfter() {
    OnResetBefore();
}

void Shutdown() {
    OrcLogInfo("overlay: Shutdown");
    g_shutdownRequested.store(true);

    if (g_initThread) {
        // The installer owns hook targets/trampolines until it exits. Do not
        // clear them while it is still running, even if D3D initialization stalls.
        if (GetCurrentThreadId() == GetThreadId(g_initThread)) {
            OrcLogError("overlay: shutdown requested from installer thread; deferred");
            return;
        }
        DWORD wait = WaitForSingleObject(g_initThread, 5000);
        if (wait == WAIT_TIMEOUT) {
            OrcLogError("overlay: waiting for installer to finish before cleanup");
            wait = WaitForSingleObject(g_initThread, INFINITE);
        }
        if (wait != WAIT_OBJECT_0) {
            OrcLogError("overlay: installer wait failed gle=%lu; skipping unsafe cleanup", GetLastError());
            return;
        }
        CloseHandle(g_initThread);
        g_initThread = nullptr;
    }

    SetOpen(false);
    g_keepLockForExternalMenu = false;
    UpdateCursorState(true);
    g_nextPatchReleaseMs = 0;
    RestoreSpCursorPatches();
    g_pressedToggleVk = 0;
    g_pressedToggleScan = 0;
    g_captureKeysDown.reset();
    g_captureCharacters.reset();
    CleanupImGui();

    if (g_endSceneTarget) {
        MH_DisableHook(g_endSceneTarget);
        MH_RemoveHook(g_endSceneTarget);
    }
    if (g_presentTarget) {
        MH_DisableHook(g_presentTarget);
        MH_RemoveHook(g_presentTarget);
    }
    if (g_resetTarget) {
        MH_DisableHook(g_resetTarget);
        MH_RemoveHook(g_resetTarget);
    }

    g_originalEndScene = nullptr;
    g_originalPresent = nullptr;
    g_originalReset = nullptr;
    g_endSceneTarget = nullptr;
    g_presentTarget = nullptr;
    g_resetTarget = nullptr;
    g_hooksInstalled.store(false);
    g_attachStarted.store(false);
    g_externalMenuFlags.fill(nullptr);
    g_nativePanelFlag = nullptr;
    g_isBrowserControlled = nullptr;
    if (g_browserModule) {
        FreeLibrary(g_browserModule);
        g_browserModule = nullptr;
    }
    g_lastRwDevice = nullptr;
    g_lastDetourDevice = nullptr;
}

bool IsOpen() { return g_menuOpen; }

void SetOpen(bool open) {
    if (g_menuOpen == open || (open && g_renderFaulted))
        return;
    g_menuOpen = open;
    if (open)
        BindBrowserInput();
    else {
        CancelActivationKeyCapture();
        OrcClearUiLivePreview();
    }
    if (g_imguiInited) {
        if (!g_uiHasInput)
            ClearUiInput();
        UpdateCursorState();
    }
}

void Toggle() { SetOpen(!g_menuOpen); }

void SetToggleVirtualKey(int vk) { g_toggleVk = vk; }

bool BeginActivationKeyCapture() {
    if (!CanCaptureActivationKey())
        return false;
    g_capturedActivationVk = 0;
    g_activationKeyCapture = true;
    return true;
}

void CancelActivationKeyCapture() {
    g_activationKeyCapture = false;
    g_capturedActivationVk = 0;
}

bool IsActivationKeyCaptureActive() {
    if (g_activationKeyCapture && !CanCaptureActivationKey())
        CancelActivationKeyCapture();
    return g_activationKeyCapture;
}

int TakeCapturedActivationKey() {
    const int vk = g_capturedActivationVk;
    if (vk)
        CancelActivationKeyCapture();
    return vk;
}

void SetHotkeyEnabled(bool enabled) { g_hotkeyEnabled = enabled; }

float GetCurrentUiScale() { return g_currentUiScale; }

float GetCurrentUiAutoScale() { return g_currentUiAutoScale; }

void SetDrawCallback(DrawFn fn) { g_drawFn = fn; }

} // namespace overlay
