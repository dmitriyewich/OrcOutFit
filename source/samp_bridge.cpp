#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "plugin.h"
#include "CPlayerPed.h"
#include "CMenuManager.h"
#include "CPed.h"
#include "eEntityType.h"

#include "samp_bridge.h"
#include "orc_log.h"
#include "external/MinHook/include/MinHook.h"

namespace samp_bridge {

namespace {

enum class SampVersion {
    R1,
    R2,
    R3,
    R3_1,
    R4,
    R4_2,
    R5_1,
    DL_R1,
};

struct SampVersionInfo {
    DWORD entryPointRva;
    SampVersion version;
    const char* name;
    std::uint32_t sendCommandOffset;
    std::uint32_t getPlayerPoolOffset;
    std::uint32_t getNameByIdOffset;
    std::uint32_t localPlayerIdOffset; // Zero is a valid pool offset in R2 and DL-R1.
    std::uint32_t idFindOffset;
    std::uint32_t refGameOffset;
    std::uint32_t setCursorModeOffset;
    std::uint32_t chatInputOffset;  // module-rel global -> CChat input struct (CInput_Opened at +0x14E0)
    std::uint32_t dialogInfoOffset; // module-rel global -> CDialog (active flag at +0x28)
    std::uint32_t scoreboardOffset; // module-rel global -> CScoreboard (active flag at +0)
};

// chat/dialog offsets перенесены из MyAsiMod (порядок версий совпадает: R1,R2,R3,R3-1,R4,R4-2,R5-1,DL-R1).
constexpr std::uint32_t kChatInputOpenedOffset = 0x000014E0;
constexpr std::uint32_t kDialogActiveOffset = 0x00000028;

constexpr std::array<SampVersionInfo, 8> kSampVersions{{
    {0x31DF13, SampVersion::R1,    "R1",    0x00065C60, 0x00001160, 0x00013CE0, 0x00000004, 0x00010420, 0x0021A10C, 0x0009BD30, 0x0021A0E8, 0x0021A0B8, 0x0021A0B4},
    {0x3195DD, SampVersion::R2,    "R2",    0x00065D30, 0x00001170, 0x00013DA0, 0x00000000, 0x000104C0, 0x0021A114, 0x0009BDD0, 0x0021A0F0, 0x0021A0C0, 0x0021A0BC},
    {0x0CC490, SampVersion::R3,    "R3",    0x00069190, 0x00001160, 0x00016F00, 0x00002F1C, 0x00013570, 0x0026E8F4, 0x0009FFE0, 0x0026E8CC, 0x0026E898, 0x0026E894},
    {0x0CC4D0, SampVersion::R3_1,  "R3-1",  0x00069190, 0x00001160, 0x00016F00, 0x00002F1C, 0x00013570, 0x0026E8F4, 0x0009FFE0, 0x0026E8CC, 0x0026E898, 0x0026E894},
    {0x0CBCB0, SampVersion::R4,    "R4",    0x000698C0, 0x00001170, 0x00017570, 0x0000000C, 0x00013890, 0x0026EA24, 0x000A0720, 0x0026E9FC, 0x0026E9C8, 0x0026E9C4},
    {0x0CBCD0, SampVersion::R4_2,  "R4-2",  0x00069900, 0x00001170, 0x000175C0, 0x00000004, 0x000138C0, 0x0026EA24, 0x000A0750, 0x0026E9FC, 0x0026E9C8, 0x0026E9C4},
    {0x0CBC90, SampVersion::R5_1,  "R5-1",  0x00069900, 0x00001170, 0x000175C0, 0x00000004, 0x000138C0, 0x0026EBAC, 0x000A06F0, 0x0026EB84, 0x0026EB50, 0x0026EB4C},
    {0x0FDB60, SampVersion::DL_R1, "DL-R1", 0x00069340, 0x00001170, 0x000170D0, 0x00000000, 0x000137C0, 0x002ACA3C, 0x000A0530, 0x002ACA14, 0x002AC9E0, 0x002AC9DC},
}};

using SampSendCommandFn = void(__thiscall*)(void*, const char*);
using GetPlayerPoolFn = void*(__thiscall*)(void*);
using GetNameByIdFn = const char*(__thiscall*)(void*, unsigned int);
using IdFindFn = unsigned short(__thiscall*)(void*, const void*);
using SetCursorModeFn = void(__thiscall*)(void*, int, int);

struct RuntimeState {
    HMODULE module = nullptr;
    std::uintptr_t base = 0;
    const SampVersionInfo* version = nullptr;
    bool commandHookInstalled = false;
    SampSendCommandFn originalSendCommand = nullptr;
    std::string command = "/orcoutfit";
    ToggleCallback onToggle = nullptr;
    bool minHookInitialized = false;
    bool ownsMinHookInit = false;
} g_state;

std::uintptr_t g_overlayCursorGame = 0;
bool g_overlayCursorNeedsRefresh = false;
std::uint64_t g_nextCursorAttemptMs = 0;

void ResetOverlayCursorCache() {
    g_overlayCursorGame = 0;
    g_overlayCursorNeedsRefresh = false;
    g_nextCursorAttemptMs = 0;
}

constexpr int kModeNone = 0;
constexpr int kModeLockCam = 2;

int ReadCursorMode(std::uintptr_t game) {
    // The field in CGame is unaligned on all supported clients.
    const auto offset = g_state.version->version == SampVersion::R1 ? 0x55u : 0x61u;
    int mode;
    std::memcpy(&mode, reinterpret_cast<const void*>(game + offset), sizeof(mode));
    return mode;
}

std::uintptr_t SampObject(std::uint32_t refOffset) {
    return *reinterpret_cast<const std::uintptr_t*>(g_state.base + refOffset);
}

bool IsSampUiActive(std::uint32_t refOffset, std::uint32_t flagOffset) {
    const auto object = SampObject(refOffset);
    return object && *reinterpret_cast<const std::int32_t*>(object + flagOffset) != 0;
}

// These globals have the same relative layout in the eight supported WndProcs.
// Call only inside the guarded cursor reads below.
const char* ActiveSampPanel() {
    const auto& v = *g_state.version;
    if (IsSampUiActive(v.chatInputOffset, kChatInputOpenedOffset)) return "chat";
    if (IsSampUiActive(v.dialogInfoOffset, kDialogActiveOffset)) return "dialog";
    if (IsSampUiActive(v.scoreboardOffset, 0)) return "scoreboard";
    if (IsSampUiActive(v.chatInputOffset - 0x1C, 0)) return "textdraw";
    if (IsSampUiActive(v.chatInputOffset - 0x20, 0)) return "object selection";
    if (IsSampUiActive(v.chatInputOffset - 0x24, 0x80)
        || IsSampUiActive(v.scoreboardOffset + 8, 0x24)) return "object editor";
    const auto spawn = SampObject(v.refGameOffset + 0x80);
    if (spawn && *reinterpret_cast<const std::uint8_t*>(spawn + 0x13)) return "class selection";
    return nullptr;
}

static void TrimSampNameInPlace(char* s) {
    if (!s || !s[0]) return;
    char* p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) std::memmove(s, p, std::strlen(p) + 1);
    size_t n = std::strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
}

bool StrEqualNoCase(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + ('a' - 'A'));
        if (ca != cb) return false;
        ++a;
        ++b;
    }
    return *a == *b;
}

