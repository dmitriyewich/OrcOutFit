#include "orc_ui.h"

#include "orc_ui_bones.h"
#include "orc_ui_shared.h"
#include "orc_weapons_ui.h"

#include "orc_app.h"
#include "orc_locale.h"

#include "overlay.h"
#include "samp_bridge.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "eWeaponType.h"
#include "ePedType.h"
#include "eModelID.h"
#include "CWeaponInfo.h"
#include "common.h"
#include "CPed.h"
#include "CPlayerPed.h"

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

void OrcUiPedSkinListLabel(char* buf, size_t bufChars, const char* dffName, int modelId) {
    const char* format = modelId == MODEL_PLAYER ? OrcText(OrcTextId::CjSkinLabelFormat) : "%s [%d]";
    _snprintf_s(buf, bufChars, _TRUNCATE, format, dffName && dffName[0] ? dffName : "?", modelId);
}

static const char* T(OrcTextId id) {
    return OrcText(id);
}

bool OrcUiBeginTabItem(OrcTextId id, bool scrollContent) {
    char label[128];
    _snprintf_s(label, _TRUNCATE, "%s###tab_%u", T(id), static_cast<unsigned>(id));
    if (!ImGui::BeginTabItem(label))
        return false;
    if (!scrollContent || ImGui::BeginChild("##tab_content"))
        return true;
    ImGui::EndChild();
    ImGui::EndTabItem();
    return false;
}

void OrcUiEndTabItem(bool scrollContent) {
    if (scrollContent)
        ImGui::EndChild();
    ImGui::EndTabItem();
}

void OrcUiTextDisabledWrapped(const char* text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
}

static float UiLayoutScale() {
    const float scale = overlay::GetCurrentUiScale();
    if (!std::isfinite(scale) || scale <= 0.0f)
        return 1.0f;
    return std::max(0.70f, scale);
}

float OrcUiScaled(float value) {
    return value * UiLayoutScale();
}

static float UiControlWidth(float avail) {
    const float minWidth = OrcUiScaled(138.0f);
    const float maxWidth = OrcUiScaled(240.0f);
    return std::min(avail * 0.58f, std::clamp(avail * 0.48f, minWidth, maxWidth));
}

static float UiEdgeGutter() {
    return std::max(4.0f, OrcUiScaled(6.0f));
}

static float UiContentWidth() {
    return std::max(1.0f, ImGui::GetContentRegionAvail().x - UiEdgeGutter());
}

bool OrcUiButtonFullWidth(const char* label) {
    return ImGui::Button(label, ImVec2(UiContentWidth(), 0.0f));
}

static bool SelectCurrentPedSkinIndex(const std::vector<std::pair<std::string, int>>& pedSkins, int* index) {
    if (!index || pedSkins.empty())
        return false;
    CPlayerPed* ped = FindPlayerPed(0);
    const std::string current = ped ? GetPedStdSkinDffName(ped) : std::string{};
    if (current.empty())
        return false;
    const std::string currentLower = OrcUiLowerAscii(current);
    for (int i = 0; i < (int)pedSkins.size(); ++i) {
        if (OrcUiLowerAscii(pedSkins[(size_t)i].first) == currentLower) {
            if (*index == i)
                return false;
            *index = i;
            return true;
        }
    }
    return false;
}

bool OrcUiPedSkinPickerRowWithMySkin(const char* id,
    const char* labelText,
    const std::vector<std::pair<std::string, int>>& pedSkins,
    int* index) {
    if (!index || pedSkins.empty())
        return false;
    if (*index < 0 || *index >= (int)pedSkins.size())
        *index = 0;

    bool changed = false;
    ImGui::PushID(id);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float avail = UiContentWidth();
    const float spacing = style.ItemSpacing.x;
    const char* mySkinLbl = OrcText(OrcTextId::MySkin);
    const float buttonIdealW =
        std::min(OrcUiScaled(92.0f), std::max(OrcUiScaled(72.0f), ImGui::CalcTextSize(mySkinLbl).x + style.FramePadding.x * 2.0f));
    float comboW = UiControlWidth(avail);
    float buttonW = buttonIdealW;
    float labelW = std::max(1.0f, avail - comboW - buttonW - spacing * 2.0f);
    if (labelW + buttonW + comboW + spacing * 2.0f > avail) {
        const float contentW = std::max(1.0f, avail - spacing * 2.0f);
        labelW = std::max(1.0f, contentW * 0.36f);
        buttonW = std::min(buttonIdealW, std::max(OrcUiScaled(54.0f), contentW * 0.23f));
        comboW = std::max(1.0f, contentW - labelW - buttonW);
    }

    if (ImGui::BeginTable("##ped_skin_combo_current", 3, ImGuiTableFlags_NoSavedSettings, ImVec2(avail, 0.0f))) {
        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, labelW);
        ImGui::TableSetupColumn("##mine", ImGuiTableColumnFlags_WidthFixed, buttonW);
        ImGui::TableSetupColumn("##combo", ImGuiTableColumnFlags_WidthStretch, comboW);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        ImGui::TextUnformatted(labelText);
        ImGui::PopTextWrapPos();

        ImGui::TableSetColumnIndex(1);
        if (ImGui::Button(mySkinLbl, ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), 0.0f)))
            changed = SelectCurrentPedSkinIndex(pedSkins, index) || changed;

        ImGui::TableSetColumnIndex(2);
        const auto& cur = pedSkins[(size_t)*index];
        char comboLbl[192];
        OrcUiPedSkinListLabel(comboLbl, sizeof(comboLbl), cur.first.c_str(), cur.second);
        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x));
        if (ImGui::BeginCombo("##value", comboLbl)) {
            CPlayerPed* pl = FindPlayerPed(0);
            const std::string onMe = pl ? OrcUiLowerAscii(GetPedStdSkinDffName(pl)) : std::string{};
            for (int i = 0; i < (int)pedSkins.size(); i++) {
                const bool sel = (i == *index);
                const bool onPlayer = !onMe.empty() && OrcUiLowerAscii(pedSkins[(size_t)i].first) == onMe;
                char rowLbl[192];
                OrcUiPedSkinListLabel(rowLbl, sizeof(rowLbl), pedSkins[(size_t)i].first.c_str(), pedSkins[(size_t)i].second);
                if (ImGui::Selectable(rowLbl, sel)) {
                    if (*index != i) {
                        *index = i;
                        changed = true;
                    }
                }
                if (onPlayer) {
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImVec2 mn = ImGui::GetItemRectMin();
                    const ImVec2 mx = ImGui::GetItemRectMax();
                    dl->AddRectFilled(mn, ImVec2(mn.x + OrcUiScaled(3.0f), mx.y), IM_COL32(60, 200, 120, 200), 0.0f);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
    return changed;
}

static bool UiPedSkinComboWithMySkin(const char* id,
    const char* label,
    const std::vector<std::pair<std::string, int>>& pedSkins,
    int* index) {
    return OrcUiPedSkinPickerRowWithMySkin(id, label, pedSkins, index);
}

static bool OrcUiBeginControlRowEx(const char* id, const char* label, float* outControlWidth = nullptr) {
    ImGui::PushID(id);
    const float avail = UiContentWidth();
    const float controlW = UiControlWidth(avail);
    const float labelW = std::max(1.0f, avail - controlW);

    if (!ImGui::BeginTable("##control_row", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings, ImVec2(avail, 0.0f))) {
        ImGui::PopID();
        return false;
    }
    ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, labelW);
    ImGui::TableSetupColumn("##control", ImGuiTableColumnFlags_WidthStretch, controlW);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    ImGui::TableSetColumnIndex(1);
    const float innerControlW = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    if (outControlWidth)
        *outControlWidth = innerControlW;
    ImGui::SetNextItemWidth(innerControlW);
    return true;
}

bool OrcUiBeginControlRow(const char* id, const char* label) {
    return OrcUiBeginControlRowEx(id, label, nullptr);
}

void OrcUiEndControlRow() {
    ImGui::EndTable();
    ImGui::PopID();
}

static void UiBeginWideControl(const char* id, const char* label) {
    ImGui::PushID(id);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + UiContentWidth());
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    ImGui::SetNextItemWidth(UiContentWidth());
}

static void UiEndWideControl() {
    ImGui::PopID();
}

bool OrcUiCheckbox(const char* id, const char* label, bool* value) {
    if (!OrcUiBeginControlRow(id, label))
        return false;
    const bool changed = ImGui::Checkbox("##value", value);
    OrcUiEndControlRow();
    return changed;
}

static bool UiRadioButton(const char* id, const char* label, bool active) {
    if (!OrcUiBeginControlRow(id, label))
        return false;
    const bool changed = ImGui::RadioButton("##value", active);
    OrcUiEndControlRow();
    return changed;
}

static bool UiInputText(const char* id, const char* label, char* buffer, size_t bufferSize, int& activeFrame) {
    if (!OrcUiBeginControlRow(id, label))
        return false;
    const bool changed = ImGui::InputText("##value", buffer, bufferSize);
    activeFrame = ImGui::IsItemActive() ? ImGui::GetFrameCount() : -1;
    OrcUiEndControlRow();
    return changed;
}

static bool UiActivationKey() {
    const std::string popup = std::string(T(OrcTextId::ToggleKeyCaptureTitle)) + "###activation_key_capture";
    float controlW = 0.0f;
    if (OrcUiBeginControlRowEx("actkey", T(OrcTextId::ToggleKey), &controlW)) {
        const std::string keyLabel = OrcActivationKeyName(g_activationVk);
        const bool clicked = ImGui::Button(keyLabel.c_str(), ImVec2(controlW, 0.0f));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::BeginTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
            ImGui::TextUnformatted(T(OrcTextId::ToggleKeyHelp));
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        OrcUiEndControlRow();
        if (clicked && overlay::BeginActivationKeyCapture())
            ImGui::OpenPopup(popup.c_str());
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(popup.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        overlay::CancelActivationKeyCapture();
        return false;
    }

    int nextVk = 0;
    if (overlay::IsActivationKeyCaptureActive()) {
        nextVk = overlay::TakeCapturedActivationKey();
        if (!nextVk) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + OrcUiScaled(280.0f));
            ImGui::TextUnformatted(T(OrcTextId::ToggleKeyCapturePrompt));
            ImGui::PopTextWrapPos();
            if (ImGui::Button(T(OrcTextId::ToggleKeyReset)))
                nextVk = VK_F7;
            ImGui::SameLine();
            if (ImGui::Button(T(OrcTextId::ToggleKeyCancel)))
                overlay::CancelActivationKeyCapture();
        }
    }
    if (nextVk || !overlay::IsActivationKeyCaptureActive()) {
        overlay::CancelActivationKeyCapture();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();

    if (!nextVk || nextVk == g_activationVk)
        return false;
    OrcLogInfo("ui: activation key changed vk=%d -> %d", g_activationVk, nextVk);
    g_activationVk = nextVk;
    RefreshActivationRouting();
    return true;
}

