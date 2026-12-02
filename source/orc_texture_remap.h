#pragma once

#include "CPed.h"

void OrcTextureRemapInstallHooks();
void OrcTextureRemapOnGameProcess();
void OrcTextureRemapRefreshAdditionalTxds();
void OrcTextureRemapInvalidateStates();
void OrcTextureRemapOnPedSetModel(CPed* ped, int model);
// Pair each Apply call with RestoreAfter, even when the current draw needs no swaps.
void OrcTextureRemapApplyBefore(CPed* ped);
void OrcTextureRemapRestoreAfter();
void OrcTextureRemapRestoreAll();
void OrcTextureRemapClearRuntimeState();
