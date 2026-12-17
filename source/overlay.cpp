#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <d3d9.h>
#include <tlhelp32.h>

#include <atomic>
#include <algorithm>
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
bool    g_spPatchActive = false;
bool    g_lastWantCursor = false;
bool    g_lastWantGameLock = false;
bool    g_keepLockForModernCore = false;
bool    g_controlsBlocked = false;
int     g_pressedToggleVk = 0;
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
std::array<const volatile BYTE*, 2> g_modernCoreFlags{};
IDirect3DDevice9* g_lastRwDevice = nullptr;
IDirect3DDevice9* g_lastDetourDevice = nullptr;

struct ModernCoreBuild {
    DWORD timeStamp;
    DWORD imageSize;
    DWORD entryPoint;
    DWORD menuRead;
    DWORD menuFlag;
};
constexpr ModernCoreBuild kModernCoreBuilds[] = {
    {0x6B22D82D, 0x6CE000, 0x1135C0, 0xC00E6, 0x5175EC}, // 1.1
    {0x6B234123, 0x6D5000, 0x117290, 0xC37D6, 0x51E65C}, // 1.2
};

const volatile BYTE* FindModernCoreMenuFlag(const MODULEENTRY32W& module) {
    for (const auto& build : kModernCoreBuilds) {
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

            // Inlined atomic read in SetMenuOpen. Verify the relocated operand.
            const BYTE* read = base + build.menuRead;
            std::uint32_t target = 0;
            std::memcpy(&target, read + 1, sizeof(target));
            const BYTE* flag = base + build.menuFlag;
            if (*read == 0xA0 && target == reinterpret_cast<std::uintptr_t>(flag))
                return flag;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }
    return nullptr;
}

void BindModernCoreMenuFlags() {
    HANDLE modules = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (modules == INVALID_HANDLE_VALUE)
        return;
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    std::size_t count = 0;
    for (BOOL found = Module32FirstW(modules, &module); found && count < g_modernCoreFlags.size();
         found = Module32NextW(modules, &module)) {
        if (const auto* flag = FindModernCoreMenuFlag(module)) {
            g_modernCoreFlags[count++] = flag;
            OrcLogInfo("overlay: ModernCore menu state bound module=%ls", module.szModule);
        }
    }
    CloseHandle(modules);
}