static bool UiInputTextWithHint(const char* id, const char* label, const char* hint, char* buffer, size_t bufferSize, ImGuiInputTextFlags flags = 0) {
    if (!OrcUiBeginControlRow(id, label))
        return false;
    const bool changed = ImGui::InputTextWithHint("##value", hint, buffer, bufferSize, flags);
    OrcUiEndControlRow();
    return changed;
}

bool OrcUiInputInt(const char* id, const char* label, int* value, int step, int stepFast, ImGuiInputTextFlags flags) {
    if (!OrcUiBeginControlRow(id, label))
        return false;
    const bool changed = ImGui::InputInt("##value", value, step, stepFast, flags);
    OrcUiEndControlRow();
    return changed;
}

void OrcUiWriteFeedback::Report(bool ok) {
    Report(ok ? OrcTextId::FileWriteSucceeded : OrcTextId::FileWriteFailed);
}

void OrcUiWriteFeedback::Report(OrcTextId message) {
    message_ = message;
    showUntil_ = ImGui::GetTime() + 4.0;
}

void OrcUiWriteFeedback::Draw() const {
    if (ImGui::GetTime() < showUntil_)
        ImGui::TextWrapped("%s", T(message_));
}

static void OrcUiDrawMainIniStatus() {
    const OrcMainIniSaveStatus status = OrcGetMainIniSaveStatus();
    const OrcTextId id = status == OrcMainIniSaveStatus::Error ? OrcTextId::MainIniAutosaveError
        : status == OrcMainIniSaveStatus::Pending ? OrcTextId::MainIniAutosavePending : OrcTextId::MainIniAutosave;
    ImGui::TextWrapped("%s", T(id));
}

static bool OrcUiComboTrace012(const char* rowId, OrcTextId labelId, int* value) {
    const OrcTextId optIds[] = { OrcTextId::TraceLevelCombo0, OrcTextId::TraceLevelCombo1, OrcTextId::TraceLevelCombo2 };
    int v = *value;
    if (v < 0)
        v = 0;
    if (v > 2)
        v = 2;
    if (!OrcUiBeginControlRow(rowId, T(labelId)))
        return false;
    bool changed = false;
    if (ImGui::BeginCombo("##value", T(optIds[v]))) {
        for (int i = 0; i < 3; ++i) {
            if (ImGui::Selectable(T(optIds[i]), v == i)) {
                if (v != i) {
                    v = i;
                    changed = true;
                }
            }
        }
        ImGui::EndCombo();
    }
    OrcUiEndControlRow();
    if (changed) {
        *value = v;
        SaveMainIni();
    }
    return changed;
}

static bool OrcUiComboRandomPickMode(const char* rowId, int* value) {
    const OrcTextId optIds[] = {
        OrcTextId::RandomPickModeRandom,
        OrcTextId::RandomPickModeSequential,
        OrcTextId::RandomPickModeNoRepeat
    };
    int v = *value;
    if (v < ORC_RANDOM_PICK_RANDOM || v > ORC_RANDOM_PICK_RANDOM_NO_REPEAT)
        v = ORC_RANDOM_PICK_RANDOM;
    if (!OrcUiBeginControlRow(rowId, T(OrcTextId::RandomPickMode)))
        return false;
    bool changed = false;
    if (ImGui::BeginCombo("##value", T(optIds[v]))) {
        for (int i = ORC_RANDOM_PICK_RANDOM; i <= ORC_RANDOM_PICK_RANDOM_NO_REPEAT; ++i) {
            if (ImGui::Selectable(T(optIds[i]), v == i)) {
                if (v != i) {
                    v = i;
                    changed = true;
                }
            }
        }
        ImGui::EndCombo();
    }
    OrcUiEndControlRow();
    if (changed)
        *value = v;
    return changed;
}

static bool UiSliderFloat(const char* id, const char* label, float* value, float minValue, float maxValue, const char* format, ImGuiSliderFlags flags = 0) {
    UiBeginWideControl(id, label);
    const float previous = *value;
    const bool changed = ImGui::SliderFloat("##value", value, minValue, maxValue, format,
        flags | ImGuiSliderFlags_AlwaysClamp);
    UiEndWideControl();
    if (changed && !std::isfinite(*value)) {
        *value = previous;
        return false;
    }
    return changed;
}

static bool UiSliderInt(const char* id, const char* label, int* value, int minValue, int maxValue, const char* format, ImGuiSliderFlags flags = 0) {
    UiBeginWideControl(id, label);
    const bool changed = ImGui::SliderInt("##value", value, minValue, maxValue, format, flags | ImGuiSliderFlags_AlwaysClamp);
    UiEndWideControl();
    return changed;
}

bool OrcUiDragFloat(const char* id, const char* label, float* value, float speed, float minValue, float maxValue, const char* format) {
    UiBeginWideControl(id, label);
    const float previous = *value;
    const bool changed = ImGui::DragFloat("##value", value, speed, minValue, maxValue, format,
        ImGuiSliderFlags_AlwaysClamp);
    UiEndWideControl();
    if (changed && !std::isfinite(*value)) {
        *value = previous;
        return false;
    }
    return changed;
}

static bool UiDragFloat3(const char* id, const char* label, float* values, float speed, float minValue, float maxValue, const char* format) {
    UiBeginWideControl(id, label);
    const float previous[3] = {values[0], values[1], values[2]};
    const bool changed = ImGui::DragFloat3("##value", values, speed, minValue, maxValue, format,
        ImGuiSliderFlags_AlwaysClamp);
    UiEndWideControl();
    if (changed && (!std::isfinite(values[0]) || !std::isfinite(values[1]) || !std::isfinite(values[2]))) {
        std::copy(previous, previous + 3, values);
        return false;
    }
    return changed;
}

static bool UiButtonTextFits(const char* label, float width) {
    const ImGuiStyle& style = ImGui::GetStyle();
    return ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f <= width;
}

void OrcUiButtonPair(const char* first, const char* second, bool* firstClicked, bool* secondClicked) {
    *firstClicked = false;
    *secondClicked = false;

    const ImGuiStyle& style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.x;
    const float avail = UiContentWidth();
    const float halfWidth = (avail - spacing) * 0.5f;
    const bool fitsInline = UiButtonTextFits(first, halfWidth) && UiButtonTextFits(second, halfWidth);

    if (fitsInline) {
        if (ImGui::Button(first, ImVec2(halfWidth, 0.0f)))
            *firstClicked = true;
        ImGui::SameLine();
        if (ImGui::Button(second, ImVec2(halfWidth, 0.0f)))
            *secondClicked = true;
        return;
    }

    if (OrcUiButtonFullWidth(first))
        *firstClicked = true;
    if (OrcUiButtonFullWidth(second))
        *secondClicked = true;
}

static constexpr float kMainWindowMargin = 12.0f;
static bool g_mainWindowInitialized = false;
static ImVec2 g_mainWindowPos(60.0f, 40.0f);
static ImVec2 g_mainWindowSize(410.0f, 680.0f);
static float g_mainWindowAppliedScale = 1.0f;
static bool g_mainWindowApplyRect = true;

static void GetMainWindowLimits(const ImVec2& displaySize, float scale, ImVec2& minSize, ImVec2& maxSize) {
    const float margin = kMainWindowMargin * scale;
    maxSize.x = std::max(1.0f, displaySize.x - margin * 2.0f);
    maxSize.y = std::max(1.0f, displaySize.y - margin * 2.0f);
    minSize.x = std::min(340.0f * scale, maxSize.x);
    minSize.y = std::min(520.0f * scale, maxSize.y);
}

static void ClampMainWindowRect(const ImVec2& displaySize, ImVec2& position, ImVec2& size, float scale) {
    if (displaySize.x <= 0.0f || displaySize.y <= 0.0f)
        return;

    ImVec2 minSize;
    ImVec2 maxSize;
    GetMainWindowLimits(displaySize, scale, minSize, maxSize);

    size.x = std::min(maxSize.x, std::max(minSize.x, size.x));
    size.y = std::min(maxSize.y, std::max(minSize.y, size.y));

    const float margin = kMainWindowMargin * scale;
    const float maxX = displaySize.x - size.x - margin;
    if (maxX >= margin) {
        position.x = std::min(maxX, std::max(margin, position.x));
    } else {
        position.x = std::max(0.0f, (displaySize.x - size.x) * 0.5f);
    }

    const float maxY = displaySize.y - size.y - margin;
    if (maxY >= margin) {
        position.y = std::min(maxY, std::max(margin, position.y));
    } else {
        position.y = std::max(0.0f, (displaySize.y - size.y) * 0.5f);
    }
}

static bool UiVec2Changed(const ImVec2& before, const ImVec2& after, float epsilon = 0.5f) {
    return std::fabs(before.x - after.x) > epsilon || std::fabs(before.y - after.y) > epsilon;
}

static bool ClampActiveMainWindowDrag(const ImVec2& displaySize, ImVec2& position, ImVec2& size, float scale) {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (!context || !context->MovingWindow || displaySize.x <= 0.0f || displaySize.y <= 0.0f)
        return false;

    ImGuiWindow* movingWindow = context->MovingWindow->RootWindow ? context->MovingWindow->RootWindow : context->MovingWindow;
    if (!movingWindow || context->ActiveId != movingWindow->MoveId || !context->IO.MouseDown[ImGuiMouseButton_Left])
        return false;
    if (!movingWindow->Name || std::strcmp(movingWindow->Name, T(OrcTextId::WindowTitle)) != 0)
        return false;

    ImVec2 targetPos(
        context->IO.MousePos.x - context->ActiveIdClickOffset.x,
        context->IO.MousePos.y - context->ActiveIdClickOffset.y);
    ImVec2 targetSize = movingWindow->SizeFull;
    if (targetSize.x <= 0.0f || targetSize.y <= 0.0f)
        targetSize = size;

    ClampMainWindowRect(displaySize, targetPos, targetSize, scale);
    position = targetPos;
    size = targetSize;
    return true;
}