const SampVersionInfo* DetectSampVersion(HMODULE sampModule) {
    if (!sampModule) return nullptr;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(sampModule);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
        reinterpret_cast<const std::uint8_t*>(sampModule) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    const DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
    for (const auto& it : kSampVersions) {
        if (it.entryPointRva == ep) return &it;
    }
    return nullptr;
}

void __fastcall SendCommandDetour(void* thisPtr, void* /*edx*/, const char* text) {
    if (text && !g_state.command.empty() && StrEqualNoCase(text, g_state.command.c_str())) {
        if (g_state.onToggle) g_state.onToggle();
        return;
    }
    if (g_state.originalSendCommand) {
        g_state.originalSendCommand(thisPtr, text);
    }
}

} // namespace

void SetToggleCommand(const char* command) {
    g_state.command = command ? command : "";
}

void Poll(ToggleCallback onToggle) {
    g_state.onToggle = onToggle;
    if (g_state.commandHookInstalled) return;

    HMODULE sampModule = GetModuleHandleA("samp.dll");
    if (!sampModule) {
        static bool s_noSampLogged = false;
        if (!s_noSampLogged) {
            OrcLogInfo("samp_bridge: samp.dll not loaded (single-player)");
            s_noSampLogged = true;
        }
        return;
    }

    g_state.module = sampModule;
    g_state.base = reinterpret_cast<std::uintptr_t>(sampModule);
    g_state.version = DetectSampVersion(sampModule);
    if (!g_state.version) {
        static bool s_unknownLogged = false;
        if (!s_unknownLogged) {
            OrcLogError("samp_bridge: unknown SA:MP build (entry point not in version table)");
            s_unknownLogged = true;
        }
        return;
    }
    if (!g_state.minHookInitialized) {
        const MH_STATUS st = MH_Initialize();
        if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
            OrcLogError("samp_bridge: MH_Initialize -> %s", MH_StatusToString(st));
            return;
        }
        g_state.minHookInitialized = true;
        g_state.ownsMinHookInit = (st == MH_OK);
    }

    void* sendCommand = reinterpret_cast<void*>(g_state.base + g_state.version->sendCommandOffset);
    if (MH_CreateHook(sendCommand, reinterpret_cast<void*>(&SendCommandDetour),
                      reinterpret_cast<void**>(&g_state.originalSendCommand)) != MH_OK) {
        OrcLogError("samp_bridge: MH_CreateHook SendCommand failed");
        return;
    }
    if (MH_EnableHook(sendCommand) != MH_OK) {
        OrcLogError("samp_bridge: MH_EnableHook SendCommand failed");
        return;
    }
    g_state.commandHookInstalled = true;
    OrcLogInfo("samp_bridge: chat command hook OK (client %s)", g_state.version->name);
}