bool IsModernCoreMenuOpen() {
    for (const auto* flag : g_modernCoreFlags) {
        __try {
            if (flag && *flag == 1)
                return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return false;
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

bool WantsUiCursorNow() {
    return (GetAsyncKeyState(VK_RBUTTON) & 0x8000) == 0;
}

bool SampOwnsInput() {
    return samp_bridge::IsSampBuildKnown()
        && (samp_bridge::IsSampChatOpen() || samp_bridge::IsSampDialogActive()
            || samp_bridge::IsSampScoreboardActive());
}

// The game retains input during RMB camera preview and while SA:MP owns chat or dialog input.
class OverlayCursorController {
public:
    struct Inputs {
        bool menuOpen = false;
        bool appHasFocus = false;
        bool rmbHeld = false;
        bool sampBuildKnown = false;
        bool chatOpen = false;
        bool dialogOpen = false;
        bool scoreboardOpen = false;
        bool modernCoreOpen = false;
        HWND gameWindow = nullptr;
        HWND foregroundWindow = nullptr;
    };

    bool Compute(const Inputs& in) {
        const std::uint64_t now = GetTickCount64();
        // ПКМ прячет курсор собственного меню (peek-камера); chat/dialog держат курсор независимо от ПКМ.
        const bool menuWantsCursor = in.menuOpen && !in.rmbHeld;
        const bool shouldHoldUi = in.appHasFocus && menuWantsCursor && !in.chatOpen
            && !in.dialogOpen && !in.scoreboardOpen && !in.modernCoreOpen;
        TraceState(in, menuWantsCursor, shouldHoldUi, now);
        if (lastUiHold_ && !shouldHoldUi)
            ReleaseHold("overlay: ReleaseCapture (UI-hold завершён)");
        lastUiHold_ = shouldHoldUi;
        return shouldHoldUi;
    }

    void Shutdown() {
        if (lastUiHold_)
            ReleaseHold("overlay: ReleaseCapture (shutdown контроллера курсора)");
        lastUiHold_ = false;
        traceValid_ = false;
    }

private:
    void ReleaseHold(const char* reason) {
        if (GetCapture() == g_hwnd)
            ReleaseCapture();
        lastUiHold_ = false;
        OrcLogInfo("%s", reason);
    }

    void TraceState(const Inputs& in, bool menuWantsCursor, bool shouldHoldUi, std::uint64_t now) {
        const bool changedCore = !traceValid_
            || in.menuOpen != traceMenu_
            || in.appHasFocus != traceFocus_
            || in.chatOpen != traceChat_
            || in.dialogOpen != traceDialog_
            || in.scoreboardOpen != traceScoreboard_
            || in.modernCoreOpen != traceModernCore_
            || shouldHoldUi != traceHold_;
        const bool changedRmbOnly = !changedCore && (in.rmbHeld != traceRmb_);
        const bool allowRmbTrace = changedRmbOnly && (now - lastTraceMs_ >= kRmbTraceIntervalMs);
        if (!changedCore && !allowRmbTrace)
            return;

        traceValid_ = true;
        traceMenu_ = in.menuOpen;
        traceFocus_ = in.appHasFocus;
        traceChat_ = in.chatOpen;
        traceDialog_ = in.dialogOpen;
        traceScoreboard_ = in.scoreboardOpen;
        traceModernCore_ = in.modernCoreOpen;
        traceRmb_ = in.rmbHeld;
        traceHold_ = shouldHoldUi;
        lastTraceMs_ = now;

        OrcLogInfo(
            "overlay: cursor menu=%d focus=%d rmb=%d chat=%d dialog=%d scoreboard=%d modernCore=%d menuWants=%d hold=%d samp=%d gameHw=%p fgHw=%p",
            in.menuOpen ? 1 : 0,
            in.appHasFocus ? 1 : 0,
            in.rmbHeld ? 1 : 0,
            in.chatOpen ? 1 : 0,
            in.dialogOpen ? 1 : 0,
            in.scoreboardOpen ? 1 : 0,
            in.modernCoreOpen ? 1 : 0,
            menuWantsCursor ? 1 : 0,
            shouldHoldUi ? 1 : 0,
            in.sampBuildKnown ? 1 : 0,
            in.gameWindow,
            in.foregroundWindow);
    }

    static constexpr std::uint64_t kRmbTraceIntervalMs = 700;

    bool lastUiHold_ = false;
    bool traceValid_ = false;
    bool traceMenu_ = false;
    bool traceFocus_ = false;
    bool traceChat_ = false;
    bool traceDialog_ = false;
    bool traceScoreboard_ = false;
    bool traceModernCore_ = false;
    bool traceRmb_ = false;
    bool traceHold_ = false;
    std::uint64_t lastTraceMs_ = 0;
};

OverlayCursorController g_cursorController;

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
    if (GetWindowsDirectoryA(windowsDir, MAX_PATH) > 0)
        return JoinPath(windowsDir, "Fonts");

    return {};
}

std::string GetUserFontsDirectory() {
    char path[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path)))
        return JoinPath(JoinPath(path, "Microsoft"), "Windows\\Fonts");

    char localAppData[MAX_PATH] = {};
    if (GetEnvironmentVariableA("LOCALAPPDATA", localAppData, MAX_PATH) > 0)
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

void RestoreSpCursorPatches() {
    if (!g_spPatches.HasWrites())
        return;
    const auto now = GetTickCount64();
    if (now < g_nextPatchReleaseMs)
        return;
    const auto result = g_spPatches.Release(ReadCursorBytes, ReplaceCursorBytes);
    if (result.changedByOther)
        OrcLogInfo("overlay: SP cursor release preserved bytes changed by another writer");
    if (!result.pending)
        OrcLogInfo("overlay: SP cursor patches released");
    else if (!g_nextPatchReleaseMs)
        OrcLogError("overlay: SP cursor rollback incomplete; retrying remaining owned writes");
    g_nextPatchReleaseMs = result.pending ? now + 250 : 0;
}

void ResetPadMouseState() {
    std::memset(&CPad::NewMouseControllerState, 0, sizeof(CMouseControllerState));
    __try {
        reinterpret_cast<void(__cdecl*)()>(0x541BD0)();
        reinterpret_cast<void(__cdecl*)()>(0x541DD0)();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SetPlayerControlsBlocked(bool blocked) {
    if (!blocked && !g_controlsBlocked)
        return;
    if (CPad* pad = CPad::GetPad(0)) {
        if (blocked)
            pad->DisablePlayerControls |= kOverlayControlBlock;
        else
            pad->DisablePlayerControls &= static_cast<unsigned short>(~kOverlayControlBlock);
        g_controlsBlocked = blocked;
    }
}

void ApplyCursorState(bool wantCursor, bool wantGameLock) {
    const bool sampCursorApi = samp_bridge::IsSampBuildKnown();
    const bool lockChanged = wantGameLock != g_lastWantGameLock;

    if (!wantGameLock || sampCursorApi || !g_spPatchActive) {
        g_spPatchActive = false;
        RestoreSpCursorPatches();
    }
    if (sampCursorApi) {
        if (wantGameLock || lockChanged)
            samp_bridge::SyncSampOverlayCursor(wantGameLock);
    } else if (lockChanged) {
        if (wantGameLock) {
            const auto result = g_spPatches.Acquire(ReadCursorBytes, ReplaceCursorBytes, IsRedirectedMouseCall);
            g_spPatchActive = result == OrcCursorPatches::AcquireResult::Acquired;
            if (g_spPatchActive)
                OrcLogInfo("overlay: SP cursor patches acquired");
            else if (result == OrcCursorPatches::AcquireResult::Unavailable)
                OrcLogInfo("overlay: SP cursor patch acquisition skipped; input code is already modified");
            else {
                OrcLogError("overlay: SP cursor patch write failed; rolling back successful writes");
                RestoreSpCursorPatches();
            }
        }
        if (g_imguiDevice)
            g_imguiDevice->ShowCursor(wantGameLock ? TRUE : FALSE);
    }

    if (ImGui::GetCurrentContext())
        ImGui::GetIO().MouseDrawCursor = wantCursor && !sampCursorApi;

    if (wantGameLock || lockChanged)
        ResetPadMouseState();
    SetPlayerControlsBlocked(wantGameLock);
    g_lastWantCursor = wantCursor;
    g_lastWantGameLock = wantGameLock;
}

void UpdateCursorState() {
    OverlayCursorController::Inputs in{};
    in.menuOpen = g_menuOpen;
    in.gameWindow = g_hwnd;
    in.foregroundWindow = GetForegroundWindow();
    in.appHasFocus = g_hwnd && in.foregroundWindow
        && (in.foregroundWindow == g_hwnd || IsChild(g_hwnd, in.foregroundWindow));
    in.rmbHeld = !WantsUiCursorNow();
    in.modernCoreOpen = IsModernCoreMenuOpen();
    in.sampBuildKnown = samp_bridge::IsSampBuildKnown();
    if (in.sampBuildKnown) {
        in.chatOpen = samp_bridge::IsSampChatOpen();
        in.dialogOpen = samp_bridge::IsSampDialogActive();
        in.scoreboardOpen = samp_bridge::IsSampScoreboardActive();
    }

    const bool wantCursor = g_cursorController.Compute(in);
    if (!wantCursor && g_lastWantCursor)
        ClearUiInput();

    // If OrcOutFit got there first, ModernCore sees the existing lock and
    // forgoes its own. Keep our lock until its actual menu closes.
    if (!in.modernCoreOpen)
        g_keepLockForModernCore = false;
    else if (g_lastWantGameLock && (in.sampBuildKnown || g_spPatchActive))
        g_keepLockForModernCore = true;

    const bool externalNeedsLock = in.appHasFocus && g_keepLockForModernCore
        && !in.chatOpen && !in.dialogOpen && !in.scoreboardOpen;
    ApplyCursorState(wantCursor, wantCursor || externalNeedsLock);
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
    if (outPath && outPathCapacity > 0)
        GetModuleFileNameW(module, outPath, outPathCapacity);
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
    return IsWindow(hwnd) ? hwnd : nullptr;
}

HWND ResolveGameWindow(IDirect3DDevice9* device) {
    if (g_hwnd && IsWindow(g_hwnd))
        return g_hwnd;

    if (RsGlobal.ps && RsGlobal.ps->window && IsWindow(RsGlobal.ps->window))
        return RsGlobal.ps->window;

    if (HWND gtaWindow = ReadGtaWindowHandle())
        return gtaWindow;

    if (device) {
        D3DDEVICE_CREATION_PARAMETERS params = {};
        if (SUCCEEDED(device->GetCreationParameters(&params)) && IsWindow(params.hFocusWindow))
            return params.hFocusWindow;
    }

    HWND foreground = GetForegroundWindow();
    if (foreground && IsWindow(foreground)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(foreground, &pid);
        if (pid == GetCurrentProcessId())
            return foreground;
    }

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

    if (!anyRenderHook) {
        OrcLogError("overlay: no D3D9 render hook installed");
        return false;
    }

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

    BindModernCoreMenuFlags();
    g_imguiDevice = device;
    g_imguiInited = true;
    OrcLogInfo("overlay: ImGui initialized hwnd=%p", g_hwnd);
    return true;
}

void RenderImGuiFrame(IDirect3DDevice9* device) {
    if (!InitializeImGuiIfNeeded(device))
        return;

    if (!g_menuOpen)
        return;

    if (g_deviceObjectsLost) {
        if (device->TestCooperativeLevel() != D3D_OK || !ImGui_ImplDX9_CreateDeviceObjects())
            return;
        g_deviceObjectsLost = false;
        OrcLogInfo("overlay: ImGui device objects restored");
    }

    const bool wantCursor = g_lastWantCursor && !IsModernCoreMenuOpen();

    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f)
        return;
    ApplyOrcOutfitStyle(io.DisplaySize);

    IDirect3DStateBlock9* stateBlock = nullptr;
    IDirect3DVertexDeclaration9* vertexDecl = nullptr;
    IDirect3DVertexShader9* vertexShader = nullptr;

    if (SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL, &stateBlock)) && stateBlock)
        stateBlock->Capture();
    device->GetVertexDeclaration(&vertexDecl);
    device->GetVertexShader(&vertexShader);

    if (wantCursor) {
        POINT pt = {};
        if (GetCursorPos(&pt) && ScreenToClient(g_hwnd, &pt))
            io.AddMousePosEvent(static_cast<float>(pt.x), static_cast<float>(pt.y));
    }

    ImGui::NewFrame();

    if (wantCursor)
        ImGui::SetNextFrameWantCaptureMouse(true);

    if (g_drawFn)
        g_drawFn();

    ImGui::EndFrame();
    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());

    if (vertexShader) {
        device->SetVertexShader(vertexShader);
        vertexShader->Release();
    }
    if (vertexDecl) {
        device->SetVertexDeclaration(vertexDecl);
        vertexDecl->Release();
    }
    if (stateBlock) {
        stateBlock->Apply();
        stateBlock->Release();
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
    if (!g_imguiInited)
        return;
    ImGuiIO& io = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();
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
    if (g_imguiInited && ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        if (g_pressedToggleVk != 0 && static_cast<int>(wparam) == g_pressedToggleVk) {
            if (message == WM_KEYUP) {
                g_pressedToggleVk = 0;
                return TRUE;
            }
            if (message == WM_KEYDOWN)
                return TRUE;
        }
        if (g_hotkeyEnabled && !g_renderFaulted && message == WM_KEYDOWN && static_cast<int>(wparam) == g_toggleVk
            && (HIWORD(lparam) & KF_REPEAT) == 0 && (!g_menuOpen || !io.WantTextInput || IsModernCoreMenuOpen()) && !SampOwnsInput()) {
            g_pressedToggleVk = g_toggleVk;
            Toggle();
            return TRUE;
        }

        if (message == WM_KILLFOCUS || (message == WM_ACTIVATEAPP && !wparam)) {
            g_pressedToggleVk = 0;
            if (g_menuOpen || g_lastWantGameLock) {
                ClearUiInput();
                if (g_lastWantGameLock && IsModernCoreMenuOpen())
                    g_keepLockForModernCore = true;
                ApplyCursorState(false, false);
                g_cursorController.Shutdown();
            }
        }

        if (!IsWindowChromeMsg(message, wparam)) {
            const bool mouse = IsMouseMsg(message);
            const bool key = IsKeyMsg(message);
            if (!mouse && !key) {
                ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam);
            } else if (g_menuOpen && !SampOwnsInput() && !IsModernCoreMenuOpen()) {
                const bool tab = wparam == VK_TAB
                    && (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR);
                const bool chat = message == WM_CHAR && (wparam == 't' || wparam == 'T' || wparam == '`');
                if ((tab || chat) && samp_bridge::IsSampBuildKnown() && !io.WantTextInput)
                    return CallWindowProcA(g_origProc, hwnd, message, wparam, lparam);
                if (mouse && IsRightMouseButtonMsg(message)) {
                    if (message != WM_RBUTTONUP) {
                        ClearUiInput();
                        ApplyCursorState(false, false);
                        g_cursorController.Shutdown();
                    }
                } else if (key || WantsUiCursorNow()) {
                    ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam);
                    if (mouse || io.WantCaptureKeyboard)
                        return TRUE;
                }
            }
        }
    }

    if (g_origProc)
        return CallWindowProcA(g_origProc, hwnd, message, wparam, lparam);
    return DefWindowProcA(hwnd, message, wparam, lparam);
}

