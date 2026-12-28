from pathlib import Path
import argparse
import subprocess
import tempfile

parser = argparse.ArgumentParser(
    description="Exercise Neo Sequencer keyframe and timeline-span selection without the full Studio layout."
)
parser.add_argument("--imgui-dir", type=Path, required=True)
parser.add_argument(
    "--build-dir",
    type=Path,
    default=Path(tempfile.gettempdir()) / "hlae-neo-span-selection",
)
args = parser.parse_args()

root = Path(__file__).resolve().parents[3]
imgui = args.imgui_dir.resolve()
out = args.build_dir.resolve()
out.mkdir(parents=True, exist_ok=True)

neo_dir = root / "shared/overlay/third_party/imgui_neo_sequencer"
neo_source = (neo_dir / "imgui_neo_sequencer.cpp").read_text()

bounds_marker = (
    "        ImRect bounds(ImVec2(x0, y0), ImVec2(ImMax(x0 + 3, x1), y1));"
)
if neo_source.count(bounds_marker) != 1:
    raise RuntimeError("Could not locate the single NeoTimelineSpan hit rectangle.")

neo_source = (
    "#include <cstdint>\n"
    "struct ImVec2;\n"
    "extern void TestRecordNeoSpanBounds(std::uint64_t, ImVec2, ImVec2);\n"
    "extern void TestRecordNeoKeyframeBounds(std::int32_t, ImVec2, ImVec2);\n"
    + neo_source.replace(
        bounds_marker,
        bounds_marker
        + "\n        if (selectionId) TestRecordNeoSpanBounds(selectionId, bounds.Min, bounds.Max);",
        1,
    )
)
keyframe_bounds_marker = (
    "        const ImRect bb = {bbPos, bbPos + ImVec2{currentTimelineHeight, currentTimelineHeight}};"
)
if neo_source.count(keyframe_bounds_marker) != 1:
    raise RuntimeError("Could not locate the single Neo keyframe hit rectangle.")
neo_source = neo_source.replace(
    keyframe_bounds_marker,
    keyframe_bounds_marker
    + "\n        TestRecordNeoKeyframeBounds(*frame, bb.Min, bb.Max);",
    1,
)
neo_source += r"""
namespace ImGui {
bool TestSpanSelected(std::uint64_t id) {
    auto found = sequencerData.find(currentSequencer);
    if (found == sequencerData.end()) return false;
    const auto &selection = found->second.SpanSelection;
    return id && std::find(selection.begin(), selection.end(), id) != selection.end();
}
bool TestSelectionActive() {
    auto found = sequencerData.find(currentSequencer);
    return found != sequencerData.end() &&
        found->second.StateOfSelection == SelectionState::Selecting;
}
}
"""
neo_file = out / "imgui_neo_sequencer_test.cpp"
neo_file.write_text(neo_source)