bool IsLocalPlayerGtaPed(const void* gtaPed) {
    if (!gtaPed || !g_state.version || !g_state.base)
        return false;
    CPlayerPed* local = FindPlayerPed(0);
    if (!local)
        return false;
    if (gtaPed == local)
        return true;
    __try {
        std::uint32_t netGameRef = 0;
        switch (g_state.version->version) {
        case SampVersion::R1: netGameRef = 0x0021A0F8; break;
        case SampVersion::R2: netGameRef = 0x0021A100; break;
        case SampVersion::R3:
        case SampVersion::R3_1: netGameRef = 0x0026E8DC; break;
        case SampVersion::R4:
        case SampVersion::R4_2: netGameRef = 0x0026EA0C; break;
        case SampVersion::R5_1: netGameRef = 0x0026EB94; break;
        case SampVersion::DL_R1: netGameRef = 0x002ACA24; break;
        default: return false;
        }
        void* netGame = *reinterpret_cast<void**>(g_state.base + netGameRef);
        if (!netGame)
            return false;
        auto getPlayerPool = reinterpret_cast<GetPlayerPoolFn>(g_state.base + g_state.version->getPlayerPoolOffset);
        void* playerPool = getPlayerPool(netGame);
        if (!playerPool)
            return false;
        auto idFind = reinterpret_cast<IdFindFn>(g_state.base + g_state.version->idFindOffset);
        unsigned short id = idFind(playerPool, gtaPed);
        unsigned short localId = 0xFFFF;
        if (g_state.version->localPlayerIdOffset != 0) {
            localId = *reinterpret_cast<unsigned short*>(
                reinterpret_cast<std::uint8_t*>(playerPool) + g_state.version->localPlayerIdOffset);
        }
        if (localId != 0xFFFF && id != 0xFFFF && id == localId)
            return true;

        const CPed* p = reinterpret_cast<const CPed*>(gtaPed);
        if (p->m_nType != ENTITY_TYPE_PED)
            return false;
        CVector pa = local->GetPosition();
        CVector pb = p->GetPosition();
        const float dx = pa.x - pb.x, dy = pa.y - pb.y, dz = pa.z - pb.z;
        constexpr float kMaxDist = 0.15f;
        if (dx * dx + dy * dy + dz * dz > kMaxDist * kMaxDist)
            return false;
        if ((int)local->m_nSelectedWepSlot != (int)p->m_nSelectedWepSlot)
            return false;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetPedNickname(const void* gtaPed, char* outName, int outNameLen, bool* isLocal) {
    if (outName && outNameLen > 0) outName[0] = '\0';
    if (isLocal) *isLocal = false;
    if (!gtaPed || !g_state.version || !g_state.base) return false;

    __try {
        std::uint32_t netGameRef = 0;
        switch (g_state.version->version) {
        case SampVersion::R1:    netGameRef = 0x0021A0F8; break;
        case SampVersion::R2:    netGameRef = 0x0021A100; break;
        case SampVersion::R3:
        case SampVersion::R3_1:  netGameRef = 0x0026E8DC; break;
        case SampVersion::R4:
        case SampVersion::R4_2:  netGameRef = 0x0026EA0C; break;
        case SampVersion::R5_1:  netGameRef = 0x0026EB94; break;
        case SampVersion::DL_R1: netGameRef = 0x002ACA24; break;
        default: return false;
        }
        void* netGame = *reinterpret_cast<void**>(g_state.base + netGameRef);
        if (!netGame) return false;

        auto getPlayerPool = reinterpret_cast<GetPlayerPoolFn>(g_state.base + g_state.version->getPlayerPoolOffset);
        void* playerPool = getPlayerPool(netGame);
        if (!playerPool) return false;

        // IdFind only scans the remote slots. Read the local slot directly for the local GTA ped.
        const bool localPed = gtaPed == FindPlayerPed(0);
        const auto idFind = reinterpret_cast<IdFindFn>(g_state.base + g_state.version->idFindOffset);
        const unsigned short id = localPed
            ? *reinterpret_cast<const unsigned short*>(
                reinterpret_cast<const std::uint8_t*>(playerPool) + g_state.version->localPlayerIdOffset)
            : idFind(playerPool, gtaPed);
        if (id == 0xFFFF) return false;

        auto getNameById = reinterpret_cast<GetNameByIdFn>(g_state.base + g_state.version->getNameByIdOffset);
        const char* name = getNameById(playerPool, (unsigned int)id);
        if (!name || !name[0]) return false;

        if (isLocal) *isLocal = localPed;
        if (outName && outNameLen > 1) {
            lstrcpynA(outName, name, outNameLen);
            TrimSampNameInPlace(outName);
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsSampPresent() {
    return g_state.module != nullptr || GetModuleHandleA("samp.dll") != nullptr;
}

bool IsSampBuildKnown() {
    return g_state.version != nullptr;
}

bool IsCommandHookReady() {
    return g_state.commandHookInstalled;
}

const char* GetVersionName() {
    return g_state.version ? g_state.version->name : "";
}

bool IsSampInputBusy() {
    if (!g_state.version)
        return false;
    __try {
        const auto game = SampObject(g_state.version->refGameOffset);
        if (!game || ActiveSampPanel())
            return true;
        const int mode = ReadCursorMode(game);
        return mode != kModeNone && !(mode == kModeLockCam && g_overlayCursorGame == game);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

bool SyncSampOverlayCursor(CursorRequest request) {
    if (!g_state.version || !g_state.base)
        return false;
    __try {
        const auto game = SampObject(g_state.version->refGameOffset);
        if (!game || (g_overlayCursorGame && g_overlayCursorGame != game))
            ResetOverlayCursorCache();
        if (!game)
            return false;

        // A server UI can take over our mode without changing its number.
        // Never send mode 0 on top of it, including on focus loss or shutdown.
        const char* panel = request == CursorRequest::YieldToPanel ? "external panel" : ActiveSampPanel();
        const int mode = ReadCursorMode(game);
        if (panel || (mode != kModeNone && (mode != kModeLockCam || g_overlayCursorGame != game))) {
            if (g_overlayCursorGame)
                OrcLogInfo("samp_bridge: overlay yielded to %s mode=%d", panel ? panel : "native cursor", mode);
            ResetOverlayCursorCache();
            return false;
        }
        if (mode == kModeNone && g_overlayCursorGame)
            ResetOverlayCursorCache();

        const auto setCursorMode = reinterpret_cast<SetCursorModeFn>(
            g_state.base + g_state.version->setCursorModeOffset);
        if (request == CursorRequest::Release) {
            if (g_overlayCursorGame) {
                // A zero second argument postpones restoring input by ten native ticks.
                setCursorMode(reinterpret_cast<void*>(game), kModeNone, 1);
                // The normal SA:MP update does not run in GTA's front end.
                // All supported clients place ProcessInputEnabling just before SetCursorMode.
                if (FrontEndMenuManager.m_bMenuActive) {
                    using EnableInputFn = int(__thiscall*)(void*);
                    const auto enableInput = reinterpret_cast<EnableInputFn>(
                        g_state.base + g_state.version->setCursorModeOffset - 0x120);
                    enableInput(reinterpret_cast<void*>(game));
                }
                OrcLogInfo("samp_bridge: overlay cursor mode=0 pause=%d", FrontEndMenuManager.m_bMenuActive);
            }
            ResetOverlayCursorCache();
            return false;
        }

        if (request == CursorRequest::KeepExisting)
            return g_overlayCursorGame != 0;
        if (g_overlayCursorGame && !g_overlayCursorNeedsRefresh)
            return true;
        const auto now = GetTickCount64();
        if (now < g_nextCursorAttemptMs)
            return false;
        g_nextCursorAttemptMs = now + 200;
        setCursorMode(reinterpret_cast<void*>(game), kModeLockCam, 1);
        if (ReadCursorMode(game) != kModeLockCam)
            return false;

        OrcLogInfo("samp_bridge: overlay cursor mode=2 refresh=%d", g_overlayCursorNeedsRefresh);
        g_overlayCursorGame = game;
        g_overlayCursorNeedsRefresh = false;
        g_nextCursorAttemptMs = 0;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        static bool s_cursorExLogged = false;
        if (!s_cursorExLogged) {
            OrcLogError("samp_bridge: SyncSampOverlayCursor SEH ex=0x%08X", GetExceptionCode());
            s_cursorExLogged = true;
        }
        return false;
    }
}

void RefreshSampOverlayCursorAfterReset() {
    g_overlayCursorNeedsRefresh = g_overlayCursorGame != 0;
}

void Shutdown() {
    ResetOverlayCursorCache();

    if (!g_state.minHookInitialized)
        return;

    OrcLogInfo("samp_bridge: Shutdown (remove command hook%s)", g_state.ownsMinHookInit ? ", MH_Uninitialize" : "");

    __try {
        if (g_state.version && g_state.base) {
            void* sendCommand = reinterpret_cast<void*>(g_state.base + g_state.version->sendCommandOffset);
            if (g_state.commandHookInstalled) {
                MH_DisableHook(sendCommand);
                MH_RemoveHook(sendCommand);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    g_state.commandHookInstalled = false;
    g_state.originalSendCommand = nullptr;
    g_state.version = nullptr;
    g_state.base = 0;
    g_state.module = nullptr;
    g_state.command.clear();
    g_state.onToggle = nullptr;

    if (g_state.ownsMinHookInit)
        MH_Uninitialize();
    g_state.minHookInitialized = false;
    g_state.ownsMinHookInit = false;
}

} // namespace samp_bridge