HRESULT __stdcall EndSceneDetour(IDirect3DDevice9* device) {
    if (!g_shutdownRequested.load() && !g_originalPresent
        && (!g_imguiInited || g_menuOpen) && IsPrimaryRenderTarget(device)) {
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
    if (!g_shutdownRequested.load() && (!g_imguiInited || g_menuOpen) && IsPrimaryRenderTarget(device)) {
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
    if (g_imguiInited && (g_menuOpen || g_lastWantGameLock || g_keepLockForModernCore || g_spPatches.HasWrites()))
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
        if (GetCurrentThreadId() != GetThreadId(g_initThread))
            WaitForSingleObject(g_initThread, 5000);
        CloseHandle(g_initThread);
        g_initThread = nullptr;
    }

    SetOpen(false);
    g_keepLockForModernCore = false;
    ApplyCursorState(false, false);
    g_nextPatchReleaseMs = 0;
    RestoreSpCursorPatches();
    g_cursorController.Shutdown();
    g_pressedToggleVk = 0;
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
    g_modernCoreFlags.fill(nullptr);
    g_lastRwDevice = nullptr;
    g_lastDetourDevice = nullptr;
}

bool IsOpen() { return g_menuOpen; }

void SetOpen(bool open) {
    if (g_menuOpen == open || (open && g_renderFaulted))
        return;
    g_menuOpen = open;
    if (open)
        return;
    OrcClearUiLivePreview();
    ClearUiInput();
    if (g_imguiInited)
        UpdateCursorState();
    g_cursorController.Shutdown();
}

void Toggle() { SetOpen(!g_menuOpen); }

void SetToggleVirtualKey(int vk) { g_toggleVk = vk; }

int GetToggleVirtualKey() { return g_toggleVk; }

void SetHotkeyEnabled(bool enabled) { g_hotkeyEnabled = enabled; }

float GetCurrentUiScale() { return g_currentUiScale; }

float GetCurrentUiAutoScale() { return g_currentUiAutoScale; }

void SetDrawCallback(DrawFn fn) { g_drawFn = fn; }

} // namespace overlay