harness = r"""
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_neo_sequencer.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ImGui {
bool TestSpanSelected(std::uint64_t id);
bool TestSelectionActive();
}

struct SpanBounds {
    ImVec2 Min;
    ImVec2 Max;
};
static std::map<std::uint64_t, SpanBounds> g_SpanBounds;
static std::map<std::int32_t, SpanBounds> g_KeyframeBounds;
void TestRecordNeoSpanBounds(std::uint64_t id, ImVec2 min, ImVec2 max) {
    if (id) g_SpanBounds[id] = {min, max};
}
void TestRecordNeoKeyframeBounds(std::int32_t frame, ImVec2 min, ImVec2 max) {
    g_KeyframeBounds[frame] = {min, max};
}

static constexpr std::uint64_t EffectA = 101;
static constexpr std::uint64_t EffectB = 102;
static constexpr std::uint64_t EffectC = 103;
static std::int32_t g_CurrentFrame = 0;
static std::int32_t g_StartFrame = 0;
static std::int32_t g_EndFrame = 100;
static std::int32_t g_KeyframeFrame = 50;
static bool g_LastKeyframeSelected = false;
static bool g_LastBackgroundClickClearedSelection = false;
static bool g_ClearKeyframeSelectionNextFrame = false;
static bool g_ClearAllSelectionNextFrame = false;

static void Require(bool condition, const std::string &message) {
    if (!condition) throw std::runtime_error(message);
}

static void Frame(ImVec2 mouse, bool down, bool ctrl = false, bool shift = false) {
    g_SpanBounds.clear();
    g_KeyframeBounds.clear();
    g_LastKeyframeSelected = false;
    g_LastBackgroundClickClearedSelection = false;
    ImGuiIO &io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60.0f;
    io.MousePos = mouse;
    io.MouseDown[0] = down;
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
    io.AddKeyEvent(ImGuiMod_Shift, shift);

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(1180.0f, 760.0f), ImGuiCond_Always);
    ImGui::Begin(
        "Neo span selection fixture",
        nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
    );

    const auto flags = ImGuiNeoSequencerFlags_EnableSelection |
        ImGuiNeoSequencerFlags_Selection_EnableDragging |
        ImGuiNeoSequencerFlags_HideZoom;
    if (ImGui::BeginNeoSequencer(
            "SelectionFixture", &g_CurrentFrame, &g_StartFrame, &g_EndFrame,
            ImVec2(1120.0f, 640.0f), flags)) {
        if (ImGui::BeginNeoTimelineEx("Effect A")) {
            ImGui::NeoTimelineSpan(
                10, 30, IM_COL32(150, 105, 198, 220), "Effect A",
                nullptr, true, false, -1, false, true, EffectA
            );
            ImGui::EndNeoTimeLine();
        }
        if (ImGui::BeginNeoTimelineEx("Effect B")) {
            ImGui::NeoTimelineSpan(
                10, 30, IM_COL32(150, 105, 198, 220), "Effect B",
                nullptr, true, false, -1, false, true, EffectB
            );
            ImGui::EndNeoTimeLine();
        }
        if (ImGui::BeginNeoTimelineEx("Effect C")) {
            ImGui::NeoTimelineSpan(
                10, 30, IM_COL32(150, 105, 198, 220), "Effect C",
                nullptr, true, false, -1, false, true, EffectC
            );
            ImGui::EndNeoTimeLine();
        }
        if (ImGui::BeginNeoTimelineEx("Campath")) {
            ImGui::NeoKeyframe(&g_KeyframeFrame);
            ImGui::EndNeoTimeLine();
        }
        if (g_ClearKeyframeSelectionNextFrame) {
            ImGui::NeoClearKeyframeSelection();
            g_ClearKeyframeSelectionNextFrame = false;
        }
        if (g_ClearAllSelectionNextFrame) {
            ImGui::NeoClearSelection();
            g_ClearAllSelectionNextFrame = false;
        }
        g_LastKeyframeSelected = ImGui::NeoIsKeyframeSelected(&g_KeyframeFrame);
        ImGui::EndNeoSequencer();
        g_LastBackgroundClickClearedSelection = ImGui::NeoWasSelectionClearedByBackgroundClick();
    }

    ImGui::End();
    ImGui::Render();
}

static SpanBounds Bounds(std::uint64_t id) {
    auto found = g_SpanBounds.find(id);
    Require(found != g_SpanBounds.end(),
        "Neo did not report hit bounds for span " + std::to_string(id));
    return found->second;
}

static SpanBounds KeyframeBounds(std::int32_t frame) {
    auto found = g_KeyframeBounds.find(frame);
    Require(found != g_KeyframeBounds.end(),
        "Neo did not report hit bounds for keyframe " + std::to_string(frame));
    return found->second;
}

static bool SameBounds(const SpanBounds &a, const SpanBounds &b) {
    constexpr float epsilon = 0.25f;
    return std::abs(a.Min.x - b.Min.x) < epsilon &&
        std::abs(a.Min.y - b.Min.y) < epsilon &&
        std::abs(a.Max.x - b.Max.x) < epsilon &&
        std::abs(a.Max.y - b.Max.y) < epsilon;
}

static void RequireStableGeometry(
    const std::map<std::uint64_t, SpanBounds> &expected,
    const char *phase
) {
    for (const auto &entry : expected) {
        auto found = g_SpanBounds.find(entry.first);
        Require(found != g_SpanBounds.end(),
            std::string(phase) + ": span disappeared from the Neo layout");
        Require(SameBounds(entry.second, found->second),
            std::string(phase) + ": span hit bounds changed during the gesture");
    }
}

static std::pair<ImVec2, ImVec2> MarqueeFor(
    const std::vector<std::uint64_t> &ids
) {
    Require(!ids.empty(), "A marquee requires at least one target span.");
    float minX = FLT_MAX, minY = FLT_MAX;
    float maxX = -FLT_MAX, maxY = -FLT_MAX;
    for (const auto id : ids) {
        const auto bounds = Bounds(id);
        minX = (std::min)(minX, bounds.Min.x);
        minY = (std::min)(minY, bounds.Min.y);
        maxX = (std::max)(maxX, bounds.Max.x);
        maxY = (std::max)(maxY, bounds.Max.y);
    }
    // Start and finish remain in the timeline's content region. The rectangle
    // encloses only the requested rows, with a margin beyond their real hit boxes.
    return {
        ImVec2(maxX + 18.0f, minY - 6.0f),
        ImVec2(minX - 18.0f, maxY + 6.0f)
    };
}

static std::map<std::uint64_t, SpanBounds> SnapshotBounds(
    const std::vector<std::uint64_t> &ids
) {
    std::map<std::uint64_t, SpanBounds> result;
    for (const auto id : ids) result.emplace(id, Bounds(id));
    return result;
}

static void Marquee(
    const std::vector<std::uint64_t> &targets,
    bool ctrl = false,
    bool shift = false
) {
    const ImVec2 noMouse(-100.0f, -100.0f);
    Frame(noMouse, false);
    auto points = MarqueeFor(targets);
    Frame(points.first, false, ctrl, shift);
    points = MarqueeFor(targets);
    auto stable = SnapshotBounds({EffectA, EffectB, EffectC});

    // Keep the pointer primed in the same stable layout before pressing.
    Frame(points.first, false, ctrl, shift);
    RequireStableGeometry(stable, "hover priming");

    Frame(points.first, true, ctrl, shift);
    Require(ImGui::TestSelectionActive(),
        "Pressing in the timeline did not enter marquee selection.");
    RequireStableGeometry(stable, "mouse press");

    Frame(points.second, true, ctrl, shift);
    RequireStableGeometry(stable, "marquee drag");
    Frame(points.second, false, ctrl, shift);
}

int main() {
    ImGuiContext *context = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280.0f, 820.0f);
    io.Fonts->AddFontDefault();
    unsigned char *pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    try {
        Frame(ImVec2(-100.0f, -100.0f), false);
        Require(g_SpanBounds.size() == 3,
            "The isolated Sequencer fixture must render exactly three spans.");

        Marquee({EffectA, EffectB});
        Require(ImGui::TestSpanSelected(EffectA) &&
                ImGui::TestSpanSelected(EffectB) &&
                !ImGui::TestSpanSelected(EffectC),
            "A marquee across two rows must select both intersected spans and exclude the third.");

        Marquee({EffectC}, false, true);
        Require(ImGui::TestSpanSelected(EffectA) &&
                ImGui::TestSpanSelected(EffectB) &&
                ImGui::TestSpanSelected(EffectC),
            "Shift-marquee must add a span without clearing the existing selection.");

        Marquee({EffectA}, true, false);
        Require(!ImGui::TestSpanSelected(EffectA) &&
                ImGui::TestSpanSelected(EffectB) &&
                ImGui::TestSpanSelected(EffectC),
            "Ctrl-marquee must toggle an already-selected span off.");

        // Clicking and dragging an actual keyframe must not clear independent clip-span selection.
        const ImVec2 noMouse(-100.0f, -100.0f);
        const auto keyBounds = KeyframeBounds(g_KeyframeFrame);
        const ImVec2 keyCenter(
            (keyBounds.Min.x + keyBounds.Max.x) * 0.5f,
            (keyBounds.Min.y + keyBounds.Max.y) * 0.5f
        );
        Frame(keyCenter, false);
        Frame(keyCenter, true);
        Require(g_LastKeyframeSelected,
            "Clicking a real keyframe must select it.");
        Require(ImGui::TestSpanSelected(EffectB) && ImGui::TestSpanSelected(EffectC),
            "Clicking a keyframe must preserve the existing multi-span selection.");
        Require(!g_LastBackgroundClickClearedSelection,
            "A keyframe click must not be reported as an empty-space click.");

        const auto originalKeyframeFrame = g_KeyframeFrame;
        Frame(ImVec2(keyCenter.x + 24.0f, keyCenter.y), true);
        Frame(ImVec2(keyCenter.x + 24.0f, keyCenter.y), false);
        Require(g_KeyframeFrame != originalKeyframeFrame,
            "Dragging the selected keyframe must change its frame.");
        Require(ImGui::TestSpanSelected(EffectB) && ImGui::TestSpanSelected(EffectC),
            "Dragging a keyframe must preserve the existing multi-span selection.");

        // A keyframe-only clear must clear the real keyframe while preserving spans.
        g_ClearKeyframeSelectionNextFrame = true;
        Frame(noMouse, false);
        Require(!g_LastKeyframeSelected &&
                ImGui::TestSpanSelected(EffectB) &&
                ImGui::TestSpanSelected(EffectC),
            "Keyframe-only selection clearing must clear keyframes and preserve timeline span selections.");

        // A plain click in empty timeline space clears the span selection.
        const auto emptyAnchor = Bounds(EffectB);
        const ImVec2 emptyPoint(
            emptyAnchor.Max.x + 32.0f,
            (emptyAnchor.Min.y + emptyAnchor.Max.y) * 0.5f
        );
        Frame(emptyPoint, false);
        Frame(emptyPoint, true);
        Require(g_LastBackgroundClickClearedSelection,
            "A plain empty-space click must be reported to the owning overlay.");
        Require(!ImGui::TestSpanSelected(EffectB) && !ImGui::TestSpanSelected(EffectC),
            "A plain empty-space click must clear timeline span selections.");
        Frame(emptyPoint, false);

        // Reselect spans to verify the original full-clear API contract.
        Marquee({EffectB, EffectC});
        Require(ImGui::TestSpanSelected(EffectB) && ImGui::TestSpanSelected(EffectC),
            "Spans can be selected again after an empty-space clear.");
        g_ClearAllSelectionNextFrame = true;
        Frame(noMouse, false);
        Require(!ImGui::TestSpanSelected(EffectA) &&
                !ImGui::TestSpanSelected(EffectB) &&
                !ImGui::TestSpanSelected(EffectC),
            "Full selection clearing must still clear timeline span selections.");

        std::cout << "Neo Sequencer selection semantics passed: marquee/modifier selection, keyframe clicks/drags, and empty-space clearing.\n";
    } catch (const std::exception &error) {
        std::cerr << "Neo Sequencer selection test failed: " << error.what() << "\n";
        ImGui::DestroyContext(context);
        return 1;
    }

    ImGui::DestroyContext(context);
    return 0;
}
"""
source_file = out / "neo_span_selection_test.cpp"
source_file.write_text(harness)

cmd = [
    "g++", "-std=c++17", "-O0",
    "-I" + str(root),
    "-I" + str(imgui),
    "-I" + str(neo_dir),
    str(source_file),
    str(neo_file),
    str(neo_dir / "imgui_neo_internal.cpp"),
    str(imgui / "imgui.cpp"),
    str(imgui / "imgui_draw.cpp"),
    str(imgui / "imgui_widgets.cpp"),
    str(imgui / "imgui_tables.cpp"),
    "-o", str(out / "neo_span_selection_test"),
]
build = subprocess.run(cmd, capture_output=True, text=True)
(out / "build.log").write_text(build.stdout + build.stderr)
if build.returncode:
    print((build.stdout + build.stderr)[-9000:])
    raise SystemExit(build.returncode)

run = subprocess.run(
    [str(out / "neo_span_selection_test")],
    cwd=out,
    capture_output=True,
    text=True,
)
print(run.stdout + run.stderr)
raise SystemExit(run.returncode)