std::string OrcUiLowerAscii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

static bool OrcUiMatchesAsciiFilter(const std::string& value, const char* filter) {
    if (!filter || !filter[0])
        return true;
    return OrcUiLowerAscii(value).find(OrcUiLowerAscii(filter)) != std::string::npos;
}

static int OrcUiFindCustomSkinIndexByName(const char* name) {
    if (!name || !name[0])
        return -1;
    const std::string want = OrcUiLowerAscii(name);
    for (int i = 0; i < (int)g_customSkins.size(); ++i) {
        if (OrcUiLowerAscii(g_customSkins[(size_t)i].name) == want)
            return i;
    }
    return -1;
}

static int OrcUiFindPedSkinIndexByModelId(const std::vector<std::pair<std::string, int>>& pedSkins, int modelId) {
    if (modelId < 0)
        return -1;
    for (int i = 0; i < (int)pedSkins.size(); ++i) {
        if (pedSkins[(size_t)i].second == modelId)
            return i;
    }
    return -1;
}

static bool OrcUiPedSkinMatchesFilter(const std::pair<std::string, int>& skin, const char* filter) {
    if (!filter || !filter[0])
        return true;
    char label[192];
    OrcUiPedSkinListLabel(label, sizeof(label), skin.first.c_str(), skin.second);
    return OrcUiMatchesAsciiFilter(label, filter);
}

static void OrcUiFocusSelectedComboRow(bool selected, bool popupAppearing) {
    if (!selected || !popupAppearing)
        return;
    ImGui::SetItemDefaultFocus();
    ImGui::SetScrollHereY(0.5f);
}

int g_uiCustomIdx = 0;

int g_uiSkinIdx = 0;
int g_uiSkinEditIdx = -1;
static char g_uiSkinNickBuf[512] = {};
static char g_uiCustomSkinSearchBuf[128] = {};
static char g_uiTextureNickBuf[512] = {};

static int g_uiObjSkinListIdx = 0;
static CustomObjectSkinParams g_uiObjParams{};
static bool g_uiObjParamsLoaded = false;
static std::string g_uiObjParamsDff;
static std::string g_uiObjParamsPath;
static int g_uiStdObjectModelId = 0;
static int g_uiStdObjectIdx = 0;
static int g_uiStdObjectSkinListIdx = 0;
static CustomObjectSkinParams g_uiStdObjParams{};
static bool g_uiStdObjParamsLoaded = false;
static std::string g_uiStdObjParamsDff;
static int g_uiStdObjParamsModel = -1;
static int g_uiStdObjParamsSlot = -1;
static StandardObjectAddResult g_uiStdObjectAddResult = StandardObjectAddResult::Success;

static int g_uiStdSkinListIdx = 0;
int g_uiStdSkinEditModelId = -1;
static char g_uiStdSkinNickBuf[512] = {};
static char g_uiStdSkinSearchBuf[128] = {};

static void WeaponFilterEditorParams(CustomObjectSkinParams& obj) {
    ImGui::Separator();
    ImGui::TextUnformatted(T(OrcTextId::WeaponCondition));
    ImGui::TextWrapped("%s", T(OrcTextId::WeaponConditionHint));

    const bool any = !obj.weaponRequireAll;
    if (UiRadioButton("obj_weapon_any", T(OrcTextId::AnySelectedWeapon), any)) obj.weaponRequireAll = false;
    if (UiRadioButton("obj_weapon_all", T(OrcTextId::AllSelectedWeapons), !any)) obj.weaponRequireAll = true;

    OrcUiCheckbox("obj_hide_weapons", T(OrcTextId::HideSelectedWeapons), &obj.hideSelectedWeapons);

    const float childH = OrcUiScaled(140.0f);
    if (ImGui::BeginChild("##obj_weapon_filter_list", ImVec2(UiContentWidth(), childH), true)) {
        for (int wt : g_availableWeaponTypes) {
            if (wt <= 0 || wt >= (int)g_cfg.size()) continue;
            if (!g_cfg[wt].name) continue;
            bool sel = std::find(obj.weaponTypes.begin(), obj.weaponTypes.end(), wt) != obj.weaponTypes.end();
            char lbl[96];
            _snprintf_s(lbl, _TRUNCATE, "%s [%d]", g_cfg[wt].name, wt);
            ImGui::PushID(wt);
            const bool changed = OrcUiCheckbox("weapon_filter", lbl, &sel);
            ImGui::PopID();
            if (changed) {
                if (sel) {
                    if (std::find(obj.weaponTypes.begin(), obj.weaponTypes.end(), wt) == obj.weaponTypes.end())
                        obj.weaponTypes.push_back(wt);
                } else {
                    obj.weaponTypes.erase(std::remove(obj.weaponTypes.begin(), obj.weaponTypes.end(), wt), obj.weaponTypes.end());
                }
            }
        }
    }
    ImGui::EndChild();

    if (OrcUiButtonFullWidth(T(OrcTextId::ClearWeaponSelection))) {
        obj.weaponTypes.clear();
    }
}

static bool RebindLoadedObjectSkin(const std::vector<std::pair<std::string, int>>& skins,
    const std::string& loadedDff, int& index) {
    if (loadedDff.empty())
        return false;
    const auto it = std::find_if(skins.begin(), skins.end(), [&](const auto& skin) {
        return _stricmp(skin.first.c_str(), loadedDff.c_str()) == 0;
    });
    if (it == skins.end())
        return false;
    index = static_cast<int>(it - skins.begin());
    return true;
}

void OrcUiMarkObjectEditorsStale() {
    g_uiObjParamsLoaded = false;
    g_uiStdObjParamsLoaded = false;
}

