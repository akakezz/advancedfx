#pragma once

#include <cstdint>

#ifndef _WIN32
using INT_PTR = std::intptr_t;
#ifndef SW_SHOWNORMAL
#define SW_SHOWNORMAL 1
#endif
void *ShellExecuteW(void *, const wchar_t *, const wchar_t *, void *, void *, int);
void *ShellExecuteW(void *, const wchar_t *, const char *, void *, void *, int);
#endif
#include <imgui.h>
#include <imgui_internal.h>
#include <shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.h>

// Test-only ImGui tracking hooks. Definitions live in the generated headless
// CameraOverlay fixture; the production Demo Library module is compiled as a
// separate object against these declarations.
bool trackDouble(const char *label, double *value, double step = 0,
    double fastStep = 0, const char *format = "%.6f", ImGuiInputTextFlags flags = 0);
bool trackFloat(const char *label, float *value, float step = 0,
    float fastStep = 0, const char *format = "%.3f", ImGuiInputTextFlags flags = 0);
bool trackTree(const char *label);
bool trackHeader(const char *label, ImGuiTreeNodeFlags flags = 0);
bool trackCheckbox(const char *label, bool *value);
bool trackButton(const char *label, const ImVec2 &size = ImVec2(0, 0));
bool trackSeekMenuItem(const char *label);
bool trackTab(const char *label, bool *open = nullptr, ImGuiTabItemFlags flags = 0);
bool trackInvisible(const char *label, const ImVec2 &size, ImGuiButtonFlags flags = 0);
bool trackSpan(int begin, int end, ImU32 color, const char *caption = nullptr,
    bool *hovered = nullptr, bool block = false, bool selected = false,
    int blendEnd = -1, bool groupHeader = false, bool interactive = true);
bool trackSequencer(const char *id, int32_t *frame, int32_t *start, int32_t *end,
    const ImVec2 &size, ImGuiNeoSequencerFlags flags);
bool trackSelectable(const char *label, bool selected = false,
    ImGuiSelectableFlags flags = 0, const ImVec2 &size = ImVec2(0, 0));
void trackKeyframe(int32_t *value);
bool trackGroup(const char *label, bool *open);
bool trackTimeline(const char *label, bool *open = nullptr, ImGuiNeoTimelineFlags flags = 0);
bool trackArrayCombo(const char *label, int *value, const char *const items[],
    int count, int height = -1);
bool trackArrayCombo(const char *label, int *value, const char *items, int height = -1);
bool trackSlider(const char *label, float *value, float min, float max,
    const char *format, ImGuiSliderFlags flags = 0);
bool trackCombo(const char *label, const char *preview, ImGuiComboFlags flags = 0);
bool trackInt(const char *label, int *value, int step = 1, int fastStep = 100,
    ImGuiInputTextFlags flags = 0);
bool trackText(const char *label, char *value, size_t bufferSize,
    ImGuiInputTextFlags flags = 0, ImGuiInputTextCallback callback = nullptr, void *userData = nullptr);
bool trackMultiline(const char *label, char *value, size_t bufferSize,
    const ImVec2 &size = ImVec2(0, 0), ImGuiInputTextFlags flags = 0);
