#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>
#include <cmath>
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
    bool commandHookCreated = false;
    bool commandHookInstalled = false;
    std::uint64_t nextHookAttemptMs = 0;
    SampSendCommandFn originalSendCommand = nullptr;
    std::string command = "/orcoutfit";
    ToggleCallback onToggle = nullptr;
    bool minHookInitialized = false;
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

// Verify mapped image ownership and protection before trusting hard-coded RVAs.
bool IsMappedModuleRange(HMODULE module, const void* address, std::size_t length, bool code) {
    MEMORY_BASIC_INFORMATION region{};
    if (!address || !length || !VirtualQuery(address, &region, sizeof(region))
        || region.AllocationBase != module || region.State != MEM_COMMIT
        || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto offset = reinterpret_cast<std::uintptr_t>(address)
        - reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    if (offset >= region.RegionSize || length > region.RegionSize - offset)
        return false;
    const DWORD protect = region.Protect & 0xFF;
    if (code)
        return protect == PAGE_EXECUTE_READ || protect == PAGE_EXECUTE_READWRITE
            || protect == PAGE_EXECUTE_WRITECOPY;
    return protect == PAGE_READONLY || protect == PAGE_READWRITE || protect == PAGE_WRITECOPY
        || protect == PAGE_EXECUTE_READ || protect == PAGE_EXECUTE_READWRITE
        || protect == PAGE_EXECUTE_WRITECOPY;
}

bool IsImageRva(HMODULE module, DWORD imageSize, std::uint32_t rva, std::size_t length, bool code) {
    return rva < imageSize && length <= imageSize - rva
        && IsMappedModuleRange(module, reinterpret_cast<const std::uint8_t*>(module) + rva, length, code);
}

std::uint32_t NetGameRef(const SampVersionInfo& version) {
    // All eight verified clients store CNetGame 0x10 after their chat-input reference.
    return version.chatInputOffset + 0x10;
}

const SampVersionInfo* DetectSampVersion(HMODULE sampModule) {
    if (!sampModule) return nullptr;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(sampModule);
        if (!IsMappedModuleRange(sampModule, dos, sizeof(*dos), false)
            || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < static_cast<LONG>(sizeof(*dos))
            || dos->e_lfanew > 0x100000)
            return nullptr;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
            reinterpret_cast<const std::uint8_t*>(sampModule) + dos->e_lfanew);
        if (!IsMappedModuleRange(sampModule, nt, sizeof(*nt), false)
            || nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386
            || nt->FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32)
            || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
            return nullptr;
        const DWORD size = nt->OptionalHeader.SizeOfImage;
        const DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
        for (const auto& it : kSampVersions) {
            if (it.entryPointRva != ep) continue;
            const std::uint32_t code[] = {it.sendCommandOffset, it.getPlayerPoolOffset,
                it.getNameByIdOffset, it.idFindOffset, it.setCursorModeOffset};
            const std::uint32_t data[] = {it.refGameOffset, NetGameRef(it), it.chatInputOffset,
                it.dialogInfoOffset, it.scoreboardOffset, it.chatInputOffset - 0x1C,
                it.chatInputOffset - 0x20, it.chatInputOffset - 0x24,
                it.scoreboardOffset + 8, it.refGameOffset + 0x80};
            for (auto rva : code)
                if (!IsImageRva(sampModule, size, rva, 8, true)) return nullptr;
            for (auto rva : data)
                if (!IsImageRva(sampModule, size, rva, sizeof(void*), false)) return nullptr;
            return &it;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    return nullptr;
}

bool CanProcessInputEnabling(const SampVersionInfo& version) {
    // Exact 11-byte entry sequence verified in R1 through DL-R1.
    const std::uint8_t signature[] = {0x56,0x8B,0xF1,0x8B,0x46,
        static_cast<std::uint8_t>(version.version == SampVersion::R1 ? 0x55 : 0x61),
        0x57,0x33,0xFF,0x3B,0xC7};
    const auto* target = reinterpret_cast<const void*>(g_state.base + version.setCursorModeOffset - 0x120);
    return IsMappedModuleRange(g_state.module, target, sizeof(signature), true)
        && std::memcmp(target, signature, sizeof(signature)) == 0;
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
    const auto now = GetTickCount64();
    if (now < g_state.nextHookAttemptMs) return;
    g_state.nextHookAttemptMs = now + 1000;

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
    }

    void* sendCommand = reinterpret_cast<void*>(g_state.base + g_state.version->sendCommandOffset);
    if (!g_state.commandHookCreated) {
        const MH_STATUS create = MH_CreateHook(sendCommand, reinterpret_cast<void*>(&SendCommandDetour),
            reinterpret_cast<void**>(&g_state.originalSendCommand));
        if (create != MH_OK) {
            OrcLogError("samp_bridge: MH_CreateHook SendCommand -> %s", MH_StatusToString(create));
            return;
        }
        g_state.commandHookCreated = true;
    }
    const MH_STATUS enable = MH_EnableHook(sendCommand);
    if (enable != MH_OK && enable != MH_ERROR_ENABLED) {
        OrcLogError("samp_bridge: MH_EnableHook SendCommand -> %s", MH_StatusToString(enable));
        const MH_STATUS remove = MH_RemoveHook(sendCommand);
        if (remove == MH_OK || remove == MH_ERROR_NOT_CREATED) {
            g_state.commandHookCreated = false;
            g_state.originalSendCommand = nullptr;
        }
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
        const auto netGameRef = NetGameRef(*g_state.version);
        void* netGame = *reinterpret_cast<void**>(g_state.base + netGameRef);
        if (!netGame)
            return false;
        auto getPlayerPool = reinterpret_cast<GetPlayerPoolFn>(g_state.base + g_state.version->getPlayerPoolOffset);
        void* playerPool = getPlayerPool(netGame);
        if (!playerPool)
            return false;
        auto idFind = reinterpret_cast<IdFindFn>(g_state.base + g_state.version->idFindOffset);
        unsigned short id = idFind(playerPool, gtaPed);
        const auto localId = *reinterpret_cast<const unsigned short*>(
            reinterpret_cast<const std::uint8_t*>(playerPool) + g_state.version->localPlayerIdOffset);
        // An identified remote player must never be treated as local by proximity.
        if (id != 0xFFFF)
            return localId != 0xFFFF && id == localId;

        const CPed* p = reinterpret_cast<const CPed*>(gtaPed);
        if (p->m_nType != ENTITY_TYPE_PED)
            return false;
        CVector pa = local->GetPosition();
        CVector pb = p->GetPosition();
        const float dx = pa.x - pb.x, dy = pa.y - pb.y, dz = pa.z - pb.z;
        constexpr float kMaxDist = 0.15f;
        const float distanceSquared = dx * dx + dy * dy + dz * dz;
        if (!std::isfinite(distanceSquared) || distanceSquared > kMaxDist * kMaxDist)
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
        const auto netGameRef = NetGameRef(*g_state.version);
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
                if (ReadCursorMode(game) != kModeNone)
                    return true; // Keep ownership so the next frame retries release.
                if (FrontEndMenuManager.m_bMenuActive && CanProcessInputEnabling(*g_state.version)) {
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
        return request == CursorRequest::Release && g_overlayCursorGame != 0;
    }
}

void RefreshSampOverlayCursorAfterReset() {
    g_overlayCursorNeedsRefresh = g_overlayCursorGame != 0;
}

void Shutdown() {
    ResetOverlayCursorCache();

    if (!g_state.minHookInitialized)
        return;

    OrcLogInfo("samp_bridge: Shutdown (remove command hook)");

    __try {
        if (g_state.version && g_state.base) {
            void* sendCommand = reinterpret_cast<void*>(g_state.base + g_state.version->sendCommandOffset);
            if (g_state.commandHookCreated) {
                MH_DisableHook(sendCommand);
                MH_RemoveHook(sendCommand);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    g_state.commandHookCreated = false;
    g_state.commandHookInstalled = false;
    g_state.originalSendCommand = nullptr;
    g_state.version = nullptr;
    g_state.base = 0;
    g_state.module = nullptr;
    g_state.command.clear();
    g_state.onToggle = nullptr;

    // Other OrcOutFit subsystems still own MinHook entries during game shutdown.
    g_state.minHookInitialized = false;
    g_state.nextHookAttemptMs = 0;
}

} // namespace samp_bridge