// Переключатель языка ru/en во вкладке «Настройки».
static void OrcUiLanguageSelector(const char* id) {
    const OrcUiLanguage languages[] = { OrcUiLanguage::Russian, OrcUiLanguage::English };
    if (OrcUiBeginControlRow(id, T(OrcTextId::Language))) {
        if (ImGui::BeginCombo("##value", OrcLanguageDisplayName(g_orcUiLanguage))) {
            for (OrcUiLanguage language : languages) {
                const bool selected = language == g_orcUiLanguage;
                if (ImGui::Selectable(OrcLanguageDisplayName(language), selected)) {
                    g_orcUiLanguage = language;
                    SaveMainIni();
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        OrcUiEndControlRow();
    }
}

void OrcUiDraw() {
    g_livePreviewObjectActive = false;
    g_livePreviewStandardObjectActive = false;
    g_livePreviewWeaponsActive = false;
    g_livePreviewHeldActive = false;
    g_livePreviewHeldCustomForceActive = false;
    g_livePreviewHeldBaseForceVanilla = false;

    ImGuiIO& io = ImGui::GetIO();
    const float uiScale = UiLayoutScale();
    ImVec2 minSize;
    ImVec2 maxSize;
    GetMainWindowLimits(io.DisplaySize, uiScale, minSize, maxSize);
    bool applyWindowRect = g_mainWindowApplyRect;
    if (io.DisplaySize.x > 0.0f && io.DisplaySize.y > 0.0f) {
        if (!g_mainWindowInitialized) {
            const float margin = kMainWindowMargin * uiScale;
            g_mainWindowSize.x = std::min(410.0f * uiScale, maxSize.x);
            g_mainWindowSize.y = std::min(680.0f * uiScale, maxSize.y);
            g_mainWindowPos.x = std::max(margin, io.DisplaySize.x - g_mainWindowSize.x - OrcUiScaled(18.0f));
            g_mainWindowPos.y = std::max(margin, OrcUiScaled(40.0f));
            g_mainWindowInitialized = true;
            g_mainWindowAppliedScale = uiScale;
            applyWindowRect = true;
        } else if (std::fabs(uiScale - g_mainWindowAppliedScale) > 0.001f) {
            const float ratio = uiScale / std::max(g_mainWindowAppliedScale, 0.001f);
            g_mainWindowSize.x *= ratio;
            g_mainWindowSize.y *= ratio;
            g_mainWindowAppliedScale = uiScale;
            applyWindowRect = true;
        }

        const ImVec2 beforeClampPos = g_mainWindowPos;
        const ImVec2 beforeClampSize = g_mainWindowSize;
        ClampMainWindowRect(io.DisplaySize, g_mainWindowPos, g_mainWindowSize, uiScale);
        applyWindowRect = applyWindowRect || UiVec2Changed(beforeClampPos, g_mainWindowPos) || UiVec2Changed(beforeClampSize, g_mainWindowSize);
        if (ClampActiveMainWindowDrag(io.DisplaySize, g_mainWindowPos, g_mainWindowSize, uiScale))
            applyWindowRect = true;
    }

    if (applyWindowRect) {
        ImGui::SetNextWindowPos(g_mainWindowPos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(g_mainWindowSize, ImGuiCond_Always);
        g_mainWindowApplyRect = false;
    }
    ImGui::SetNextWindowSizeConstraints(minSize, maxSize);

    bool open = true;
    const ImGuiWindowFlags wflags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::Begin(T(OrcTextId::WindowTitle), &open, wflags)) {
        const ImVec2 actualPos = ImGui::GetWindowPos();
        const ImVec2 actualSize = ImGui::GetWindowSize();
        g_mainWindowPos = actualPos;
        g_mainWindowSize = actualSize;
        ClampMainWindowRect(io.DisplaySize, g_mainWindowPos, g_mainWindowSize, uiScale);
        g_mainWindowApplyRect = UiVec2Changed(actualPos, g_mainWindowPos) || UiVec2Changed(actualSize, g_mainWindowSize);
        ImGui::End();
        if (!open) overlay::SetOpen(false);
        return;
    }
    const ImVec2 actualPos = ImGui::GetWindowPos();
    const ImVec2 actualSize = ImGui::GetWindowSize();
    g_mainWindowPos = actualPos;
    g_mainWindowSize = actualSize;
    ClampMainWindowRect(io.DisplaySize, g_mainWindowPos, g_mainWindowSize, uiScale);
    g_mainWindowApplyRect = UiVec2Changed(actualPos, g_mainWindowPos) || UiVec2Changed(actualSize, g_mainWindowSize);
    if (!open) {
        ImGui::End();
        overlay::SetOpen(false);
        return;
    }

    if (ImGui::BeginTabBar("OrcOutFitTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {

        // ------------------------------------------------------------------
        // Main
        // ------------------------------------------------------------------
        if (OrcUiBeginTabItem(OrcTextId::TabMain)) {
            OrcUiLanguageSelector("language");
            bool mainChanged = OrcUiCheckbox("plugin_enabled", T(OrcTextId::PluginEnabled), &g_enabled);

            ImGui::Separator();
            ImGui::TextUnformatted(T(OrcTextId::Features));
            mainChanged |= OrcUiCheckbox("render_all_peds_weapons", T(OrcTextId::RenderWeaponsForAllPeds), &g_renderAllPedsWeapons);
            mainChanged |= OrcUiCheckbox("render_all_peds_objects", T(OrcTextId::RenderObjectsForAllPeds), &g_renderAllPedsObjects);
            if (g_renderAllPedsWeapons || g_renderAllPedsObjects) {
                mainChanged |= UiSliderFloat("all_peds_radius", T(OrcTextId::AllPedsRadius), &g_renderAllPedsRadius, 5.0f, 500.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
            }
            mainChanged |= OrcUiCheckbox("consider_weapon_skills", T(OrcTextId::ConsiderWeaponSkills), &g_considerWeaponSkills);
            mainChanged |= OrcUiCheckbox("render_custom_objects", T(OrcTextId::RenderCustomObjects), &g_renderCustomObjects);
            mainChanged |= OrcUiCheckbox("render_standard_objects", T(OrcTextId::RenderStandardObjects), &g_renderStandardObjects);
            mainChanged |= OrcUiCheckbox("skin_mode", T(OrcTextId::SkinMode), &g_skinModeEnabled);
            const bool sampNickUiOff = samp_bridge::IsSampPresent() && !samp_bridge::IsSampBuildKnown();
            if (sampNickUiOff)
                ImGui::TextWrapped("%s", T(OrcTextId::UnsupportedSampNickBinding));
            ImGui::BeginDisabled(sampNickUiOff);
            mainChanged |= OrcUiCheckbox("skin_nick_binding", T(OrcTextId::SkinNickBinding), &g_skinNickMode);
            ImGui::EndDisabled();
            mainChanged |= OrcUiCheckbox("skin_always_selected", T(OrcTextId::SkinAlwaysSelectedForMe), &g_skinLocalPreferSelected);
            ImGui::TextWrapped("%s", T(OrcTextId::SkinAlwaysSelectedHint));
            int logCombo = static_cast<int>(g_orcLogLevel.load(std::memory_order_relaxed));
            const OrcTextId logLabels[] = { OrcTextId::LogOff, OrcTextId::LogErrorsOnly, OrcTextId::LogInfoFull };
            if (logCombo < 0) logCombo = 0;
            if (logCombo > 2) logCombo = 2;
            if (OrcUiBeginControlRow("debug_log", T(OrcTextId::DebugLog))) {
                if (ImGui::BeginCombo("##value", T(logLabels[logCombo]))) {
                    for (int i = 0; i < 3; ++i) {
                        if (ImGui::Selectable(T(logLabels[i]), logCombo == i)) {
                            logCombo = i;
                            g_orcLogLevel = static_cast<OrcLogLevel>(logCombo);
                            SaveMainIni();
                        }
                    }
                    ImGui::EndCombo();
                }
                OrcUiEndControlRow();
            }
            OrcUiTextDisabledWrapped(OrcLogGetPath());

            if (ImGui::CollapsingHeader(T(OrcTextId::UiFeaturesDiagnosticsHeader), ImGuiTreeNodeFlags_None)) {
                ImGui::TextWrapped("%s", T(OrcTextId::UiFeaturesDiagnosticsHint));
                OrcUiComboTrace012("held_weapon_trace", OrcTextId::HeldWeaponTraceUi, &g_heldWeaponTrace);
                bool heldDbg = g_heldPoseDebug;
                if (OrcUiCheckbox("held_pose_debug", T(OrcTextId::HeldPoseDebugUi), &heldDbg)) {
                    g_heldPoseDebug = heldDbg;
                    SaveMainIni();
                }
                int heldMs = g_heldWeaponStatusIntervalMs;
                if (OrcUiInputInt("held_status_ms", T(OrcTextId::HeldWeaponStatusIntervalUi), &heldMs, 500, 1000,
                        ImGuiInputTextFlags_CharsDecimal)) {
                    if (heldMs < 0)
                        heldMs = 0;
                    if (heldMs > 0 && heldMs < 3000 && g_heldWeaponTrace > 0)
                        heldMs = 3000;
                    g_heldWeaponStatusIntervalMs = heldMs;
                    SaveMainIni();
                }
            }

            ImGui::Separator();
            if (mainChanged)
                SaveMainIni();
            OrcUiDrawMainIniStatus();
            ImGui::TextWrapped("%s", g_iniPath);
            ImGui::TextWrapped("%s", OrcFormat(OrcTextId::DataPathFormat, g_gameObjDir).c_str());
            ImGui::TextWrapped("%s", OrcFormat(OrcTextId::WeaponsPathFormat, g_gameWeaponsDir).c_str());
            ImGui::TextWrapped("%s", OrcFormat(OrcTextId::SkinsPathFormat, g_gameSkinDir).c_str());

            OrcUiEndTabItem();
        }

        // ------------------------------------------------------------------
        // Weapons
        // ------------------------------------------------------------------
        if (OrcUiBeginTabItem(OrcTextId::TabWeapons, false)) {
            OrcWeaponsUiDrawWeaponsTab();
            OrcUiEndTabItem(false);
        }

        // ------------------------------------------------------------------
        // Objects
        // ------------------------------------------------------------------
        if (OrcUiBeginTabItem(OrcTextId::TabObjects, false)) {
            if (OrcUiButtonFullWidth(T(OrcTextId::RescanObjects))) {
                DiscoverCustomObjectsAndEnsureIni();
                LoadStandardObjectsFromIni();
                if (g_uiCustomIdx >= (int)g_customObjects.size()) g_uiCustomIdx = 0;
                g_uiObjParamsLoaded = false;
                g_uiStdObjParamsLoaded = false;
            }
            ImGui::Separator();
            if (ImGui::BeginTabBar("OrcOutFitObjectSubTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
                if (OrcUiBeginTabItem(OrcTextId::TabCustomObjects)) {
                    ImGui::TextWrapped("%s", g_gameObjDir);
                    ImGui::Separator();

            if (g_customObjects.empty()) {
                g_livePreviewObjectActive = false;
                g_livePreviewObjectIniPath.clear();
                g_livePreviewObjectSkinDff.clear();
                OrcUiTextDisabledWrapped(T(OrcTextId::NoDffObjectsFolder));
                if (OrcUiButtonFullWidth(T(OrcTextId::Rescan)))
                    DiscoverCustomObjectsAndEnsureIni();
            } else {
                if (g_uiCustomIdx < 0 || g_uiCustomIdx >= (int)g_customObjects.size()) g_uiCustomIdx = 0;

                char oprev[160];
                {
                    const CustomObjectCfg& pickPrev = g_customObjects[(size_t)g_uiCustomIdx];
                    _snprintf_s(oprev, _TRUNCATE, "%s [%d/%d]", pickPrev.name.c_str(), g_uiCustomIdx + 1, (int)g_customObjects.size());
                }
                if (OrcUiBeginControlRow("objpick", T(OrcTextId::Object))) {
                    if (ImGui::BeginCombo("##value", oprev)) {
                        for (int i = 0; i < (int)g_customObjects.size(); i++) {
                            if (ImGui::Selectable(g_customObjects[i].name.c_str(), i == g_uiCustomIdx)) {
                                g_uiCustomIdx = i;
                                g_uiObjParamsLoaded = false;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    OrcUiEndControlRow();
                }

                if (g_uiCustomIdx < 0 || g_uiCustomIdx >= (int)g_customObjects.size()) g_uiCustomIdx = 0;
                auto& obj = g_customObjects[g_uiCustomIdx];

                std::vector<std::pair<std::string, int>> pedSkins;
                OrcCollectPedSkins(pedSkins);
                if (pedSkins.empty()) {
                    g_uiObjParamsLoaded = false;
                    OrcUiTextDisabledWrapped(T(OrcTextId::NoPedModelsInCache));
                } else {
                    if (g_uiObjParamsLoaded &&
                        (g_uiObjParamsPath != obj.iniPath ||
                         !RebindLoadedObjectSkin(pedSkins, g_uiObjParamsDff, g_uiObjSkinListIdx)))
                        g_uiObjParamsLoaded = false;
                    if (g_uiObjSkinListIdx < 0 || g_uiObjSkinListIdx >= (int)pedSkins.size())
                        g_uiObjSkinListIdx = 0;
                    const bool skinChanged = UiPedSkinComboWithMySkin("objskin", T(OrcTextId::PedSkinDffName), pedSkins, &g_uiObjSkinListIdx);
                    if (skinChanged || !g_uiObjParamsLoaded) {
                        const std::string& sdff = pedSkins[(size_t)g_uiObjSkinListIdx].first;
                        g_uiObjParams = {};
                        LoadObjectSkinParamsFromIni(obj.iniPath.c_str(), sdff.c_str(), g_uiObjParams);
                        g_uiObjParamsDff = sdff;
                        g_uiObjParamsPath = obj.iniPath;
                        g_uiObjParamsLoaded = true;
                    }
                }

                OrcUiCheckbox("obj_show", T(OrcTextId::Show), &g_uiObjParams.enabled);

                int bi = OrcUiBoneComboIndex(g_uiObjParams.boneId);
                const OrcUiBoneRow* boneRows = OrcUiBoneRows();
                const char* bonePreview = T(boneRows[bi].label);
                if (OrcUiBeginControlRow("objbone", T(OrcTextId::Bone))) {
                    if (ImGui::BeginCombo("##value", bonePreview)) {
                        for (int i = 0; i < OrcUiBoneRowCount(); i++) {
                            if (ImGui::Selectable(T(boneRows[i].label), i == bi))
                                g_uiObjParams.boneId = boneRows[i].id;
                        }
                        ImGui::EndCombo();
                    }
                    OrcUiEndControlRow();
                }

                OrcUiDragFloat("ox", T(OrcTextId::OffsetX), &g_uiObjParams.x, 0.005f, -2.0f, 2.0f, "%.3f");
                OrcUiDragFloat("oy", T(OrcTextId::OffsetY), &g_uiObjParams.y, 0.005f, -2.0f, 2.0f, "%.3f");
                OrcUiDragFloat("oz", T(OrcTextId::OffsetZ), &g_uiObjParams.z, 0.005f, -2.0f, 2.0f, "%.3f");

                float rxd = g_uiObjParams.rx / D2R, ryd = g_uiObjParams.ry / D2R, rzd = g_uiObjParams.rz / D2R;
                if (OrcUiDragFloat("orx", T(OrcTextId::RotationX), &rxd, 0.5f, -180.0f, 180.0f, "%.1f")) g_uiObjParams.rx = rxd * D2R;
                if (OrcUiDragFloat("ory", T(OrcTextId::RotationY), &ryd, 0.5f, -180.0f, 180.0f, "%.1f")) g_uiObjParams.ry = ryd * D2R;
                if (OrcUiDragFloat("orz", T(OrcTextId::RotationZ), &rzd, 0.5f, -180.0f, 180.0f, "%.1f")) g_uiObjParams.rz = rzd * D2R;

                OrcUiDragFloat("osc", T(OrcTextId::Scale), &g_uiObjParams.scale, 0.01f, 0.05f, 10.0f, "%.3f");
                float scale[] = {g_uiObjParams.scaleX, g_uiObjParams.scaleY, g_uiObjParams.scaleZ};
                if (UiDragFloat3("oscxyz", T(OrcTextId::ScaleXyz), scale, 0.01f, 0.05f, 10.0f, "%.3f")) {
                    g_uiObjParams.scaleX = scale[0];
                    g_uiObjParams.scaleY = scale[1];
                    g_uiObjParams.scaleZ = scale[2];
                }

                WeaponFilterEditorParams(g_uiObjParams);

                ImGui::Separator();
                if (!pedSkins.empty()) {
                    static OrcUiWriteFeedback saveFeedback;
                    if (OrcUiButtonFullWidth(T(OrcTextId::SaveSkinSectionToObjectIni)))
                        saveFeedback.Report(SaveObjectSkinParamsToIni(obj.iniPath.c_str(),
                            pedSkins[(size_t)g_uiObjSkinListIdx].first.c_str(), g_uiObjParams));
                    saveFeedback.Draw();
                }
                if (!pedSkins.empty() &&
                    g_uiObjSkinListIdx >= 0 &&
                    g_uiObjSkinListIdx < (int)pedSkins.size()) {
                    g_livePreviewObjectActive = true;
                    g_livePreviewObjectIniPath = obj.iniPath;
                    g_livePreviewObjectSkinDff = pedSkins[(size_t)g_uiObjSkinListIdx].first;
                    g_livePreviewObjectParams = g_uiObjParams;
                } else {
                    g_livePreviewObjectActive = false;
                    g_livePreviewObjectIniPath.clear();
                    g_livePreviewObjectSkinDff.clear();
                }
            }

                    OrcUiEndTabItem();
                }

                if (OrcUiBeginTabItem(OrcTextId::TabStandardObjects)) {
                    if (OrcUiInputInt("std_object_id", T(OrcTextId::StandardObjectModelId), &g_uiStdObjectModelId, 1, 10, ImGuiInputTextFlags_CharsDecimal))
                        g_uiStdObjectAddResult = StandardObjectAddResult::Success;
                    if (OrcUiButtonFullWidth(T(OrcTextId::AddStandardObject))) {
                        g_uiStdObjectAddResult = AddStandardObjectSlot(g_uiStdObjectModelId);
                        if (g_uiStdObjectAddResult == StandardObjectAddResult::Success) {
                            g_uiStdObjectIdx = (int)g_standardObjects.size() - 1;
                            g_uiStdObjParamsLoaded = false;
                        }
                    }
                    if (g_uiStdObjectAddResult == StandardObjectAddResult::InvalidModel)
                        ImGui::TextWrapped("%s", T(OrcTextId::InvalidStandardObjectModel));
                    else if (g_uiStdObjectAddResult == StandardObjectAddResult::WriteFailed)
                        ImGui::TextWrapped("%s", T(OrcTextId::FileWriteFailed));

                    ImGui::Separator();
                    std::vector<std::pair<std::string, int>> pedSkins;
                    OrcCollectPedSkins(pedSkins);
                    if (g_standardObjects.empty()) {
                        g_livePreviewStandardObjectActive = false;
                        OrcUiTextDisabledWrapped(T(OrcTextId::StandardObjectListEmpty));
                    } else {
                        if (g_uiStdObjectIdx < 0 || g_uiStdObjectIdx >= (int)g_standardObjects.size())
                            g_uiStdObjectIdx = 0;
                        char preview[80];
                        {
                            const StandardObjectSlotCfg& rowPrev = g_standardObjects[(size_t)g_uiStdObjectIdx];
                            _snprintf_s(preview, _TRUNCATE, "%d#%d [%d/%d]",
                                rowPrev.modelId, rowPrev.slot, g_uiStdObjectIdx + 1, (int)g_standardObjects.size());
                        }
                        if (OrcUiBeginControlRow("std_obj_pick", T(OrcTextId::Object))) {
                            if (ImGui::BeginCombo("##value", preview)) {
                                for (int i = 0; i < (int)g_standardObjects.size(); ++i) {
                                    const StandardObjectSlotCfg& row = g_standardObjects[(size_t)i];
                                    char rowLabel[64];
                                    _snprintf_s(rowLabel, _TRUNCATE, "%d#%d", row.modelId, row.slot);
                                    if (ImGui::Selectable(rowLabel, i == g_uiStdObjectIdx)) {
                                        g_uiStdObjectIdx = i;
                                        g_uiStdObjParamsLoaded = false;
                                    }
                                }
                                ImGui::EndCombo();
                            }
                            OrcUiEndControlRow();
                        }

                        if (g_uiStdObjectIdx < 0 || g_uiStdObjectIdx >= (int)g_standardObjects.size())
                            g_uiStdObjectIdx = 0;
                        const StandardObjectSlotCfg& obj = g_standardObjects[(size_t)g_uiStdObjectIdx];

                        if (pedSkins.empty()) {
                            g_uiStdObjParamsLoaded = false;
                            g_livePreviewStandardObjectActive = false;
                            OrcUiTextDisabledWrapped(T(OrcTextId::NoPedModelsInCache));
                        } else {
                            if (g_uiStdObjParamsLoaded &&
                                (g_uiStdObjParamsModel != obj.modelId || g_uiStdObjParamsSlot != obj.slot ||
                                 !RebindLoadedObjectSkin(pedSkins, g_uiStdObjParamsDff, g_uiStdObjectSkinListIdx)))
                                g_uiStdObjParamsLoaded = false;
                            if (g_uiStdObjectSkinListIdx < 0 || g_uiStdObjectSkinListIdx >= (int)pedSkins.size())
                                g_uiStdObjectSkinListIdx = 0;
                            const bool skinChanged = UiPedSkinComboWithMySkin("std_obj_skin", T(OrcTextId::PedSkinDffName), pedSkins, &g_uiStdObjectSkinListIdx);
                            if (skinChanged || !g_uiStdObjParamsLoaded) {
                                const std::string& sdff = pedSkins[(size_t)g_uiStdObjectSkinListIdx].first;
                                g_uiStdObjParams = {};
                                LoadStandardObjectSkinParamsFromIni(obj.modelId, obj.slot, sdff.c_str(), g_uiStdObjParams);
                                g_uiStdObjParamsDff = sdff;
                                g_uiStdObjParamsModel = obj.modelId;
                                g_uiStdObjParamsSlot = obj.slot;
                                g_uiStdObjParamsLoaded = true;
                            }

                            OrcUiCheckbox("std_obj_show", T(OrcTextId::Show), &g_uiStdObjParams.enabled);
                            int bi = OrcUiBoneComboIndex(g_uiStdObjParams.boneId);
                            const OrcUiBoneRow* stdBoneRows = OrcUiBoneRows();
                            const char* bonePreview = T(stdBoneRows[bi].label);
                            if (OrcUiBeginControlRow("std_obj_bone", T(OrcTextId::Bone))) {
                                if (ImGui::BeginCombo("##value", bonePreview)) {
                                    for (int i = 0; i < OrcUiBoneRowCount(); ++i) {
                                        if (ImGui::Selectable(T(stdBoneRows[i].label), i == bi))
                                            g_uiStdObjParams.boneId = stdBoneRows[i].id;
                                    }
                                    ImGui::EndCombo();
                                }
                                OrcUiEndControlRow();
                            }

                            OrcUiDragFloat("std_ox", T(OrcTextId::OffsetX), &g_uiStdObjParams.x, 0.005f, -2.0f, 2.0f, "%.3f");
                            OrcUiDragFloat("std_oy", T(OrcTextId::OffsetY), &g_uiStdObjParams.y, 0.005f, -2.0f, 2.0f, "%.3f");
                            OrcUiDragFloat("std_oz", T(OrcTextId::OffsetZ), &g_uiStdObjParams.z, 0.005f, -2.0f, 2.0f, "%.3f");

                            float rxd = g_uiStdObjParams.rx / D2R, ryd = g_uiStdObjParams.ry / D2R, rzd = g_uiStdObjParams.rz / D2R;
                            if (OrcUiDragFloat("std_orx", T(OrcTextId::RotationX), &rxd, 0.5f, -180.0f, 180.0f, "%.1f")) g_uiStdObjParams.rx = rxd * D2R;
                            if (OrcUiDragFloat("std_ory", T(OrcTextId::RotationY), &ryd, 0.5f, -180.0f, 180.0f, "%.1f")) g_uiStdObjParams.ry = ryd * D2R;
                            if (OrcUiDragFloat("std_orz", T(OrcTextId::RotationZ), &rzd, 0.5f, -180.0f, 180.0f, "%.1f")) g_uiStdObjParams.rz = rzd * D2R;

                            OrcUiDragFloat("std_osc", T(OrcTextId::Scale), &g_uiStdObjParams.scale, 0.01f, 0.05f, 10.0f, "%.3f");
                            float scale[] = {g_uiStdObjParams.scaleX, g_uiStdObjParams.scaleY, g_uiStdObjParams.scaleZ};
                            if (UiDragFloat3("std_oscxyz", T(OrcTextId::ScaleXyz), scale, 0.01f, 0.05f, 10.0f, "%.3f")) {
                                g_uiStdObjParams.scaleX = scale[0];
                                g_uiStdObjParams.scaleY = scale[1];
                                g_uiStdObjParams.scaleZ = scale[2];
                            }

                            WeaponFilterEditorParams(g_uiStdObjParams);

                            ImGui::Separator();
                            static OrcUiWriteFeedback saveFeedback;
                            if (OrcUiButtonFullWidth(T(OrcTextId::SaveStandardObjectSkinSection)))
                                saveFeedback.Report(SaveStandardObjectSkinParamsToIni(obj.modelId, obj.slot,
                                    pedSkins[(size_t)g_uiStdObjectSkinListIdx].first.c_str(), g_uiStdObjParams));
                            saveFeedback.Draw();
                            g_livePreviewStandardObjectActive = true;
                            g_livePreviewStandardObjectModelId = obj.modelId;
                            g_livePreviewStandardObjectSlot = obj.slot;
                            g_livePreviewStandardObjectSkinDff = pedSkins[(size_t)g_uiStdObjectSkinListIdx].first;
                            g_livePreviewStandardObjectParams = g_uiStdObjParams;
                        }

                        static bool removeFailed = false;
                        if (OrcUiButtonFullWidth(T(OrcTextId::RemoveFromList))) {
                            removeFailed = !RemoveStandardObjectSlot((size_t)g_uiStdObjectIdx);
                            if (!removeFailed) {
                                if (g_uiStdObjectIdx >= (int)g_standardObjects.size())
                                    g_uiStdObjectIdx = (int)g_standardObjects.size() - 1;
                                g_uiStdObjParamsLoaded = false;
                                g_livePreviewStandardObjectActive = false;
                            }
                        }
                        if (removeFailed)
                            ImGui::TextWrapped("%s", T(OrcTextId::FileWriteFailed));
                    }

                    OrcUiEndTabItem();
                }

                ImGui::EndTabBar();
            }
            OrcUiEndTabItem(false);
        }

        // ------------------------------------------------------------------
        // Skins
        // ------------------------------------------------------------------
        if (OrcUiBeginTabItem(OrcTextId::TabSkins, false)) {
            if (ImGui::BeginTabBar("OrcOutFitSkinSubTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
                if (OrcUiBeginTabItem(OrcTextId::TabCustomSkins)) {
                    ImGui::TextWrapped("%s", g_gameSkinDir);
                    ImGui::Separator();
                    ImGui::TextWrapped("%s", T(OrcTextId::CustomSkinsHint));

                    const bool usingCustom = g_skinSelectedSource == SKIN_SELECTED_CUSTOM;
                    if (g_customSkins.empty()) {
                        OrcUiTextDisabledWrapped(T(OrcTextId::NoDffSkinsFolder));
                        if (usingCustom && !g_skinSelectedName.empty()) {
                            OrcUiTextDisabledWrapped(OrcFormat(
                                OrcTextId::SavedSkinMissingFormat, g_skinSelectedName.c_str()).c_str());
                        }
                    } else {
                        const int savedCustomIdx = usingCustom && !g_skinSelectedName.empty()
                            ? OrcUiFindCustomSkinIndexByName(g_skinSelectedName.c_str())
                            : -1;
                        if (savedCustomIdx >= 0)
                            g_uiSkinIdx = savedCustomIdx;
                        if (g_uiSkinIdx < 0 || g_uiSkinIdx >= (int)g_customSkins.size()) g_uiSkinIdx = 0;

                        UiInputTextWithHint(
                            "skin_search",
                            T(OrcTextId::SkinSearch),
                            T(OrcTextId::SkinSearchCustomHint),
                            g_uiCustomSkinSearchBuf,
                            IM_ARRAYSIZE(g_uiCustomSkinSearchBuf));

                        if (usingCustom) {
                            if (g_skinSelectedName.empty() || savedCustomIdx >= 0) {
                                const int idx = savedCustomIdx >= 0 ? savedCustomIdx : 0;
                                ImGui::TextWrapped("%s", OrcFormat(
                                    OrcTextId::SelectedSkinFormat,
                                    g_customSkins[(size_t)idx].name.c_str()).c_str());
                            } else {
                                OrcUiTextDisabledWrapped(OrcFormat(
                                    OrcTextId::SavedSkinMissingFormat,
                                    g_skinSelectedName.c_str()).c_str());
                            }
                        } else {
                            ImGui::TextWrapped("%s", OrcFormat(OrcTextId::SelectedSkinFormat, T(OrcTextId::SelectedStandardSkin)).c_str());
                        }
                        ImGui::BeginDisabled(savedCustomIdx < 0);
                        if (OrcUiButtonFullWidth(T(OrcTextId::ShowSelectedSkin))) {
                            g_uiCustomSkinSearchBuf[0] = '\0';
                            g_uiSkinIdx = savedCustomIdx;
                        }
                        ImGui::EndDisabled();

                        char previewSkin[160];
                        _snprintf_s(previewSkin, _TRUNCATE, "%s [%d/%d]", g_customSkins[g_uiSkinIdx].name.c_str(), g_uiSkinIdx + 1, (int)g_customSkins.size());
                        if (OrcUiBeginControlRow("skinpick", T(OrcTextId::Skin))) {
                            if (ImGui::BeginCombo("##value", previewSkin, ImGuiComboFlags_HeightLarge)) {
                                const bool popupAppearing = ImGui::IsWindowAppearing();
                                bool anyMatch = false;
                                for (int i = 0; i < (int)g_customSkins.size(); i++) {
                                    if (!OrcUiMatchesAsciiFilter(g_customSkins[(size_t)i].name, g_uiCustomSkinSearchBuf))
                                        continue;
                                    anyMatch = true;
                                    const bool selected = (i == g_uiSkinIdx);
                                    if (ImGui::Selectable(g_customSkins[(size_t)i].name.c_str(), selected)) {
                                        g_uiSkinIdx = i;
                                        g_skinSelectedName = g_customSkins[(size_t)i].name;
                                        g_skinSelectedSource = SKIN_SELECTED_CUSTOM;
                                        SaveMainIni();
                                    }
                                    OrcUiFocusSelectedComboRow(selected, popupAppearing);
                                }
                                if (!anyMatch)
                                    OrcUiTextDisabledWrapped(T(OrcTextId::NoSkinsMatchSearch));
                                ImGui::EndCombo();
                            }
                            OrcUiEndControlRow();
                        }

                        auto& skin = g_customSkins[g_uiSkinIdx];
                        const bool sampNickUiOff = samp_bridge::IsSampPresent() && !samp_bridge::IsSampBuildKnown();
                        if (sampNickUiOff)
                            ImGui::TextWrapped("%s", T(OrcTextId::UnsupportedSampNickBinding));
                        ImGui::BeginDisabled(sampNickUiOff);
                        if (OrcUiCheckbox("bind_skin_to_nicks", T(OrcTextId::BindSkinToNicks), &skin.bindToNick))
                            InvalidateCustomSkinLookupCache();
                        if (g_uiSkinEditIdx != g_uiSkinIdx) {
                            g_uiSkinEditIdx = g_uiSkinIdx;
                            _snprintf_s(g_uiSkinNickBuf, _TRUNCATE, "%s", skin.nickListCsv.c_str());
                        }
                        if (UiInputTextWithHint("skinnicks", T(OrcTextId::NicksCommaSeparated), T(OrcTextId::NickPlaceholder), g_uiSkinNickBuf, IM_ARRAYSIZE(g_uiSkinNickBuf))) {
                            skin.nickListCsv = g_uiSkinNickBuf;
                            skin.nicknames = ParseNickCsv(skin.nickListCsv);
                            InvalidateCustomSkinLookupCache();
                        }
                        ImGui::EndDisabled();
                        static OrcUiWriteFeedback saveFeedback;
                        if (OrcUiButtonFullWidth(T(OrcTextId::SaveSkinIni)))
                            saveFeedback.Report(SaveSkinCfgToIni(skin));
                        saveFeedback.Draw();
                    }

                    ImGui::Separator();
                    static OrcUiWriteFeedback rescanFeedback;
                    if (OrcUiButtonFullWidth(T(OrcTextId::RescanSkins))) {
                        rescanFeedback.Report(DiscoverCustomSkins()
                            ? OrcTextId::CustomSkinsRescanned : OrcTextId::CustomSkinsRescanFailed);
                    }
                    rescanFeedback.Draw();
                    OrcUiEndTabItem();
                }

                if (OrcUiBeginTabItem(OrcTextId::TabStandardSkins)) {
                    ImGui::TextWrapped("%s", T(OrcTextId::StandardSkinsHint));
                    ImGui::Separator();

                    std::vector<std::pair<std::string, int>> pedSkins;
                    OrcCollectPedSkins(pedSkins);
                    if (pedSkins.empty()) {
                        OrcUiTextDisabledWrapped(T(OrcTextId::NoPedModelsInCacheReconnect));
                    } else {
                        const int savedStdIdx = OrcUiFindPedSkinIndexByModelId(pedSkins, g_standardSkinSelectedModelId);
                        if (savedStdIdx >= 0)
                            g_uiStdSkinListIdx = savedStdIdx;
                        if (g_uiStdSkinListIdx < 0 || g_uiStdSkinListIdx >= (int)pedSkins.size())
                            g_uiStdSkinListIdx = 0;

                        auto cur = pedSkins[(size_t)g_uiStdSkinListIdx];

                        UiInputTextWithHint(
                            "std_skin_search",
                            T(OrcTextId::SkinSearch),
                            T(OrcTextId::SkinSearchStandardHint),
                            g_uiStdSkinSearchBuf,
                            IM_ARRAYSIZE(g_uiStdSkinSearchBuf));

                        if (g_skinSelectedSource == SKIN_SELECTED_STANDARD) {
                            if (g_standardSkinSelectedModelId < 0 || savedStdIdx >= 0) {
                                const int idx = savedStdIdx >= 0 ? savedStdIdx : 0;
                                char savedLbl[192];
                                OrcUiPedSkinListLabel(
                                    savedLbl,
                                    sizeof(savedLbl),
                                    pedSkins[(size_t)idx].first.c_str(),
                                    pedSkins[(size_t)idx].second);
                                ImGui::TextWrapped("%s", OrcFormat(OrcTextId::SelectedSkinFormat, savedLbl).c_str());
                            } else {
                                OrcUiTextDisabledWrapped(OrcFormat(
                                    OrcTextId::SavedStandardSkinMissingFormat,
                                    g_standardSkinSelectedModelId).c_str());
                            }
                        } else if (!g_skinSelectedName.empty()) {
                            ImGui::TextWrapped("%s", OrcFormat(OrcTextId::SelectedSkinFormat, g_skinSelectedName.c_str()).c_str());
                        } else {
                            ImGui::TextWrapped("%s", OrcFormat(OrcTextId::SelectedSkinFormat, T(OrcTextId::SelectedCustomSkin)).c_str());
                        }
                        ImGui::BeginDisabled(g_skinSelectedSource != SKIN_SELECTED_STANDARD || savedStdIdx < 0);
                        if (OrcUiButtonFullWidth(T(OrcTextId::ShowSelectedSkin))) {
                            g_uiStdSkinSearchBuf[0] = '\0';
                            g_uiStdSkinListIdx = savedStdIdx;
                        }
                        ImGui::EndDisabled();

                        char comboLbl[192];
                        OrcUiPedSkinListLabel(comboLbl, sizeof(comboLbl), cur.first.c_str(), cur.second);
                        if (OrcUiBeginControlRow("std_skin_pick", T(OrcTextId::Skin))) {
                            if (ImGui::BeginCombo("##value", comboLbl, ImGuiComboFlags_HeightLarge)) {
                                const bool popupAppearing = ImGui::IsWindowAppearing();
                                CPlayerPed* pl = FindPlayerPed(0);
                                const std::string onMe = pl ? GetPedStdSkinDffName(pl) : std::string{};
                                bool anyMatch = false;
                                for (int i = 0; i < (int)pedSkins.size(); ++i) {
                                    if (!OrcUiPedSkinMatchesFilter(pedSkins[(size_t)i], g_uiStdSkinSearchBuf))
                                        continue;
                                    anyMatch = true;
                                    const bool sel = (i == g_uiStdSkinListIdx);
                                    const bool onPlayer = !onMe.empty() && OrcUiLowerAscii(pedSkins[(size_t)i].first) == OrcUiLowerAscii(onMe);
                                    char rowLbl[192];
                                    OrcUiPedSkinListLabel(rowLbl, sizeof(rowLbl), pedSkins[(size_t)i].first.c_str(), pedSkins[(size_t)i].second);
                                    if (ImGui::Selectable(rowLbl, sel)) {
                                        g_uiStdSkinListIdx = i;
                                        g_standardSkinSelectedModelId = pedSkins[(size_t)i].second;
                                        g_skinSelectedSource = SKIN_SELECTED_STANDARD;
                                        g_uiStdSkinEditModelId = -1;
                                        cur = pedSkins[(size_t)g_uiStdSkinListIdx];
                                        SaveMainIni();
                                    }
                                    OrcUiFocusSelectedComboRow(sel, popupAppearing);
                                    if (onPlayer) {
                                        ImDrawList* dl = ImGui::GetWindowDrawList();
                                        const ImVec2 mn = ImGui::GetItemRectMin();
                                        const ImVec2 mx = ImGui::GetItemRectMax();
                                        dl->AddRectFilled(mn, ImVec2(mn.x + OrcUiScaled(3.0f), mx.y), IM_COL32(60, 200, 120, 200), 0.0f);
                                    }
                                }
                                if (!anyMatch)
                                    OrcUiTextDisabledWrapped(T(OrcTextId::NoSkinsMatchSearch));
                                ImGui::EndCombo();
                            }
                            OrcUiEndControlRow();
                        }

                        const OrcTextId sourceLabels[] = { OrcTextId::SelectedCustomSkin, OrcTextId::SelectedStandardSkin };
                        if (g_skinSelectedSource != SKIN_SELECTED_STANDARD && g_skinSelectedSource != SKIN_SELECTED_CUSTOM)
                            g_skinSelectedSource = SKIN_SELECTED_CUSTOM;
                        if (OrcUiBeginControlRow("skin_selected_source", T(OrcTextId::SelectedSkinSource))) {
                            if (ImGui::BeginCombo("##value", T(sourceLabels[g_skinSelectedSource]))) {
                                if (ImGui::Selectable(T(OrcTextId::SelectedCustomSkin), g_skinSelectedSource == SKIN_SELECTED_CUSTOM)) {
                                    g_skinSelectedSource = SKIN_SELECTED_CUSTOM;
                                    SaveMainIni();
                                }
                                if (ImGui::Selectable(T(OrcTextId::SelectedStandardSkin), g_skinSelectedSource == SKIN_SELECTED_STANDARD)) {
                                    g_skinSelectedSource = SKIN_SELECTED_STANDARD;
                                    g_standardSkinSelectedModelId = cur.second;
                                    SaveMainIni();
                                }
                                ImGui::EndCombo();
                            }
                            OrcUiEndControlRow();
                        }

                        if (g_uiStdSkinListIdx < 0 || g_uiStdSkinListIdx >= (int)pedSkins.size())
                            g_uiStdSkinListIdx = 0;
                        cur = pedSkins[(size_t)g_uiStdSkinListIdx];
                        StandardSkinCfg* skin = OrcGetStandardSkinCfgByModelId(cur.second, true);
                        if (skin) {
                            const bool sampNickUiOff = samp_bridge::IsSampPresent() && !samp_bridge::IsSampBuildKnown();
                            if (sampNickUiOff)
                                ImGui::TextWrapped("%s", T(OrcTextId::UnsupportedSampNickBinding));
                            ImGui::BeginDisabled(sampNickUiOff);
                            if (OrcUiCheckbox("bind_std_skin_to_nicks", T(OrcTextId::BindSkinToNicks), &skin->bindToNick))
                                InvalidateStandardSkinLookupCache();
                            if (g_uiStdSkinEditModelId != cur.second) {
                                g_uiStdSkinEditModelId = cur.second;
                                _snprintf_s(g_uiStdSkinNickBuf, _TRUNCATE, "%s", skin->nickListCsv.c_str());
                            }
                            if (UiInputTextWithHint("stdskinnicks", T(OrcTextId::NicksCommaSeparated), T(OrcTextId::NickPlaceholder), g_uiStdSkinNickBuf, IM_ARRAYSIZE(g_uiStdSkinNickBuf))) {
                                skin->nickListCsv = g_uiStdSkinNickBuf;
                                skin->nicknames = ParseNickCsv(skin->nickListCsv);
                                InvalidateStandardSkinLookupCache();
                            }
                            ImGui::EndDisabled();

                            if (OrcUiButtonFullWidth(T(OrcTextId::WearThisSkin))) {
                                OrcApplyLocalPlayerModelById(cur.second);
                            }
                            static OrcUiWriteFeedback saveFeedback;
                            if (OrcUiButtonFullWidth(T(OrcTextId::SaveSkinIni)))
                                saveFeedback.Report(SaveStandardSkinCfgToIni(*skin));
                            saveFeedback.Draw();
                        }
                    }

                    ImGui::Separator();
                    static OrcTextId reloadStatus = OrcTextId::Count;
                    static int loadedEntries = 0;
                    if (OrcUiButtonFullWidth(T(OrcTextId::ReloadStandardSkinBindings))) {
                        switch (LoadStandardSkinsFromIni()) {
                        case OrcStandardSkinsLoadResult::Loaded:
                            loadedEntries = static_cast<int>(g_standardSkins.size());
                            reloadStatus = OrcTextId::StandardSkinBindingsLoadedFormat;
                            break;
                        case OrcStandardSkinsLoadResult::Missing:
                            reloadStatus = OrcTextId::StandardSkinBindingsMissing;
                            break;
                        case OrcStandardSkinsLoadResult::Failed:
                            reloadStatus = OrcTextId::StandardSkinBindingsReloadFailed;
                            break;
                        }
                    }
                    if (reloadStatus == OrcTextId::StandardSkinBindingsLoadedFormat)
                        ImGui::TextWrapped(T(reloadStatus), loadedEntries);
                    else if (reloadStatus != OrcTextId::Count)
                        ImGui::TextWrapped("%s", T(reloadStatus));
                    OrcUiEndTabItem();
                }

                if (OrcUiBeginTabItem(OrcTextId::TabRandomSkins)) {
                    bool mainChanged = OrcUiCheckbox("enable_random_skins", T(OrcTextId::EnableRandomSkins), &g_skinRandomFromPools);
                    mainChanged |= OrcUiCheckbox("skin_random_include_vanilla", T(OrcTextId::SkinRandomIncludeVanilla), &g_skinRandomIncludeVanilla);
                    mainChanged |= OrcUiComboRandomPickMode("random_skin_pick_mode", &g_skinRandomPickMode);
                    if (mainChanged)
                        SaveMainIni();
                    ImGui::TextWrapped("%s", T(OrcTextId::RandomSkinsHint));
                    ImGui::TextWrapped("%s", T(OrcTextId::SkinRandomIncludeVanillaHint));
                    static OrcTextId rescanStatus = OrcTextId::Count;
                    if (OrcUiButtonFullWidth(T(OrcTextId::RescanRandomSkinPools))) {
                        rescanStatus = OrcRescanRandomSkinPools()
                            ? OrcTextId::RandomSkinPoolsRescanned : OrcTextId::RandomSkinPoolsRescanFailed;
                    }
                    if (rescanStatus != OrcTextId::Count)
                        ImGui::TextWrapped("%s", T(rescanStatus));
                    ImGui::Text(T(OrcTextId::RandomSkinPoolsFormat), g_skinRandomPoolModels, g_skinRandomPoolVariants);

                    const auto& pools = OrcGetRandomSkinPools();
                    if (!pools.empty()) {
                        if (ImGui::BeginChild("##random_skin_pools", ImVec2(UiContentWidth(), OrcUiScaled(150.0f)), true)) {
                            ImGuiListClipper clipper;
                            clipper.Begin(static_cast<int>(pools.size()));
                            while (clipper.Step()) {
                                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                                    const auto& pool = pools[static_cast<size_t>(i)];
                                    ImGui::Text(T(OrcTextId::RandomSkinPoolRowFormat), pool.dffName.c_str(), pool.variants);
                                }
                            }
                        }
                        ImGui::EndChild();
                    }

                    OrcUiEndTabItem();
                }

                if (OrcUiBeginTabItem(OrcTextId::TabTexture)) {
                    bool mainChanged = OrcUiCheckbox("enable_texture_remaps", T(OrcTextId::EnableTextureRemaps), &g_skinTextureRemapEnabled);
                    const bool textureNickUiOff = samp_bridge::IsSampPresent() && !samp_bridge::IsSampBuildKnown();
                    if (textureNickUiOff)
                        ImGui::TextWrapped("%s", T(OrcTextId::UnsupportedSampTextureNickBinding));
                    ImGui::BeginDisabled(textureNickUiOff);
                    mainChanged |= OrcUiCheckbox("texture_nick_binding", T(OrcTextId::TextureNickBinding), &g_skinTextureRemapNickMode);
                    mainChanged |= OrcUiCheckbox("texture_auto_nick_binding", T(OrcTextId::TextureAutoNickBinding), &g_skinTextureRemapAutoNickMode);
                    ImGui::EndDisabled();
                    mainChanged |= OrcUiComboRandomPickMode("texture_pick_mode", &g_skinTextureRemapPickMode);
                    const OrcTextId randomModeNames[] = { OrcTextId::RandomModePerTexture, OrcTextId::RandomModeLinkedVariant };
                    if (g_skinTextureRemapRandomMode < TEXTURE_REMAP_RANDOM_PER_TEXTURE ||
                        g_skinTextureRemapRandomMode > TEXTURE_REMAP_RANDOM_LINKED_VARIANT) {
                        g_skinTextureRemapRandomMode = TEXTURE_REMAP_RANDOM_LINKED_VARIANT;
                    }
                    if (OrcUiBeginControlRow("texture_random_mode", T(OrcTextId::RandomMode))) {
                        if (ImGui::BeginCombo("##value", T(randomModeNames[g_skinTextureRemapRandomMode]))) {
                            for (int i = TEXTURE_REMAP_RANDOM_PER_TEXTURE; i <= TEXTURE_REMAP_RANDOM_LINKED_VARIANT; ++i) {
                                if (ImGui::Selectable(T(randomModeNames[i]), g_skinTextureRemapRandomMode == i) &&
                                    g_skinTextureRemapRandomMode != i) {
                                    g_skinTextureRemapRandomMode = i;
                                    mainChanged = true;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        OrcUiEndControlRow();
                    }
                    ImGui::TextWrapped("%s", T(OrcTextId::TextureRemapHint));
                    if (mainChanged)
                        SaveMainIni();

                    ImGui::Separator();
                    TextureRemapPedInfo localInfo;
                    if (!OrcGetLocalPedTextureRemaps(localInfo)) {
                        OrcUiTextDisabledWrapped(T(OrcTextId::NoLocalPedYet));
                    } else {
                        const char* dff = localInfo.dffName.empty() ? "?" : localInfo.dffName.c_str();
                        ImGui::Text("%s", OrcFormat(OrcTextId::LocalPedFormat, dff, localInfo.modelId).c_str());
                        ImGui::Text("%s", OrcFormat(OrcTextId::TxdSlotFormat, localInfo.txdIndex).c_str());

                        bool randomize = false, original = false;
                        ImGui::BeginDisabled(localInfo.slots.empty());
                        OrcUiButtonPair(T(OrcTextId::RandomizeLocal), T(OrcTextId::OriginalTextures), &randomize, &original);
                        ImGui::EndDisabled();
                        if (randomize) {
                            OrcRandomizeLocalPedTextureRemaps();
                            OrcGetLocalPedTextureRemaps(localInfo);
                        }
                        if (original) {
                            OrcSetAllLocalPedTextureRemaps(-1);
                            OrcGetLocalPedTextureRemaps(localInfo);
                        }

                        if (localInfo.slots.empty()) {
                            OrcUiTextDisabledWrapped(T(OrcTextId::NoRemapTexturesFound));
                        } else {
                            for (int i = 0; i < (int)localInfo.slots.size(); ++i) {
                                const TextureRemapSlotInfo& slot = localInfo.slots[(size_t)i];

                                int selected = slot.selected;
                                const char* preview = T(OrcTextId::Original);
                                if (selected >= 0 && selected < (int)slot.remapNames.size())
                                    preview = slot.remapNames[(size_t)selected].c_str();

                                char comboId[32];
                                _snprintf_s(comboId, _TRUNCATE, "##texremap%d", i);
                                if (OrcUiBeginControlRow(comboId, slot.originalName.c_str())) {
                                    if (ImGui::BeginCombo("##value", preview)) {
                                        if (ImGui::Selectable(T(OrcTextId::Original), selected == -1)) {
                                            OrcSetLocalPedTextureRemap(i, -1);
                                            selected = -1;
                                        }
                                        for (int r = 0; r < (int)slot.remapNames.size(); ++r) {
                                            if (ImGui::Selectable(slot.remapNames[(size_t)r].c_str(), selected == r)) {
                                                OrcSetLocalPedTextureRemap(i, r);
                                                selected = r;
                                            }
                                        }
                                        ImGui::EndCombo();
                                    }
                                    OrcUiEndControlRow();
                                }
                            }
                        }

                        ImGui::Separator();
                        UiInputTextWithHint("texturenicks", T(OrcTextId::NickBinding), T(OrcTextId::NickPlaceholder), g_uiTextureNickBuf, IM_ARRAYSIZE(g_uiTextureNickBuf));
                        bool saveBind = false, reloadBind = false;
                        OrcUiButtonPair(T(OrcTextId::SaveCurrentTextureBinding), T(OrcTextId::ReloadTextureBindings), &saveBind, &reloadBind);
                        static OrcUiWriteFeedback bindingFeedback;
                        if (saveBind) {
                            if (ParseNickCsv(g_uiTextureNickBuf).empty())
                                bindingFeedback.Report(OrcTextId::TextureBindingNeedsNick);
                            else if (localInfo.slots.empty())
                                bindingFeedback.Report(OrcTextId::NoRemapTexturesFound);
                            else
                                bindingFeedback.Report(OrcSaveLocalPedTextureRemapNickBinding(g_uiTextureNickBuf));
                        }
                        if (reloadBind)
                            OrcReloadTextureRemapNickBindings();

                        std::vector<TextureRemapNickBindingInfo> bindings;
                        OrcCollectLocalPedTextureRemapNickBindings(bindings);
                        ImGui::Text("%s", OrcFormat(OrcTextId::TextureNickBindingsCountFormat, (int)bindings.size()).c_str());
                        int deleteBindingId = -1;
                        for (const auto& binding : bindings) {
                            const std::string label = OrcFormat(
                                OrcTextId::TextureBindingRowFormat,
                                binding.id,
                                binding.nickListCsv.empty() ? "?" : binding.nickListCsv.c_str(),
                                binding.slotCount);
                            ImGui::PushID(binding.id);
                            if (OrcUiBeginControlRow("texture_binding", label.c_str())) {
                                if (ImGui::SmallButton(T(OrcTextId::Delete)))
                                    deleteBindingId = binding.id;
                                OrcUiEndControlRow();
                            }
                            ImGui::PopID();
                        }
                        if (deleteBindingId >= 0)
                            bindingFeedback.Report(OrcDeleteLocalPedTextureRemapNickBinding(deleteBindingId)
                                ? OrcTextId::TextureBindingDeleted : OrcTextId::FileWriteFailed);
                        bindingFeedback.Draw();
                    }

                    ImGui::Separator();
                    std::vector<TextureRemapModelStats> known;
                    OrcCollectPedTextureRemapStats(known);
                    ImGui::Text("%s", OrcFormat(OrcTextId::KnownRemapPedModelsFormat, (int)known.size()).c_str());
                    if (!known.empty()) {
                        if (ImGui::BeginChild("##texture_known_models", ImVec2(UiContentWidth(), OrcUiScaled(110.0f)), ImGuiChildFlags_Borders)) {
                            for (const auto& info : known) {
                                const char* dff = info.dffName.empty() ? "?" : info.dffName.c_str();
                                ImGui::Text("%s", OrcFormat(
                                    OrcTextId::TextureStatsFormat,
                                    dff,
                                    info.modelId,
                                    info.totalRemapTextures,
                                    info.slotCount).c_str());
                            }
                        }
                        ImGui::EndChild();
                    }

                    OrcUiEndTabItem();
                }

                ImGui::EndTabBar();
            }
            OrcUiEndTabItem(false);
        }

        // ------------------------------------------------------------------
        // Settings
        // ------------------------------------------------------------------
        if (OrcUiBeginTabItem(OrcTextId::TabSettings)) {
            OrcUiLanguageSelector("language");

            ImGui::Separator();
            ImGui::TextUnformatted(T(OrcTextId::Interface));
            bool mainChanged = OrcUiCheckbox("ui_auto_scale", T(OrcTextId::UiAutoScale), &g_uiAutoScale);
            mainChanged |= UiSliderFloat("ui_scale", T(OrcTextId::UiScale), &g_uiScale, 0.75f, 1.60f, "%.2f",
                ImGuiSliderFlags_AlwaysClamp);
            int fontSize = static_cast<int>(std::round(g_uiFontSize));
            if (UiSliderInt("ui_font_size", T(OrcTextId::UiFontSize), &fontSize, 13, 22, "%d", ImGuiSliderFlags_AlwaysClamp)) {
                g_uiFontSize = static_cast<float>(fontSize);
                mainChanged = true;
            }

            ImGui::Separator();
            ImGui::TextUnformatted(T(OrcTextId::Activation));
            mainChanged |= UiActivationKey();

            const int previousFrame = ImGui::GetFrameCount() - 1;
            static char cmdBuf[96] = {};
            static int cmdActiveFrame = -1;
            if (cmdActiveFrame != previousFrame)
                _snprintf_s(cmdBuf, _TRUNCATE, "%s", g_toggleCommand.c_str());
            if (UiInputText("cmd", T(OrcTextId::ChatCommand), cmdBuf, sizeof(cmdBuf), cmdActiveFrame)) {
                OrcSetToggleCommand(cmdBuf);
                mainChanged = true;
            }
            if (OrcUiCheckbox("samp_allow_toggle_key", T(OrcTextId::SampAllowToggleKey), &g_sampAllowActivationKey)) {
                RefreshActivationRouting();
                mainChanged = true;
            }

            ImGui::Separator();
            if (mainChanged)
                SaveMainIni();
            OrcUiDrawMainIniStatus();

            OrcUiEndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}
