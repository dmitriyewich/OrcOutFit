#include "orc_silentpatch_compat.h"

#include <windows.h>

#include "orc_log.h"
#include "orc_silentpatch_compat_policy.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

enum class CompatState {
    Polling,
    Complete,
    Failed,
};

constexpr unsigned kMaxStartupPolls = 8u;
constexpr std::size_t kBindingLoadPatternSize = 16u;

CompatState g_state = CompatState::Polling;
unsigned g_pollCount = 0u;
std::uintptr_t g_stableFrontEndOperand = kOrcGtaFrontEndFlagAddress;

bool MatchesBindingLoad(const std::uint8_t* code) {
    static constexpr std::uint8_t suffix[] = {
        0x57, 0x8B, 0x7C, 0x24, 0x1C, 0x8B, 0x00, 0x80, 0x38, 0x00, 0x74,
    };
    return code[0] == 0xA1u && std::memcmp(code + 5u, suffix, sizeof(suffix)) == 0;
}

bool ReadImageHeaders(HMODULE module, IMAGE_NT_HEADERS32*& ntHeaders) {
    ntHeaders = nullptr;
    if (!module)
        return false;
    auto* base = reinterpret_cast<std::uint8_t*>(module);
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE
            || dos->e_lfanew < static_cast<LONG>(sizeof(*dos)) || dos->e_lfanew > 0x100000)
            return false;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC
            || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386
            || nt->FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32)
            || nt->FileHeader.NumberOfSections == 0 || nt->FileHeader.NumberOfSections > 96
            || nt->OptionalHeader.SizeOfHeaders > nt->OptionalHeader.SizeOfImage)
            return false;
        ntHeaders = nt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint32_t* FindSilentPatchBindingStorage(HMODULE module) {
    IMAGE_NT_HEADERS32* nt = nullptr;
    if (!ReadImageHeaders(module, nt))
        return nullptr;

    auto* base = reinterpret_cast<std::uint8_t*>(module);
    __try {
        const std::size_t imageSize = nt->OptionalHeader.SizeOfImage;
        const std::size_t headerSize = nt->OptionalHeader.SizeOfHeaders;
        const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
        const auto sectionOffset = reinterpret_cast<std::uintptr_t>(section) - reinterpret_cast<std::uintptr_t>(base);
        if (sectionOffset >= headerSize || nt->FileHeader.NumberOfSections >
            (headerSize - sectionOffset) / sizeof(*section))
            return nullptr;

        std::uint32_t* match = nullptr;
        unsigned matches = 0u;
        for (unsigned sectionIndex = 0; sectionIndex < nt->FileHeader.NumberOfSections; ++sectionIndex, ++section) {
            if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0)
                continue;
            const std::size_t sectionStart = section->VirtualAddress;
            const std::size_t sectionSize = section->Misc.VirtualSize;
            if (sectionStart >= imageSize || sectionSize < kBindingLoadPatternSize)
                continue;
            const std::size_t scanSize = (sectionSize < imageSize - sectionStart) ? sectionSize : imageSize - sectionStart;
            if (scanSize < kBindingLoadPatternSize) continue;
            const auto* code = base + sectionStart;
            for (std::size_t offset = 0; offset <= scanSize - kBindingLoadPatternSize; ++offset) {
                if (!MatchesBindingLoad(code + offset))
                    continue;
                std::uint32_t storageAddress = 0u;
                std::memcpy(&storageAddress, code + offset + 1u, sizeof(storageAddress));
                const auto baseAddress = reinterpret_cast<std::uintptr_t>(base);
                if (storageAddress < baseAddress || storageAddress % alignof(std::uint32_t) != 0
                    || storageAddress - baseAddress >= imageSize
                    || sizeof(storageAddress) > imageSize - (storageAddress - baseAddress))
                    continue;
                auto* candidate = reinterpret_cast<std::uint32_t*>(storageAddress);
                MEMORY_BASIC_INFORMATION page{};
                if (VirtualQuery(candidate, &page, sizeof(page)) != sizeof(page) || page.State != MEM_COMMIT
                    || page.AllocationBase != module || (page.Protect & PAGE_GUARD) != 0)
                    continue;
                const auto pageOffset = storageAddress - reinterpret_cast<std::uintptr_t>(page.BaseAddress);
                if (pageOffset >= page.RegionSize || sizeof(storageAddress) > page.RegionSize - pageOffset)
                    continue;
                const DWORD writableProtection = page.Protect & 0xFFu;
                if (writableProtection != PAGE_READWRITE && writableProtection != PAGE_WRITECOPY &&
                    writableProtection != PAGE_EXECUTE_READWRITE && writableProtection != PAGE_EXECUTE_WRITECOPY)
                    continue;
                match = candidate;
                if (++matches > 1u) return nullptr; // Require an unambiguous binding.
            }
        }
        return matches == 1u ? match : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool StabilizeSilentPatchBinding(std::uint32_t* bindingStorage) {
    // FindSilentPatchBindingStorage already required writable, aligned storage.
    // Use CAS rather than replacing a binding that another mod changed since the scan.
    const auto stableOperandAddress = reinterpret_cast<std::uintptr_t>(&g_stableFrontEndOperand);
    static_assert(sizeof(stableOperandAddress) == sizeof(*bindingStorage), "OrcOutFit targets x86 only");
    __try {
        const auto previous = static_cast<std::uint32_t>(InterlockedCompareExchange(
            reinterpret_cast<volatile LONG*>(bindingStorage), static_cast<LONG>(stableOperandAddress),
            static_cast<LONG>(kOrcGtaFrontEndOperandAddress)));
        return previous == kOrcGtaFrontEndOperandAddress || previous == stableOperandAddress;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace

bool OrcSilentPatchCompatPoll() {
    if (g_state != CompatState::Polling)
        return false;
    ++g_pollCount;

    const auto gtaOpcode = *reinterpret_cast<volatile std::uint8_t*>(kOrcGtaFrontEndInstructionAddress);
    HMODULE silentPatch = GetModuleHandleA("SilentPatchSA.asi");
    if (!silentPatch) {
        if (g_pollCount >= kMaxStartupPolls)
            g_state = CompatState::Complete;
        return g_state == CompatState::Polling;
    }

    const auto shapeAction =
        OrcSelectSilentPatchFrontEndBindingAction(gtaOpcode, kOrcGtaFrontEndOperandAddress);
    if (shapeAction == OrcSilentPatchFrontEndBindingAction::None) {
        if (g_pollCount >= kMaxStartupPolls)
            g_state = CompatState::Complete;
        return g_state == CompatState::Polling;
    }
    if (shapeAction == OrcSilentPatchFrontEndBindingAction::Reject) {
        g_state = CompatState::Failed;
        OrcLogError("SilentPatch cursor compatibility: unsupported opcode 0x%02X at 0x%08X; binding unchanged",
            static_cast<unsigned>(gtaOpcode),
            kOrcGtaFrontEndInstructionAddress);
        return false;
    }

    std::uint32_t* bindingStorage = FindSilentPatchBindingStorage(silentPatch);
    if (!bindingStorage) {
        if (gtaOpcode == 0xE8u) {
            g_state = CompatState::Failed;
            OrcLogError("SilentPatch cursor compatibility: inline hook at 0x%08X detected, binding signature not found",
                kOrcGtaFrontEndInstructionAddress);
        } else if (g_pollCount >= kMaxStartupPolls) {
            g_state = CompatState::Complete;
        }
        return g_state == CompatState::Polling;
    }

    std::uint32_t operandAddress = 0;
    __try {
        operandAddress = *bindingStorage;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_state = CompatState::Failed;
        return false;
    }
    switch (OrcSelectSilentPatchFrontEndBindingAction(gtaOpcode, operandAddress)) {
    case OrcSilentPatchFrontEndBindingAction::None:
        if (operandAddress != kOrcGtaFrontEndOperandAddress || g_pollCount >= kMaxStartupPolls)
            g_state = CompatState::Complete;
        return g_state == CompatState::Polling;
    case OrcSilentPatchFrontEndBindingAction::Reject:
        // The opcode shape was checked above; keep this branch for an exhaustive enum switch.
        g_state = CompatState::Failed;
        return false;
    case OrcSilentPatchFrontEndBindingAction::Stabilize:
        break;
    }

    if (!StabilizeSilentPatchBinding(bindingStorage)) {
        g_state = CompatState::Failed;
        OrcLogError("SilentPatch cursor compatibility: frontend binding changed or became inaccessible");
        return false;
    }

    std::uint32_t displacement = 0u;
    std::memcpy(&displacement,
        reinterpret_cast<const void*>(kOrcGtaFrontEndOperandAddress),
        sizeof(displacement));
    g_state = CompatState::Complete;
    OrcLogInfo("SilentPatch cursor compatibility: stabilized frontend binding; inline CALL target=0x%08X",
        OrcDecodeX86RelativeCallTarget(kOrcGtaFrontEndInstructionAddress, displacement));
    return false;
}
