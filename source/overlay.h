#pragma once

namespace overlay {

using DrawFn = void(*)();

// Called from drawingEvent after the game has reached a drawable frame.
// It installs D3D9 hooks once; actual UI rendering is driven by Present/EndScene.
void Init();
void DrawFrame();    // Synchronize input ownership on the game thread.
void Shutdown();

bool IsOpen();
void SetOpen(bool);
void Toggle();
void SetToggleVirtualKey(int vk);
// Assign a single key via the game window messages, before normal hotkey routing.
bool BeginActivationKeyCapture();
void CancelActivationKeyCapture();
bool IsActivationKeyCaptureActive();
int TakeCapturedActivationKey();
void SetHotkeyEnabled(bool enabled);
float GetCurrentUiScale();
float GetCurrentUiAutoScale();

void SetDrawCallback(DrawFn);

// Called by Events::d3dResetEvent to rebuild DX9 objects on lost device.
void OnResetBefore();
void OnResetAfter();

} // namespace overlay
