#pragma once

namespace samp_bridge {

using ToggleCallback = void(*)();

// Tries to detect SA:MP and install command hook once.
// Safe to call every frame.
void Poll(ToggleCallback onToggle);
void SetToggleCommand(const char* command);

bool IsSampPresent();
// Известная samp.dll (entry point из списка): чат, ники, SetCursorMode. Иначе — как одиночка.
bool IsSampBuildKnown();
bool IsCommandHookReady();
const char* GetVersionName();
bool GetPedNickname(const void* gtaPed, char* outName, int outNameLen, bool* isLocal);
/// Локальный игрок SA:MP, в т.ч. второй `CPed*` при `Fire` (когда `idFind` не находит пулевой id).
bool IsLocalPlayerGtaPed(const void* gtaPed);

// A native window can own mode 2 just like the overlay, or temporarily use mode 0.
bool IsSampInputBusy();
enum class CursorRequest { Acquire, KeepExisting, Release, YieldToPanel };
bool SyncSampOverlayCursor(CursorRequest request);
void RefreshSampOverlayCursorAfterReset();

// Disable and remove only the bridge command hook (safe to call multiple times).
void Shutdown();

} // namespace samp_bridge

