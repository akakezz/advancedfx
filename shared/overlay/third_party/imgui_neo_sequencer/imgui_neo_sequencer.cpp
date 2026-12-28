//
// Created by Matty on 2022-01-28.
//
#define IMGUI_DEFINE_MATH_OPERATORS

#include "imgui_neo_sequencer.h"
#include "imgui_internal.h"
#include "imgui_neo_internal.h"

#include <unordered_map>
#include <algorithm>
#include <math.h>
#include <string>
#include <cfloat>
#include <cmath>
#include <cstdint>

namespace ImGui
{
    // Internal state, used for deletion of old keyframes.
    struct ImGuiNeoTimelineKeyframes
    {
        ImGuiID TimelineID;
        ImVector<int32_t> KeyframesToDelete;
    };

    // Internal struct holding how many times was keyframe on certain frame rendered, used as offset for duplicates
    struct ImGuiNeoKeyframeDuplicate
    {
        int32_t Frame;
        uint32_t Count;
    };

    enum class SelectionState
    {
        Idle, // Doing nothing related
        Selecting,  // Selecting selection
        Dragging    // Dragging selection
    };

    struct ImGuiNeoSequencerInternalData
    {
        ImVec2 TopLeftCursor = {0, 0};   // Cursor on top of whole widget
        ImVec2 TopBarStartCursor = {0, 0}; // Cursor on top, below Zoom slider
        ImVec2 StartValuesCursor = {0, 0}; // Cursor on top of values
        ImVec2 ValuesCursor = {0, 0}; // Current cursor position, used for values drawing
        // Window clip before BeginNeoSequencer applies its below-header clip.
        ImVec2 SequencerClipMin = {0, 0};
        ImVec2 SequencerClipMax = {0, 0};

        ImVec2 Size = {0, 0}; // Size of whole sequencer
        ImVec2 TopBarSize = {0, 0}; // Size of top bar without Zoom

        FrameIndexType StartFrame = 0;
        FrameIndexType EndFrame = 0;
        FrameIndexType OffsetFrame = 0; // Offset from start

        float ValuesWidth = 32.0f; // Width of biggest label in timeline, used for offset of timeline

        std::string SpanCaption;
        float SpanHoverDistance = FLT_MAX;
        FrameIndexType SpanBegin = 0, SpanEnd = 0;

        float FilledHeight = 0.0f; // Height of whole sequencer

        float Zoom = 1.0f;
        bool Panning = false;
        double PanStartOffset = 0.0;
        float PanStartMouse = 0.0f;

        ImGuiID Id;

        ImGuiID LastSelectedTimeline = 0;
        ImGuiID SelectedTimeline = 0;
        bool LastTimelineOpenned = false;

        ImVector<ImGuiID> TimelineStack;
        ImVector<ImGuiID> GroupStack;
        ImVector<ImVec2> GroupOrigins;
        ImGuiID LastGroupHeaderId = 0;
        ImVec2 LastGroupHeaderCursor{};
        float LastGroupHeaderHeight = 0;

        FrameIndexType CurrentFrame = 0;
        double DisplayFrame = 0, DragFrame = 0;
        bool DragFrameChanged = false;
        bool HoldingCurrentFrame = false; // Are we draging current frame?
        ImVec4 CurrentFrameColor; // Color of current frame, we have to save it because we render on EndNeoSequencer, but process at BeginneoSequencer

        bool HoldingZoomSlider = false;

        //Selection
        ImVector<ImGuiID> Selection; // Contains ids of keyframes
        std::vector<std::uint64_t> SpanSelection; // Stable caller-provided IDs for selectable timeline spans.
        ImVec2 SelectionMouseStart = {0, 0};
        SelectionState StateOfSelection = SelectionState::Idle;
        ImVec2 DraggingMouseStart = {0, 0};
        bool StartDragging = true;
        ImVector<int32_t> DraggingSelectionStart; // Contains start values of all selection elements
        bool DraggingEnabled = true;
        bool SelectionEnabled = true;
        // A selectable timeline item already handled this frame's click.
        // Prevent processSelection from treating an item click as a blank-area
        // marquee and clearing the independent span selection.
        bool SelectionItemClickHandledThisFrame = false;
        bool BackgroundSelectionClearedThisFrame = false;
        bool IsSelectionRightClicked = false;

        //Last keyframe data
        bool IsLastKeyframeHovered = false;
        bool IsLastKeyframeSelected = false;
        bool IsLastKeyframeRightClicked = false;

        //Deletion
        bool DeleteDataDirty = false;
        bool DeleteEnabled = true;
        ImVector<ImGuiNeoTimelineKeyframes> SelectionData;
    };

    static ImGuiNeoSequencerStyle style; // NOLINT(cert-err58-cpp)

    //Global context stuff
    static bool inSequencer = false;
    static bool fitNextSequencer = false;
    void SetNextNeoSequencerFit() { fitNextSequencer = true; }

    static bool viewNextSequencer = false;
    static FrameIndexType nextViewStart = 0, nextViewEnd = 1;
    void SetNextNeoSequencerView(FrameIndexType start, FrameIndexType end)
    {
        nextViewStart = start;
        nextViewEnd = ImMax(start, end);
        viewNextSequencer = true;
    }
    // Navigate the existing view rather than modifying demo/keyframe times.
    static void navigateView(ImGuiNeoSequencerInternalData& context)
    {
        const double total = ImMax(1.0, double(context.EndFrame) - context.StartFrame + 1.0);
        const float width = ImMax(1.0f, context.Size.x - context.ValuesWidth);
        const auto& io = GetIO();
        const ImRect bounds(context.TopLeftCursor, context.TopLeftCursor + context.Size);
        const bool hovered = IsWindowHovered() && bounds.Contains(io.MousePos);
        if (fitNextSequencer)
        {
            context.Zoom = 1.0f;
            context.OffsetFrame = 0;
            fitNextSequencer = false;
        }
        if (viewNextSequencer)
        {
            const double span = ImMax(1.0, double(nextViewEnd) - nextViewStart + 1);
            context.Zoom = float(ImClamp(total / span, 1.0, total));
            context.OffsetFrame =
                FrameIndexType(ImClamp(double(nextViewStart) - context.StartFrame, 0.0, total - 1));
            viewNextSequencer = false;
        }
        // Claim every hovered frame, including at zoom limits and while dragging.
        // ImGui dispatches window scrolling at NewFrame, before this frame's wheel handler.
        if (hovered)
        {
            SetKeyOwner(ImGuiKey_MouseWheelY, context.Id);
            SetKeyOwner(ImGuiKey_MouseWheelX, context.Id);
        }
        if (hovered && context.StateOfSelection == SelectionState::Idle && !context.HoldingCurrentFrame &&
            !context.HoldingZoomSlider)
        {
            if (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f)
            {
                SetKeyOwner(ImGuiKey_MouseWheelY, context.Id);
                SetKeyOwner(ImGuiKey_MouseWheelX, context.Id);
                if (io.KeyShift || io.MouseWheelH != 0.0f)
                    context.OffsetFrame += FrameIndexType((io.MouseWheelH - io.MouseWheel) * total / context.Zoom * 0.1);
                else if (io.KeyAlt)
                    SetScrollY(ImClamp(GetScrollY() - io.MouseWheel * GetTextLineHeightWithSpacing() * 3.0f,
                        0.0f, GetScrollMaxY()));
                else
                {
                    const double at = ImClamp(double((io.MousePos.x - context.TopBarStartCursor.x - context.ValuesWidth) / width), 0.0, 1.0);
                    const double oldSpan = total / context.Zoom;
                    context.Zoom = ImClamp(context.Zoom * powf(1.2f, io.MouseWheel), 1.0f, float(total));
                    context.OffsetFrame += FrameIndexType(llround(at * (oldSpan - total / context.Zoom)));
                }
            }
            if (IsMouseClicked(ImGuiMouseButton_Middle))
            {
                context.Panning = true;
                context.PanStartOffset = context.OffsetFrame;
                context.PanStartMouse = io.MousePos.x;
            }
        }
        if (!IsMouseDown(ImGuiMouseButton_Middle)) context.Panning = false;
        if (context.Panning)
        {
            context.OffsetFrame = FrameIndexType(llround(context.PanStartOffset - (io.MousePos.x - context.PanStartMouse) * total / (context.Zoom * width)));
            SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        const auto maxOffset = FrameIndexType(ImMax(0.0, total - ceil(total / context.Zoom)));
        context.OffsetFrame = ImClamp(context.OffsetFrame, FrameIndexType(0), maxOffset);
    }

    // Height of timeline right now
    static float currentTimelineHeight = 0.0f;

    // Current active sequencer
    static ImGuiID currentSequencer;

    // Current timeline depth, used for offset of label
    static uint32_t currentTimelineDepth = 0;

    static ImVector<ImGuiColorMod> sequencerColorStack;

    // Data of all sequencers, this is main c++ part and I should create C alternative or use imgui ImVector or something
    static std::unordered_map<ImGuiID, ImGuiNeoSequencerInternalData> sequencerData;

    void GetNeoSequencerView(FrameIndexType *startFrame, FrameIndexType *endFrame)
    {
        IM_ASSERT(inSequencer);
        const auto& context = sequencerData.at(currentSequencer);
        *startFrame = context.StartFrame + context.OffsetFrame;
        *endFrame = ImMin(context.EndFrame, *startFrame + FrameIndexType(ceil((double(context.EndFrame) - context.StartFrame + 1.0) / context.Zoom)) - 1);
    }

    static ImVector<ImGuiNeoKeyframeDuplicate> keyframeDuplicates;
    // Per-timeline counter for keyframe labels (0,1,2,...) shown under keyframes
    static int keyLabelCounter = 0;

    ///////////// STATIC HELPERS ///////////////////////

    static float getPerFrameWidth(ImGuiNeoSequencerInternalData& context)
    {
        return GetPerFrameWidth(context.Size.x, context.ValuesWidth, context.EndFrame, context.StartFrame,
                                context.Zoom);
    }

    static float getKeyframePositionX(FrameIndexType frame, ImGuiNeoSequencerInternalData& context)
    {
        const auto perFrameWidth = getPerFrameWidth(context);
        return (float) (frame - context.OffsetFrame - context.StartFrame) * perFrameWidth;
    }

    // These helpers deliberately share the exact mapping used by keyframes and NeoTimelineSpan.
    bool GetNeoSequencerHeaderRect(ImVec2 *min, ImVec2 *max)
    {
        IM_ASSERT(inSequencer);
        if (!min || !max) return false;
        auto &context = sequencerData.at(currentSequencer);
        const float left = context.StartValuesCursor.x + GetStyle().FramePadding.x + context.ValuesWidth;
        const float right = context.TopLeftCursor.x + context.Size.x;
        const float top = context.TopBarStartCursor.y;
        const float bottom = top + context.TopBarSize.y;
        min->x = ImMax(left, context.SequencerClipMin.x);
        min->y = ImMax(top, context.SequencerClipMin.y);
        max->x = ImMin(right, context.SequencerClipMax.x);
        max->y = ImMin(bottom, context.SequencerClipMax.y);
        return max->x > min->x && max->y > min->y;
    }

    bool GetNeoSequencerFrameScreenX(FrameIndexType frame, float *x)
    {
        IM_ASSERT(inSequencer);
        if (!x) return false;
        auto &context = sequencerData.at(currentSequencer);
        const float step = getPerFrameWidth(context);
        if (!std::isfinite(step) || step <= 0.0f) return false;
        const float left = context.StartValuesCursor.x + GetStyle().FramePadding.x + context.ValuesWidth;
        *x = left + getKeyframePositionX(frame, context);
        return std::isfinite(*x);
    }

    bool GetNeoSequencerFrameFromScreenX(float x, FrameIndexType *frame)
    {
        IM_ASSERT(inSequencer);
        if (!frame || !std::isfinite(x)) return false;
        auto &context = sequencerData.at(currentSequencer);
        const float step = getPerFrameWidth(context);
        if (!std::isfinite(step) || step <= 0.0f || !std::isfinite(context.Zoom) || context.Zoom <= 0.0f)
            return false;
        const float left = context.StartValuesCursor.x + GetStyle().FramePadding.x + context.ValuesWidth;
        const FrameIndexType viewStart = context.StartFrame + context.OffsetFrame;
        const double viewCount = ceil((double(context.EndFrame) - context.StartFrame + 1.0) / context.Zoom);
        const FrameIndexType viewEnd = static_cast<FrameIndexType>(ImMin(
            double(context.EndFrame), double(viewStart) + ImMax(1.0, viewCount) - 1.0));
        const double tick = double(context.StartFrame) + context.OffsetFrame +
            floor((double(x) - left) / double(step) + 0.5);
        *frame = static_cast<FrameIndexType>(ImClamp(tick, double(viewStart), double(viewEnd)));
        return true;
    }

    static float getWorkTimelineWidth(ImGuiNeoSequencerInternalData& context)
    {
        const auto perFrameWidth = getPerFrameWidth(context);
        return context.Size.x - context.ValuesWidth - perFrameWidth;
    }

    // Dont pull frame from context, its used for dragging
    static ImRect getCurrentFrameBB(double frame, ImGuiNeoSequencerInternalData& context)
    {
        const auto& imStyle = GetStyle();
        const auto width = style.CurrentFramePointerSize * GetIO().FontGlobalScale;
        const auto cursor = context.TopBarStartCursor +
                            ImVec2{context.ValuesWidth + imStyle.FramePadding.x - width / 2.0f, 0};
        const auto currentFrameCursor =
            cursor +
            ImVec2{float((frame - context.OffsetFrame - context.StartFrame) * getPerFrameWidth(context)), 0};

        float pointerHeight = style.CurrentFramePointerSize * 2.5f;
        ImRect rect{currentFrameCursor,
                    currentFrameCursor + ImVec2{width, pointerHeight * GetIO().FontGlobalScale}};

        return rect;
    }

    static void processCurrentFrame(FrameIndexType* frame, ImGuiNeoSequencerInternalData& context)
    {
        context.DragFrameChanged = false;
        auto pointerRect = getCurrentFrameBB(
            *frame == context.CurrentFrame ? context.DisplayFrame : double(*frame), context);
        pointerRect.Min -= ImVec2{2.0f, 2.0f};
        pointerRect.Max += ImVec2{2.0f, 2.0f};

        const auto& imStyle = GetStyle();

        const auto timelineXmin = context.TopBarStartCursor.x + context.ValuesWidth + imStyle.FramePadding.x;

        const ImVec2 timelineXRange = {timelineXmin, // min
                                       timelineXmin + context.Size.x - context.ValuesWidth};

        // Widen the playhead hit region to match the bookmark pin's click width.
        pointerRect.Min.x -= 6.0f;
        pointerRect.Max.x += 6.0f;
        const auto hovered =
            ItemHoverable(pointerRect, GetCurrentWindow()->GetID("##_top_selector_neo"), ImGuiItemFlags_None);

        context.CurrentFrameColor = GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_FramePointer);

        if (hovered && !context.HoldingZoomSlider)
        {
            context.CurrentFrameColor =
                GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_FramePointerHovered);
        }

        if (context.HoldingCurrentFrame)
        {
            if (IsMouseDragging(ImGuiMouseButton_Left, 0.0f) && getWorkTimelineWidth(context) > 0)
            {
                const auto mousePosX = GetMousePos().x;
                const auto v = mousePosX - timelineXRange.x; // Subtract min

                const auto normalized =
                    v / getWorkTimelineWidth(context); // Divide by width to remap to 0 - 1 range

                const auto clamped = ImClamp(normalized, 0.0f, 1.0f);

                const auto viewSize = (float)(context.EndFrame - context.StartFrame) / context.Zoom;

                const auto frameViewVal = (float)context.StartFrame + (clamped * (float)viewSize);

                const double firstVisible = double(context.StartFrame) + context.OffsetFrame;
                const double lastVisible =
                    ImMin(double(context.EndFrame),
                          firstVisible + double(context.EndFrame - context.StartFrame) / context.Zoom);
                context.DragFrame =
                    ImClamp(firstVisible + double(v) / getPerFrameWidth(context), firstVisible, lastVisible);
                context.DragFrameChanged = true;
                const auto finalFrame = (FrameIndexType)round(frameViewVal) + context.OffsetFrame;

                context.CurrentFrameColor =
                    GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_FramePointerPressed);

                *frame = finalFrame;
            }

            if (!IsMouseDown(ImGuiMouseButton_Left))
            {
                context.HoldingCurrentFrame = false;
                context.CurrentFrameColor = GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_FramePointer);
            }
        }

        if (hovered && IsMouseDown(ImGuiMouseButton_Left) && !context.HoldingCurrentFrame &&
            !context.HoldingZoomSlider)
        {
            context.HoldingCurrentFrame = true;
            context.CurrentFrameColor =
                GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_FramePointerPressed);
        }

        context.CurrentFrame = *frame;
        context.DisplayFrame = *frame;
    }

    static void finishPreviousTimeline(ImGuiNeoSequencerInternalData& context)
    {
        context.ValuesCursor = {context.TopBarStartCursor.x, context.ValuesCursor.y};
        currentTimelineHeight = 0.0f;
    }

    static ImColor getKeyframeColor(ImGuiNeoSequencerInternalData& context, bool hovered, bool inSelection)
    {
        if (inSelection)
        {
            return ColorConvertFloat4ToU32(GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_KeyframeSelected));
        }

        return hovered ?
               ColorConvertFloat4ToU32(
                       GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_KeyframeHovered)) :
               ColorConvertFloat4ToU32(GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_Keyframe));
    }

    static void addKeyframeToDeleteData(int32_t value, ImGuiNeoSequencerInternalData& context, const ImGuiID timelineId)
    {
        bool foundTimeline = false;
        for (auto&& val: context.SelectionData)
        {
            if (val.TimelineID == timelineId)
            {
                foundTimeline = true;
                if (!val.KeyframesToDelete.contains(value))
                    val.KeyframesToDelete.push_back(value);
                break;
            }
        }

        if (!foundTimeline)
        {
            context.SelectionData.push_back({});
            auto& data = context.SelectionData.back();
            data.TimelineID = timelineId;
            data.KeyframesToDelete.push_back(value);
        }
    }

    static bool
    getKeyframeInSelection(int32_t value, ImGuiID id, ImGuiNeoSequencerInternalData& context, const ImRect bb)
    {
        //TODO(matej.vrba): This is kinda slow, it works for smaller data sample, but for bigger sample it should be changed to hashset
        const ImGuiID timelineId = context.TimelineStack.back();

        if (context.DeleteDataDirty && context.Selection.contains(id))
        {
            addKeyframeToDeleteData(value, context, timelineId);
        }

        if (context.StateOfSelection != SelectionState::Selecting)
        {
            return context.Selection.contains(id);
        }

        ImRect sel = {context.SelectionMouseStart, GetMousePos()};

        if (sel.Min.y > sel.Max.y)
        {
            ImVec2 tmp = sel.Min;
            sel.Min = sel.Max;
            sel.Max = tmp;
        }

        if (sel.Min.x > sel.Max.x)
        {
            float tmp = sel.Min.x;
            sel.Min.x = sel.Max.x;
            sel.Max.x = tmp;
        }

        const bool overlaps = bb.Overlaps(sel);

        const bool forceRemove = IsKeyDown(style.ModRemoveKey);
        const bool forceAdd = IsKeyDown(style.ModAddKey);


        auto removeKeyframe = [&]()
        {
            for (auto&& val: context.SelectionData)
            {
                if (val.TimelineID == timelineId)
                {
                    val.KeyframesToDelete.find_erase(value);
                    break;
                }
            }
            context.Selection.find_erase(id);
        };

        if (overlaps)
        {
            if (forceRemove)
            {
                removeKeyframe();
                return context.Selection.contains(id);
            } else
            {
                if (!context.Selection.contains(id))
                {
                    addKeyframeToDeleteData(value, context, timelineId);

                    context.Selection.push_back(id);
                }
            }
        } else
        {
            if (!forceRemove && !forceAdd)
            {
                removeKeyframe();
            } else
            {
                return context.Selection.contains(id);
            }
        }
        return overlaps;
    }

    static ImGuiID getKeyframeID(int32_t* frame)
    {
        return GetCurrentWindow()->GetID(frame);
    }

    static bool createKeyframe(int32_t* frame)
    {
        const auto& imStyle = GetStyle();
        auto& context = sequencerData[currentSequencer];

        const auto timelineOffset = getKeyframePositionX(*frame, context);

        float offset = 0.0f;

        for (auto&& duplicateData: keyframeDuplicates)
        {
            if (duplicateData.Frame == *frame)
            {
                offset = (float) duplicateData.Count * style.CollidedKeyframeOffset;
                duplicateData.Count++;
            }
        }

        if (offset < style.CollidedKeyframeOffset)
        {
            keyframeDuplicates.push_back({});
            keyframeDuplicates.back().Frame = *frame;
            keyframeDuplicates.back().Count = 1;
        }

        const auto pos = ImVec2{context.StartValuesCursor.x + imStyle.FramePadding.x, context.ValuesCursor.y} +
                         ImVec2{timelineOffset + context.ValuesWidth + offset, 0};

        const auto bbPos = pos - ImVec2{currentTimelineHeight / 2, 0};

        const ImRect bb = {bbPos, bbPos + ImVec2{currentTimelineHeight, currentTimelineHeight}};

        const auto drawList = ImGui::GetWindowDrawList();

        const ImGuiID id = getKeyframeID(frame);

        bool hovered = ItemHoverable(bb, id, ImGuiItemFlags_None);

        // Plain-clicking an unselected keyframe replaces the selection. Clicking
        // an already-selected keyframe preserves the group so dragging any member
        // moves every selected keyframe together. Shift adds; Ctrl toggles.
        if (context.SelectionEnabled && hovered && IsMouseClicked(ImGuiMouseButton_Left))
        {
            context.SelectionItemClickHandledThisFrame = true;
            const ImGuiID timelineId = context.TimelineStack.back();
            const bool add = IsKeyDown(style.ModAddKey);
            const bool remove = IsKeyDown(style.ModRemoveKey);
            const bool wasSelected = context.Selection.contains(id);
            context.StateOfSelection = SelectionState::Idle;
            context.SelectionMouseStart = ImVec2(0, 0);
            if (remove && wasSelected)
            {
                context.Selection.find_erase(id);
                for (auto &selection : context.SelectionData)
                    if (selection.TimelineID == timelineId)
                        selection.KeyframesToDelete.find_erase(*frame);
            }
            else if (!wasSelected)
            {
                if (!add && !remove)
                {
                    context.Selection.clear();
                    context.SelectionData.clear();
                }
                context.Selection.push_back(id);
                addKeyframeToDeleteData(*frame, context, timelineId);
            }
        }

        if (context.SelectionEnabled && context.Selection.contains(id) &&
            (context.StateOfSelection != SelectionState::Selecting))
        {
            // process dragging
            if (bb.Contains(GetMousePos()) && IsMouseClicked(ImGuiMouseButton_Left) &&
                !IsKeyDown(style.ModAddKey) && !IsKeyDown(style.ModRemoveKey) &&
                context.StateOfSelection != SelectionState::Dragging &&
                context.DraggingEnabled)
            {
                //Start dragging
                context.StartDragging = true;
            }

            if (context.StateOfSelection == SelectionState::Dragging)
            {
                ImGuiID* it = context.Selection.find(id);
                int32_t index = context.Selection.index_from_ptr(it);

                if (context.DraggingSelectionStart.size() < index + 1 || context.DraggingSelectionStart[index] == -1)
                {
                    if (context.DraggingSelectionStart.size() < index + 1)
                    {
                        context.DraggingSelectionStart.resize(index + 1, -1);
                    }

                    context.DraggingSelectionStart[index] = *frame;
                }
                float mouseDelta = GetMousePos().x - context.DraggingMouseStart.x;

                // How many pixels one frame takes at current zoom & layout:
                const float perFrame = getPerFrameWidth(context);

                // Convert mouse pixels -> frame delta (rounded)
                const int32_t offsetA = (int32_t)roundf(mouseDelta / perFrame);

                const int32_t minFrame = (int32_t)(context.StartFrame + context.OffsetFrame);
                const int32_t maxFrame = (int32_t)(context.EndFrame   + context.OffsetFrame);

                *frame = ImClamp(context.DraggingSelectionStart[index] + offsetA, minFrame, maxFrame);
            }
        }

        const bool inSelection = getKeyframeInSelection(*frame, id, context, bb);

        context.IsLastKeyframeSelected = inSelection;

        const int labelIndex = keyLabelCounter++;
        if (timelineOffset >= 0.0f && bb.Overlaps(GetCurrentWindow()->ClipRect))
        {

            ImColor color = getKeyframeColor(context, hovered, inSelection);

            // Draw keyframe circle (slightly larger for readability)
            const float radius = ImMax(currentTimelineHeight * 0.40f, 5.0f);
            const ImVec2 center = pos + ImVec2{0, currentTimelineHeight / 2.f};
            drawList->AddCircleFilled(center, radius, color, 4);

            // Draw numeric label centered on the keyframe (no extra vertical space needed)
            char lbl[16];
            snprintf(lbl, sizeof(lbl), "%d", labelIndex);
            const ImVec2 textSize = CalcTextSize(lbl);
            ImVec2 textPos = ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f);
            drawList->AddText(textPos, IM_COL32_WHITE, lbl);
        }

        context.IsLastKeyframeHovered = hovered;
        context.IsLastKeyframeRightClicked = hovered && IsMouseClicked(ImGuiMouseButton_Right);

        if (context.Selection.contains(id) && context.IsLastKeyframeRightClicked)
        {
            context.IsSelectionRightClicked = true;
        }

        return true;
    }

    static uint32_t idCounter = 0;
    static char idBuffer[16];

    const char* generateID()
    {
        idBuffer[0] = '#';
        idBuffer[1] = '#';
        memset(idBuffer + 2, 0, 14);
        snprintf(idBuffer + 2, 14, "%o", idCounter++);

        return &idBuffer[0];
    }

    void resetID()
    {
        idCounter = 0;
    }

    static void renderCurrentFrame(ImGuiNeoSequencerInternalData& context)
    {
        const auto bb = getCurrentFrameBB(context.DisplayFrame, context);

        const auto drawList = ImGui::GetWindowDrawList();

        RenderNeoSequencerCurrentFrame(
                GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_FramePointerLine),
                context.CurrentFrameColor,
                bb,
                context.Size.y - context.TopBarSize.y,
                style.CurrentFrameLineWidth,
                drawList
        );
    }

    static float calculateZoomBarHeight()
    {
        const auto& imStyle = GetStyle();
        return GetFontSize() * style.ZoomHeightScale + imStyle.FramePadding.y * 2.0f;
    }

    static void
    processAndRenderZoom(ImGuiNeoSequencerInternalData& context, const ImVec2& cursor, bool allowEditingLength,
                         FrameIndexType* start,
                         FrameIndexType* end)
    {
        const auto& imStyle = GetStyle();
        ImGuiWindow* window = GetCurrentWindow();

        const auto zoomHeight = calculateZoomBarHeight();

        auto* drawList = GetWindowDrawList();

        //Input width
        const auto inputWidth = CalcTextSize("123456").x;

        const auto inputWidthWithPadding = inputWidth + imStyle.ItemSpacing.x;

        const auto cursorV = allowEditingLength ? cursor + ImVec2{inputWidthWithPadding, 0}
                                                : cursor;

        const auto size = allowEditingLength ?
                          context.Size.x - 2 * inputWidthWithPadding :
                          context.Size.x;

        const ImRect bb{cursorV, cursorV + ImVec2{size, zoomHeight}};


        const auto zoomBarEndWithSpacing = ImVec2{bb.Max.x + imStyle.ItemSpacing.x, bb.Min.y};

        FrameIndexType startFrameVal = *start;
        FrameIndexType endFrameVal = *end;

        if (allowEditingLength)
        {
            const float sideOffset = imStyle.ItemSpacing.x / 2.0f;
            auto prevWindowCursor = window->DC.CursorPos;

            window->DC.CursorPos = cursor;

            window->DC.CursorPos.x += sideOffset;

            PushItemWidth(inputWidth);
            InputScalar("##input_start_frame", ImGuiDataType_U32, &startFrameVal, NULL, NULL, "%i",
                        allowEditingLength ? 0 : ImGuiInputTextFlags_ReadOnly);

            window->DC.CursorPos = ImVec2{zoomBarEndWithSpacing.x, cursor.y};
            window->DC.CursorPos.x -= sideOffset;

            PushItemWidth(inputWidth);
            InputScalar("##input_end_frame", ImGuiDataType_U32, &endFrameVal, NULL, NULL, "%i",
                        allowEditingLength ? 0 : ImGuiInputTextFlags_ReadOnly);

            window->DC.CursorPos = prevWindowCursor;
        }

        //if (startFrameVal < 0)
        //    startFrameVal = (int32_t) *start;
//
        //if (endFrameVal < 0)
        //    endFrameVal = (int32_t) *end;

        if (endFrameVal <= startFrameVal)
            endFrameVal = (int32_t) *end;

        *start = startFrameVal;
        *end = endFrameVal;

        //drawList->AddText(startFrameTextCursor + ImVec2{frameNumberBorderSize.x, 0} - ImVec2{numberTextWidth,0},IM_COL32_WHITE,numberText);

        //Background
        drawList->AddRectFilled(bb.Min, bb.Max,
                                ColorConvertFloat4ToU32(GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_ZoomBarBg)),
                                10.0f);

        const auto baseWidth = bb.GetSize().x -
                               imStyle.ItemInnerSpacing.x; //There is just half spacing applied, doing it normally makes big gap on sides

        const auto sliderHeight = bb.GetSize().y - imStyle.ItemInnerSpacing.y;

        const auto sliderWidth = baseWidth / context.Zoom;

        const auto sliderMin = bb.Min + imStyle.ItemInnerSpacing / 2.0f;

        //const auto sliderMax = bb.Max - imStyle.ItemInnerSpacing / 2.0f;

        const auto sliderMaxWidth = baseWidth;

        const auto totalFrames = (*end - *start);

        const auto singleFrameWidthOffset = sliderMaxWidth / (float) totalFrames;

        const auto zoomSliderOffset = singleFrameWidthOffset * (float) context.OffsetFrame;

        const auto sliderStart = sliderMin + ImVec2{zoomSliderOffset, 0};

        const float sideSize = sliderHeight;

        const ImRect finalSliderBB{sliderStart, sliderStart + ImVec2{sliderWidth, sliderHeight}};

        const ImRect finalSliderInteractBB = {finalSliderBB.Min + ImVec2{sideSize, 0},
                                              finalSliderBB.Max - ImVec2{sideSize, 0}};


        const auto viewWidth = (uint32_t) ((float) totalFrames / context.Zoom);

        const bool hovered = ItemHoverable(bb, GetCurrentWindow()->GetID("##zoom_slider"), ImGuiItemFlags_None);

        if (hovered)
        {
            const auto newZoomWidth = (FrameIndexType) ceil((float) totalFrames / (context.Zoom));

            if (*start + context.OffsetFrame + newZoomWidth > *end)
                context.OffsetFrame = ImMax<FrameIndexType>(0, totalFrames - newZoomWidth);
        }

        if (context.HoldingZoomSlider)
        {
            if (IsMouseDragging(ImGuiMouseButton_Left, 0.01f))
            {
                const auto currentX = GetMousePos().x;

                const auto v = currentX - bb.Min.x;// Subtract min

                const auto normalized = v / bb.GetWidth(); //Divide by width to remap to 0 - 1 range

                const auto sliderWidthNormalized = 1.0f / context.Zoom;

                const auto singleFrameWidthOffsetNormalized = singleFrameWidthOffset / bb.GetWidth();

                FrameIndexType finalFrame = (FrameIndexType) ((float) (normalized - sliderWidthNormalized / 2.0f) /
                                                              singleFrameWidthOffsetNormalized);

                if (normalized - sliderWidthNormalized / 2.0f < 0.0f)
                {
                    finalFrame = 0;
                }


                if (normalized + sliderWidthNormalized / 2.0f > 1.0f)
                {
                    finalFrame = totalFrames - viewWidth;
                }


                context.OffsetFrame = finalFrame;
            }

            if (!IsMouseDown(ImGuiMouseButton_Left))
            {
                context.HoldingZoomSlider = false;
            }
        }

        if (hovered && IsMouseDown(ImGuiMouseButton_Left) && !context.HoldingCurrentFrame)
        {
            context.HoldingZoomSlider = true;
        }


        const auto res = ItemAdd(finalSliderInteractBB, 0);


        const auto viewStart = *start + context.OffsetFrame;
        const auto viewEnd = viewStart + viewWidth;

        if (res)
        {
            auto sliderColor = GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_ZoomBarSlider);

            if (IsItemHovered())
            {
                sliderColor = GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_ZoomBarSliderHovered);
            }

            //Render bar
            drawList->AddRectFilled(finalSliderBB.Min, finalSliderBB.Max, ColorConvertFloat4ToU32(sliderColor), 10.0f);

            const auto sliderCenter = finalSliderBB.GetCenter();

            char overlayTextBuffer[128];

            snprintf(overlayTextBuffer, sizeof(overlayTextBuffer), "%i - %i", viewStart, viewEnd);

            const auto overlaySize = CalcTextSize(overlayTextBuffer);

            drawList->AddText(sliderCenter - overlaySize / 2.0f, IM_COL32_WHITE, overlayTextBuffer);
        }
    }

    static void processSelection(ImGuiNeoSequencerInternalData& context)
    {
        context.DeleteDataDirty = false;

        if (context.StartDragging)
        {
            context.StateOfSelection = SelectionState::Dragging;
            context.DraggingMouseStart = GetMousePos();
            context.StartDragging = false;
            return;
        }

        if (context.SelectionItemClickHandledThisFrame)
        {
            context.SelectionItemClickHandledThisFrame = false;
            return;
        }

        const auto windowWorkRect = GetCurrentWindow()->ClipRect;

        const auto sequencerWorkRect = ImRect{
                context.TopBarStartCursor + ImVec2{context.ValuesWidth, context.TopBarSize.y},
                context.TopBarStartCursor + context.Size - ImVec2{0, context.TopBarSize.y}};

        if (IsMouseDown(ImGuiMouseButton_Left) && windowWorkRect.Contains(GetMousePos()) &&
            sequencerWorkRect.Contains(GetMousePos()))
        {
            // Not dragging yet
            switch (context.StateOfSelection)
            {
                case SelectionState::Idle:
                {
                    if (!IsWindowHovered() || !IsMouseClicked(ImGuiMouseButton_Left))
                        return;

                    context.SelectionMouseStart = GetMousePos();
                    if (!IsKeyDown(style.ModAddKey) && !IsKeyDown(style.ModRemoveKey))
                    {
                        context.SpanSelection.clear();
                        context.BackgroundSelectionClearedThisFrame = true;
                    }
                    context.StateOfSelection = SelectionState::Selecting;
                    break;
                }
                case SelectionState::Selecting:
                {
                    break;
                }
                case SelectionState::Dragging:
                {

                    break;
                }
            }
        } else
        {
            switch (context.StateOfSelection)
            {
                case SelectionState::Idle:
                {
                    break;
                }
                case SelectionState::Selecting:
                {
                    context.SelectionMouseStart = {0, 0};
                    context.StateOfSelection = SelectionState::Idle;
                    break;
                }
                case SelectionState::Dragging:
                {
                    context.DraggingSelectionStart.resize(0);
                    context.StateOfSelection = SelectionState::Idle;
                    context.DraggingMouseStart = {0, 0};
                    context.DeleteDataDirty = true;
                    for (auto&& t: context.SelectionData)
                        t.KeyframesToDelete.resize(0);
                    break;
                }
            }
        }
    }

    static void renderSelection(ImGuiNeoSequencerInternalData& context)
    {
        if (context.StateOfSelection != SelectionState::Selecting)
        {
            return;
        }
        const ImVec2 currentMousePosition = GetMousePos();

        auto* drawList = GetWindowDrawList();

        ImRect sel{context.SelectionMouseStart,
                   currentMousePosition};

        if (sel.Min.y > sel.Max.y)
        {
            ImVec2 tmp = sel.Min;
            sel.Min = sel.Max;
            sel.Max = tmp;
        }

        if (sel.Min.x > sel.Max.x)
        {
            float tmp = sel.Min.x;
            sel.Min.x = sel.Max.x;
            sel.Max.x = tmp;
        }

        if (sel.GetArea() < 32.0f)
            return;

        // Inner
        drawList->AddRectFilled(
                context.SelectionMouseStart,
                currentMousePosition,
                ColorConvertFloat4ToU32(style.Colors[ImGuiNeoSequencerCol_Selection])
        );

        // border
        drawList->AddRect(
                context.SelectionMouseStart,
                currentMousePosition,
                ColorConvertFloat4ToU32(style.Colors[ImGuiNeoSequencerCol_SelectionBorder]),
                0.0f,
                0,
                0.5f
        );
    }

    static bool groupBehaviour(const ImGuiID id, bool* open, const ImVec2 labelSize)
    {
        auto& context = sequencerData[currentSequencer];
        ImGuiWindow* window = GetCurrentWindow();

        const bool closable = open != nullptr;

        auto drawList = ImGui::GetWindowDrawList();
        const float arrowWidth = drawList->_Data->FontSize;
        const ImVec2 arrowSize = {arrowWidth, arrowWidth};
        const ImRect arrowBB = {
                context.ValuesCursor,
                context.ValuesCursor + arrowSize
        };
        const ImVec2 groupBBMin = {context.ValuesCursor + ImVec2{arrowSize.x, 0.0f}};
        const ImRect groupBB = {
                groupBBMin,
                groupBBMin + labelSize
        };
        const ImGuiID arrowID = window->GetID(generateID());
        const auto addArrowRes = ItemAdd(arrowBB, arrowID);
        if (addArrowRes)
        {
            if (IsItemClicked() && closable)
                (*open) = !(*open);
        }

        const auto addGroupRes = ItemAdd(groupBB, id);
        if (addGroupRes)
        {
            if (IsItemClicked())
            {
                context.LastSelectedTimeline = context.SelectedTimeline;
                context.SelectedTimeline = context.SelectedTimeline == id ? 0 : id;
            }
        }
        const float width = groupBB.Max.x - arrowBB.Min.x;
        context.ValuesWidth = ImMin(std::max(context.ValuesWidth, width),
                                    ImMax(32.0f, context.Size.x * 0.35f)); // Make left panel wide enough
        return addGroupRes && addArrowRes;
    }

    static bool timelineBehaviour(const ImGuiID id, const ImVec2 labelSize)
    {
        auto& context = sequencerData[currentSequencer];
        //ImGuiWindow *window = GetCurrentWindow();

        const ImRect groupBB = {
                context.ValuesCursor,
                context.ValuesCursor + labelSize
        };

        const auto addGroupRes = ItemAdd(groupBB, id);
        if (addGroupRes)
        {
            if (IsItemClicked())
            {
                context.LastSelectedTimeline = context.SelectedTimeline;
                context.SelectedTimeline = context.SelectedTimeline == id ? 0 : id;
            }
        }
        const float width = groupBB.Max.x - groupBB.Min.x;
        context.ValuesWidth = ImMin(std::max(context.ValuesWidth, width),
                                    ImMax(32.0f, context.Size.x * 0.35f)); // Make left panel wide enough

        return addGroupRes;
    }

    ////////////////////////////////////

    const ImVec4& GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol idx)
    {
        return GetNeoSequencerStyle().Colors[idx];
    }

    ImGuiNeoSequencerStyle& GetNeoSequencerStyle()
    {
        return style;
    }

    bool
    BeginNeoSequencer(const char* idin, FrameIndexType* frame, FrameIndexType* startFrame, FrameIndexType* endFrame,
                      const ImVec2& size,
                      ImGuiNeoSequencerFlags flags)
    {
        IM_ASSERT(!inSequencer && "Called when while in other NeoSequencer, that won't work, call End!");
        IM_ASSERT(*startFrame < *endFrame && "Start frame must be smaller than end frame");

        static char childNameStorage[64];
        snprintf(childNameStorage, sizeof(childNameStorage), "##%s_child_wrapper", idin);
        const bool openChild = BeginChild(childNameStorage);

        if (!openChild)
        {
            EndChild();
            return openChild;
        }

        //ImGuiContext &g = *GImGui;
        ImGuiWindow* window = GetCurrentWindow();
        const auto& imStyle = GetStyle();
        //auto &neoStyle = GetNeoSequencerStyle();

        if (inSequencer)
            return false;

        if (window->SkipItems)
            return false;

        const auto drawList = GetWindowDrawList();

        const auto cursor = GetCursorScreenPos();
        const auto area = ImGui::GetContentRegionAvail();

        const auto cursorBasePos = GetCursorScreenPos() + window->Scroll;

        PushID(idin);
        const auto id = window->IDStack[window->IDStack.size() - 1];

        inSequencer = true;

        auto& context = sequencerData[id];
        context.Id = id;
        context.SelectionItemClickHandledThisFrame = false;
        context.BackgroundSelectionClearedThisFrame = false;

        auto realSize = ImFloor(size);
        if (realSize.x <= 0.0f)
            realSize.x = ImMax(4.0f, area.x);
        if (realSize.y <= 0.0f)
            realSize.y = ImMax(4.0f, context.FilledHeight);

        const bool showZoom = !(flags & ImGuiNeoSequencerFlags_HideZoom);
        const bool headerAlwaysVisible = (flags & ImGuiNeoSequencerFlags_AlwaysShowHeader);
        context.SelectionEnabled = (flags & ImGuiNeoSequencerFlags_EnableSelection);
        context.DraggingEnabled = context.SelectionEnabled && (flags & ImGuiNeoSequencerFlags_Selection_EnableDragging);
        context.DeleteEnabled = context.SelectionEnabled && (flags & ImGuiNeoSequencerFlags_Selection_EnableDeletion);

        context.TopLeftCursor = headerAlwaysVisible ? cursorBasePos : cursor;

        // If Zoom is shown, we offset it by height of Zoom bar + padding
        context.TopBarStartCursor = showZoom ? context.TopLeftCursor +
                                               ImVec2{0, calculateZoomBarHeight()}
                                             : context.TopLeftCursor;
        context.StartFrame = *startFrame;
        context.EndFrame = *endFrame;
        context.Size = realSize;
        context.ValuesWidth = ImMin(context.ValuesWidth, ImMax(32.0f, context.Size.x * 0.35f));

        context.TopBarSize = ImVec2(context.Size.x, style.TopBarHeight);

        if (context.TopBarSize.y <= 0.0f)
            context.TopBarSize.y = CalcTextSize("100").y + imStyle.FramePadding.y * 2.0f;

        currentSequencer = window->IDStack[window->IDStack.size() - 1];

        navigateView(context);

        auto backgroundSize = context.Size;
        const float topCut = abs(context.TopLeftCursor.y - cursor.y);
        backgroundSize.y = backgroundSize.y - (topCut);

        RenderNeoSequencerBackground(GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_Bg), context.TopLeftCursor,
                                     backgroundSize,
                                     drawList, style.SequencerRounding);


        RenderNeoSequencerTopBarBackground(GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_TopBarBg),
                                           context.TopBarStartCursor, context.TopBarSize,
                                           drawList, style.SequencerRounding);


        RenderNeoSequencerTopBarOverlay(context.Zoom, context.ValuesWidth, context.StartFrame, context.EndFrame,
                                        context.OffsetFrame,
                                        context.TopBarStartCursor, context.TopBarSize, drawList,
                                        style.TopBarShowFrameLines, style.TopBarShowFrameTexts, style.MaxSizePerTick);

        if (showZoom)
            processAndRenderZoom(context, context.TopLeftCursor, flags & ImGuiNeoSequencerFlags_AllowLengthChanging,
                                 startFrame, endFrame);

        if (context.Size.y < context.FilledHeight)
            context.Size.y = context.FilledHeight;

        context.FilledHeight = context.TopBarSize.y + style.TopBarSpacing +
                               (showZoom ? calculateZoomBarHeight() : 0.0f);

        context.StartValuesCursor = cursor + ImVec2{0, context.TopBarSize.y + style.TopBarSpacing};
        if (showZoom)
            context.StartValuesCursor = context.StartValuesCursor + ImVec2{0, calculateZoomBarHeight()};
        context.ValuesCursor = context.StartValuesCursor;

        processCurrentFrame(frame, context);

        //if (enableSelection)
        //processSelection(context);

        // Preserve the child-window clip so callers can draw in the fixed header
        // even though BeginNeoSequencer clips subsequent drawing below it.
        context.SequencerClipMin = drawList->GetClipRectMin();
        context.SequencerClipMax = drawList->GetClipRectMax();

        const auto clipMin = context.TopBarStartCursor + ImVec2(0, context.TopBarSize.y);

        // No extra bottom clipping needed when labels are drawn on-keyframe
        const float labelBottomPad = 0.0f;
        drawList->PushClipRect(clipMin,
                               clipMin + backgroundSize - ImVec2(0, context.TopBarSize.y) -
                               ImVec2{0, GetFontSize() * style.ZoomHeightScale} + ImVec2{0, labelBottomPad}, true);

        return true;
    }

    void EndNeoSequencer()
    {
        IM_ASSERT(inSequencer && "Called end sequencer when BeginSequencer didnt return true or wasn't called at all!");
        IM_ASSERT(sequencerData.count(currentSequencer) != 0 && "Ended sequencer has no context!");

        auto& context = sequencerData[currentSequencer];
        IM_ASSERT(context.TimelineStack.empty() && "Missmatch in timeline Begin / End");

        if (context.SelectionEnabled)
            processSelection(context);

        context.LastSelectedTimeline = context.SelectedTimeline;
        context.IsSelectionRightClicked = false;

        // Major/minor grid lines cross all visible tracks, including clip
        // spans. Keep them faint beneath selection and playhead feedback.
        const auto &ruler = style.Ruler;
        const double ipt = style.RulerTickInterval;
        const double perFrame = GetPerFrameWidth(
            context.Size.x, context.ValuesWidth, context.EndFrame, context.StartFrame, context.Zoom);
        const float gridLeft = context.StartValuesCursor.x + GetStyle().FramePadding.x + context.ValuesWidth;
        const float gridRight = context.TopLeftCursor.x + context.Size.x;
        const float gridTop = context.StartValuesCursor.y;
        const float gridBottom = context.ValuesCursor.y;
        if (ruler.Valid() && perFrame > 0.0 && gridBottom > gridTop && gridRight > gridLeft) {
            auto *draw = GetWindowDrawList();
            draw->PushClipRect({gridLeft, gridTop}, {gridRight, gridBottom}, true);
            if (ruler.Mode != 0 && ipt > 0.0 && std::isfinite(ipt)) {
                const double pixelsPerSecond = perFrame / ipt;
                const double start = (double(context.StartFrame) + context.OffsetFrame) * ipt;
                const double end = start + (gridRight - gridLeft) / pixelsPerSecond;
                if (pixelsPerSecond > 0.0 && std::isfinite(pixelsPerSecond)) {
                    for (const auto &mark : advancedfx::TimelineRulerMarks(ruler, start, end, pixelsPerSecond, 8.0)) {
                        const float x = gridLeft + float((mark.Time - start) * pixelsPerSecond);
                        const ImU32 color = mark.Kind == 2 ? IM_COL32(210, 225, 245, 72)
                            : mark.Kind == 1 ? IM_COL32(175, 195, 220, 42)
                            : IM_COL32(145, 165, 190, 22);
                        draw->AddLine({x, gridTop}, {x, gridBottom}, color);
                    }
                }
            } else {
                double primaryFrames = 1.0;
                double majorFrames = 10.0;
                while (perFrame * primaryFrames < 8.0) {
                    primaryFrames *= 10.0;
                    majorFrames *= 10.0;
                }
                const double viewStart = double(context.StartFrame) + context.OffsetFrame;
                const double viewCount = ceil((double(context.EndFrame) - context.StartFrame + 1.0) / context.Zoom);
                const double viewEnd = ImMin(double(context.EndFrame), viewStart + ImMax(1.0, viewCount) - 1.0);
                double frame = ceil(viewStart / primaryFrames) * primaryFrames;
                for (; frame <= viewEnd; frame += primaryFrames) {
                    const bool major = std::fmod(frame, majorFrames) < 0.5;
                    const float x = gridLeft + float((frame - viewStart) * perFrame);
                    draw->AddLine({x, gridTop}, {x, gridBottom},
                        major ? IM_COL32(210, 225, 245, 62) : IM_COL32(145, 165, 190, 24),
                        major ? 1.0f : 1.0f);
                }
            }
            draw->PopClipRect();
        }

        if (context.SelectionEnabled)
            renderSelection(context);

        renderCurrentFrame(context);

        inSequencer = false;

        const ImVec2 min = {0, 0};
        context.Size.y = context.FilledHeight;
        const auto max = context.Size;

        ItemSize({min, max});
        PopID();
        resetID();

        EndChild();
    }

    IMGUI_API bool BeginNeoGroup(const char* label, bool* open)
    {
        return BeginNeoTimeline(label, nullptr, 0, open, ImGuiNeoTimelineFlags_Group);
    }

    IMGUI_API void EndNeoGroup()
    {
        return EndNeoTimeLine();
    }

#ifdef __cplusplus

    bool
    BeginNeoTimeline(const char* label, std::vector<int32_t>& keyframes, bool* open, ImGuiNeoTimelineFlags flags)
    {
        std::vector<int32_t*> c_keyframes{keyframes.size()};
        for (uint32_t i = 0; i < keyframes.size(); i++)
            c_keyframes[i] = &keyframes[i];

        return BeginNeoTimeline(label, c_keyframes.data(), c_keyframes.size(), open, flags);
    }

#endif

    void PushNeoSequencerStyleColor(ImGuiNeoSequencerCol idx, ImU32 col)
    {
        ImGuiColorMod backup;
        backup.Col = idx;
        backup.BackupValue = style.Colors[idx];
        sequencerColorStack.push_back(backup);
        style.Colors[idx] = ColorConvertU32ToFloat4(col);
    }

    void PushNeoSequencerStyleColor(ImGuiNeoSequencerCol idx, const ImVec4& col)
    {
        ImGuiColorMod backup;
        backup.Col = idx;
        backup.BackupValue = style.Colors[idx];
        sequencerColorStack.push_back(backup);
        style.Colors[idx] = col;
    }

    void PopNeoSequencerStyleColor(int count)
    {
        while (count > 0)
        {
            ImGuiColorMod& backup = sequencerColorStack.back();
            style.Colors[backup.Col] = backup.BackupValue;
            sequencerColorStack.pop_back();
            count--;
        }
    }

    void SetSelectedTimeline(const char* timelineLabel)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");

        auto& context = sequencerData[currentSequencer];

        ImGuiWindow* window = GetCurrentWindow();

        ImGuiID timelineID = 0;

        if (timelineLabel)
        {
            timelineID = window->GetID(timelineLabel);
        }
        context.LastSelectedTimeline = context.SelectedTimeline;
        context.SelectedTimeline = timelineID;
    }

    bool IsNeoTimelineSelected(ImGuiNeoTimelineIsSelectedFlags flags)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        IM_ASSERT(!context.TimelineStack.empty() && "No active timelines are present!");

        const bool newly = flags & ImGuiNeoTimelineIsSelectedFlags_NewlySelected;

        const auto openTimeline = context.TimelineStack[context.TimelineStack.size() - 1];

        if (!newly)
        {
            return context.SelectedTimeline == openTimeline;
        }

        return (context.SelectedTimeline != context.LastSelectedTimeline) &&
               context.SelectedTimeline == openTimeline;
    }

    static void finishSpanTooltip(ImGuiNeoSequencerInternalData &context)
    {
        if (!context.SpanCaption.empty() && BeginTooltip())
        {
            TextUnformatted(context.SpanCaption.c_str());
            if (context.SpanBegin == context.SpanEnd)
                Text("Tick %d", context.SpanBegin);
            else
                Text("%d - %d ticks", context.SpanBegin, context.SpanEnd);
            EndTooltip();
        }
        context.SpanCaption.clear();
    }
    static void drawGroupBorder(const ImGuiNeoSequencerInternalData &context, ImVec2 origin, float bottom)
    {
        if (!style.GroupBorders)
            return;
        auto *draw = GetWindowDrawList();
        ImVec2 end(context.TopLeftCursor.x + context.Size.x - 1, bottom);
        draw->AddRect(origin + ImVec2(1, 1), end, GetColorU32(ImGuiCol_Border), 3);
        draw->AddRectFilled(origin + ImVec2(1, 2), ImVec2(origin.x + 4, bottom - 1),
                            IM_COL32(150, 100, 210, 180), 2);
    }
    bool BeginNeoTimelineEx(const char* label, bool* open, ImGuiNeoTimelineFlags flags)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");

        const bool closable = open != nullptr;

        auto& context = sequencerData[currentSequencer];
        finishSpanTooltip(context);
        context.SpanHoverDistance = FLT_MAX;
        const auto& imStyle = GetStyle();
        ImGuiWindow* window = GetCurrentWindow();
        const ImGuiID id = window->GetID(label);
        auto labelSize = CalcTextSize(label);

        labelSize.y += imStyle.FramePadding.y * 2 + style.ItemSpacing.y * 2;
        labelSize.x += imStyle.FramePadding.x * 2 + style.ItemSpacing.x * 2 +
                       (float) currentTimelineDepth * style.DepthItemSpacing;
        labelSize.x = ImMin(labelSize.x, ImMax(32.0f, context.Size.x * 0.35f));

        bool isGroup = flags & ImGuiNeoTimelineFlags_Group && closable;
        bool addRes = false;
        if (isGroup)
        {
            labelSize.x += imStyle.ItemSpacing.x + GetFontSize();
            addRes = groupBehaviour(id, open, labelSize);
        } else
        {
            addRes = timelineBehaviour(id, labelSize);
        }

        if (currentTimelineDepth > 0)
        {
            context.ValuesCursor = {context.TopBarStartCursor.x, context.ValuesCursor.y};
        }

        currentTimelineHeight = labelSize.y;
        context.FilledHeight += currentTimelineHeight;
        const auto result = !closable || (*open);
        context.LastTimelineOpenned = result;

        if (style.TrackSeparators)
        {
            auto *draw = GetWindowDrawList();
            const float bottom = context.ValuesCursor.y + currentTimelineHeight;
            draw->AddLine(ImVec2(context.TopBarStartCursor.x, bottom),
                          ImVec2(context.TopLeftCursor.x + context.Size.x, bottom),
                          GetColorU32(ImGuiCol_Border, .65f));
        }
        if (currentTimelineDepth > 0 && style.TreeGuides && !context.GroupOrigins.empty())
        {
            auto *draw = GetWindowDrawList();
            const float x = context.TopBarStartCursor.x + imStyle.FramePadding.x +
                            (currentTimelineDepth - .5f) * style.DepthItemSpacing;
            const float y = context.ValuesCursor.y + currentTimelineHeight * .5f;
            const float tip = x + style.DepthItemSpacing * .35f;
            const ImU32 color = GetColorU32(ImGuiCol_TextDisabled);
            draw->AddLine(ImVec2(x, context.ValuesCursor.y), ImVec2(x, y), color);
            draw->AddLine(ImVec2(x, y), ImVec2(tip, y), color);
            draw->AddLine(ImVec2(tip - 3, y - 3), ImVec2(tip, y), color);
            draw->AddLine(ImVec2(tip - 3, y + 3), ImVec2(tip, y), color);
        }
        if (addRes)
        {
            RenderNeoTimelane(id == context.SelectedTimeline,
                              context.ValuesCursor + ImVec2{context.ValuesWidth, 0},
                              ImVec2{context.Size.x - context.ValuesWidth, currentTimelineHeight},
                              GetStyleNeoSequencerColorVec4(ImGuiNeoSequencerCol_SelectedTimeline));

            ImVec4 color = GetStyleColorVec4(ImGuiCol_Text);
            if (IsItemHovered()) color.w *= 0.7f;

            GetWindowDrawList()->PushClipRect(
                context.ValuesCursor,
                context.ValuesCursor + ImVec2{context.ValuesWidth, currentTimelineHeight}, true);
            RenderNeoTimelineLabel(label,
                                   context.ValuesCursor + imStyle.FramePadding +
                                   ImVec2{(float) currentTimelineDepth * style.DepthItemSpacing, 0},
                                   labelSize,
                                   color,
                                   isGroup,
                                   isGroup && (*open));
            GetWindowDrawList()->PopClipRect();
            if (IsItemHovered())
                SetTooltip("%s", label);
        }

        if (result)
            context.TimelineStack.push_back(id);

        if (isGroup)
        { // Source spans can still draw on this header when the group is collapsed.
            context.LastGroupHeaderId = id;
            context.LastGroupHeaderCursor = context.ValuesCursor;
            context.LastGroupHeaderHeight = currentTimelineHeight;
            if (result)
                context.GroupOrigins.push_back(context.ValuesCursor);
            else
                drawGroupBorder(context, context.ValuesCursor,
                                context.ValuesCursor.y + currentTimelineHeight);
            context.ValuesCursor.y += currentTimelineHeight;
            if (result)
            {
                currentTimelineDepth++;
                context.GroupStack.push_back(id);
            }
        }

        keyframeDuplicates.resize(0);
        keyLabelCounter = 0; // reset numbering at the start of each timeline

        return result;
    }

    bool BeginNeoTimeline(const char* label, FrameIndexType** keyframes, uint32_t keyframeCount, bool* open,
                          ImGuiNeoTimelineFlags flags)
    {
        if (!BeginNeoTimelineEx(label, open, flags))
            return false;

        for (uint32_t i = 0; i < keyframeCount; i++)
        {
            NeoKeyframe(keyframes[i]);
        }

        return true;
    }

    void EndNeoTimeLine()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");

        auto& context = sequencerData[currentSequencer];
        const auto& imStyle = GetStyle();

        IM_ASSERT(context.TimelineStack.size() > 0 && "Timeline stack push/pop missmatch!");

        finishSpanTooltip(context);
        const bool closingGroup =
            !context.GroupStack.empty() && context.TimelineStack.back() == context.GroupStack.back();
        if (closingGroup)
        {
            drawGroupBorder(context, context.GroupOrigins.back(), context.ValuesCursor.y);
            context.GroupOrigins.pop_back();
            --currentTimelineDepth;
            context.GroupStack.pop_back();
        }
        else
            context.ValuesCursor.y += currentTimelineHeight;
        finishPreviousTimeline(context);

        context.TimelineStack.pop_back();
    }

    void NeoKeyframe(int32_t* value)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];
        IM_ASSERT(!context.TimelineStack.empty() && "Not in timeline!");

        createKeyframe(value);
    }

    void NeoSetKeyframeSelected(int32_t *value, bool selected)
    {
        IM_ASSERT(inSequencer);
        auto &context = sequencerData[currentSequencer];
        IM_ASSERT(!context.TimelineStack.empty());
        const auto id = getKeyframeID(value);
        const auto timelineId = context.TimelineStack.back();
        const bool found = context.Selection.contains(id);
        if (selected && !found)
        {
            context.Selection.push_back(id);
            addKeyframeToDeleteData(*value, context, timelineId);
        }
        else if (!selected && found)
        {
            context.Selection.find_erase(id);
            for (auto &selection : context.SelectionData)
                if (selection.TimelineID == timelineId)
                    selection.KeyframesToDelete.find_erase(*value);
        }
        context.IsLastKeyframeSelected = selected;
    }

    bool NeoIsKeyframeSelected(int32_t *value)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        return value && sequencerData[currentSequencer].Selection.contains(getKeyframeID(value));
    }

    bool GetNeoSequencerPlayheadDrag(double* frame)
    {
        IM_ASSERT(inSequencer);
        const auto& context = sequencerData.at(currentSequencer);
        if (!frame || !context.DragFrameChanged || !std::isfinite(context.DragFrame))
            return false;
        *frame = ImClamp(context.DragFrame, double(context.StartFrame), double(context.EndFrame));
        return true;
    }

    bool IsNeoSequencerPlayheadInteractive()
    {
        IM_ASSERT(inSequencer);
        auto& context = sequencerData.at(currentSequencer);
        if (context.HoldingCurrentFrame)
            return true;

        // Expand the pointer's hit area to the bookmark-pin hit width. This
        // makes the playhead win even when the click lands on a pin's edge.
        ImRect hit = getCurrentFrameBB(context.DisplayFrame, context);
        hit.Min.x -= 8.0f;
        hit.Max.x += 8.0f;
        hit.Min.y -= 2.0f;
        hit.Max.y += 2.0f;
        return hit.Contains(GetMousePos());
    }

    void SetNeoSequencerPlayhead(double frame, FrameIndexType reference)
    {
        IM_ASSERT(inSequencer);
        auto& context = sequencerData.at(currentSequencer);
        if (!std::isfinite(frame))
            return;
        context.DisplayFrame = ImClamp(frame, double(context.StartFrame), double(context.EndFrame));
        context.CurrentFrame = reference;
    }

    bool GetNeoSequencerMouseFrame(FrameIndexType *frame, ImGuiHoveredFlags hoverFlags)
    {
        IM_ASSERT(inSequencer);
        auto &context = sequencerData[currentSequencer];
        const float left = context.StartValuesCursor.x + GetStyle().FramePadding.x + context.ValuesWidth;
        const ImRect area(ImVec2(left, context.TopBarStartCursor.y), context.TopLeftCursor + context.Size);
        const float step = getPerFrameWidth(context);
        if (!frame || step <= 0 || !IsWindowHovered(hoverFlags) || !IsMouseHoveringRect(area.Min, area.Max))
            return false;
        const double tick = double(context.StartFrame) + context.OffsetFrame +
                            floor((GetIO().MousePos.x - left) / step + 0.5);
        *frame = (FrameIndexType)ImClamp(tick, double(context.StartFrame), double(context.EndFrame));
        return true;
    }

    bool GetNeoTimelineMouseFrame(FrameIndexType *frame)
    {
        if (!GetNeoSequencerMouseFrame(frame, ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) return false;
        auto &context = sequencerData[currentSequencer];
        return GetIO().MousePos.y >= context.ValuesCursor.y &&
               GetIO().MousePos.y < context.ValuesCursor.y + currentTimelineHeight;
    }

    bool NeoTimelineSpan(FrameIndexType begin, FrameIndexType end, ImU32 color, const char *caption,
                         bool *hovered, bool block, bool selected, FrameIndexType blendEnd, bool groupHeader, bool interactive,
                         std::uint64_t selectionId)
    {
        IM_ASSERT(inSequencer);
        auto &context = sequencerData[currentSequencer];
        IM_ASSERT(groupHeader || !context.TimelineStack.empty());
        if (hovered) *hovered = false;
        if (end < begin)
            return false;
        const float left = context.StartValuesCursor.x + GetStyle().FramePadding.x + context.ValuesWidth;
        const float right = context.TopLeftCursor.x + context.Size.x;
        float x0 = left + getKeyframePositionX(begin, context),
              x1 = left + getKeyframePositionX(end, context);
        if (x1 < left || x0 > right)
            return false;
        x0 = ImMax(left, x0);
        x1 = ImMin(right, x1);
        const float rowY = groupHeader ? context.LastGroupHeaderCursor.y : context.ValuesCursor.y;
        const float height = groupHeader ? context.LastGroupHeaderHeight : currentTimelineHeight;
        const float y0 = rowY + 3, y1 = rowY + height - 3;
        ImRect bounds(ImVec2(x0, y0), ImVec2(ImMax(x0 + 3, x1), y1));
        if (selectionId && context.SelectionEnabled && interactive)
        {
            const bool ctrl = IsKeyDown(style.ModRemoveKey);
            const bool shift = IsKeyDown(style.ModAddKey);
            if (context.StateOfSelection == SelectionState::Selecting)
            {
                ImRect marquee(context.SelectionMouseStart, GetMousePos());
                if (marquee.Min.x > marquee.Max.x) std::swap(marquee.Min.x, marquee.Max.x);
                if (marquee.Min.y > marquee.Max.y) std::swap(marquee.Min.y, marquee.Max.y);
                if (marquee.GetArea() >= 32.0f)
                {
                    const bool overlaps = bounds.Overlaps(marquee);
                    auto found = std::find(context.SpanSelection.begin(), context.SpanSelection.end(), selectionId);
                    if (overlaps && ctrl)
                    {
                        if (found != context.SpanSelection.end()) context.SpanSelection.erase(found);
                    }
                    else if (overlaps && found == context.SpanSelection.end())
                        context.SpanSelection.push_back(selectionId);
                    else if (!overlaps && !ctrl && !shift && found != context.SpanSelection.end())
                        context.SpanSelection.erase(found);
                }
            }
            const bool clicked = IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                IsMouseHoveringRect(bounds.Min, bounds.Max) && IsMouseClicked(ImGuiMouseButton_Left);
            if (clicked)
            {
                auto found = std::find(context.SpanSelection.begin(), context.SpanSelection.end(), selectionId);
                if (ctrl)
                {
                    if (found != context.SpanSelection.end()) context.SpanSelection.erase(found);
                    else if (!selected) context.SpanSelection.push_back(selectionId);
                }
                else if (shift)
                {
                    if (found == context.SpanSelection.end()) context.SpanSelection.push_back(selectionId);
                }
                else if (found == context.SpanSelection.end())
                {
                    context.SpanSelection.clear();
                    context.Selection.clear();
                    context.SelectionData.clear();
                    context.SpanSelection.push_back(selectionId);
                }
                // Plain-clicking a member of the existing group must preserve
                // the group, just as the keyframe selection path does.
                context.StateOfSelection = SelectionState::Idle;
                context.SelectionMouseStart = ImVec2(0, 0);
                context.StartDragging = false;
                context.SelectionItemClickHandledThisFrame = true;
            }
            selected = selected || std::find(context.SpanSelection.begin(), context.SpanSelection.end(),
                selectionId) != context.SpanSelection.end();
        }
        const bool blockHovered = block && interactive &&
            IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
            IsMouseHoveringRect(bounds.Min, bounds.Max);
        auto *draw = GetWindowDrawList();
        draw->PushClipRect(ImVec2(left, y0), ImVec2(right, y1), true);
        if (begin == end)
            draw->AddLine(ImVec2(x0, y0), ImVec2(x0, y1), color, 2);
        else
            draw->AddRectFilled(bounds.Min, bounds.Max, color, 3);
        if (block)
        {
            if (blendEnd > begin)
            {
                const float blendX = ImClamp(left + getKeyframePositionX(blendEnd, context), bounds.Min.x, bounds.Max.x);
                draw->PushClipRect(bounds.Min, ImVec2(blendX, bounds.Max.y), true);
                draw->AddRectFilled(bounds.Min, ImVec2(blendX, bounds.Max.y), IM_COL32(100,190,235,55));
                for(float x=bounds.Min.x-(y1-y0); x<blendX; x+=7)
                    draw->AddLine(ImVec2(x,y1),ImVec2(x+y1-y0,y0),IM_COL32(180,220,245,90));
                draw->PopClipRect();
                draw->AddLine(ImVec2(blendX,y0),ImVec2(blendX,y1),IM_COL32(180,220,245,180));
            }
            const ImU32 outline = selected ? IM_COL32(255, 221, 145, 255)
                : blockHovered ? IM_COL32(225, 238, 250, 230) : IM_COL32(30, 38, 50, 220);
            draw->AddRect(bounds.Min, bounds.Max, outline, 3, 0,
                selected ? 2.0f : blockHovered ? 1.5f : 1.0f);
            if(caption && bounds.GetWidth()>18)
            {
                draw->PushClipRect(ImVec2(bounds.Min.x+4,y0),ImVec2(bounds.Max.x-3,y1),true);
                draw->AddText(ImVec2(bounds.Min.x+5,y0+(y1-y0-GetTextLineHeight())*.5f),IM_COL32(255,255,255,255),caption);
                draw->PopClipRect();
            }
        }
        draw->PopClipRect();
        // Point markers have a visible head and a forgiving hit area, independent of zoom.
        if (begin == end)
        {
            draw->PushClipRect(ImVec2(left, y0), ImVec2(right, y1), true);
            draw->AddRectFilled(ImVec2(x0 - 3, y0), ImVec2(x0 + 3, y0 + 5), color, 1);
            draw->PopClipRect();
            bounds.Min.x = ImMax(left, x0 - 6);
            bounds.Max.x = ImMin(right, x0 + 6);
        }
        // Timeline selection owns an active ID while a button is held. Span markers
        // must still receive hover/clicks in that same window.
        const bool hover = interactive && IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                           IsMouseHoveringRect(bounds.Min, bounds.Max);
        // Span markers are part of the existing timeline-row item. Claim its
        // ID so ImGui does not interpret a marker drag as moving the window.
        const ImGuiID rowId = groupHeader ? context.LastGroupHeaderId : context.TimelineStack.back();
        if (GetActiveID() == rowId && !IsMouseDown(ImGuiMouseButton_Left))
            ClearActiveID();
        if (hover)
        {
            SetHoveredID(rowId);
            SetMouseCursor(ImGuiMouseCursor_Hand);
            if (IsMouseClicked(ImGuiMouseButton_Left))
            {
                SetActiveID(rowId, GetCurrentWindow());
                FocusWindow(GetCurrentWindow());
            }
        }
        if (hovered) *hovered = hover;
        const float distance = fabsf(GetIO().MousePos.x - ImClamp(GetIO().MousePos.x, x0, x1));
        if (hover && caption && distance < context.SpanHoverDistance)
        {
            context.SpanCaption = caption;
            context.SpanHoverDistance = distance;
            context.SpanBegin = begin;
            context.SpanEnd = end;
        }
        return hover && IsMouseClicked(ImGuiMouseButton_Left);
    }
    void NeoCancelSelection()
    {
        IM_ASSERT(inSequencer);
        auto &context = sequencerData[currentSequencer];
        context.StateOfSelection = SelectionState::Idle;
        context.Selection.clear();
        context.SelectionData.clear();
        context.DraggingSelectionStart.clear();
        context.StartDragging = true;
    }

    bool IsNeoKeyframeHovered()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.IsLastKeyframeHovered;
    }

    bool IsNeoKeyframeSelected()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.IsLastKeyframeSelected;
    }

    bool IsNeoKeyframeRightClicked()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.IsLastKeyframeRightClicked;
    }

    void NeoClearKeyframeSelection()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        context.Selection.resize(0);
        context.SelectionData.resize(0);
    }

    void NeoClearSelection()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        context.Selection.resize(0);
        context.SelectionData.resize(0);
        context.SpanSelection.clear();
    }

    bool NeoIsTimelineSpanSelected(std::uint64_t id)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        const auto &selection = sequencerData[currentSequencer].SpanSelection;
        return id && std::find(selection.begin(), selection.end(), id) != selection.end();
    }

    void NeoSetTimelineSpanSelected(std::uint64_t id, bool selected)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        if (!id) return;
        auto &selection = sequencerData[currentSequencer].SpanSelection;
        auto found = std::find(selection.begin(), selection.end(), id);
        if (selected && found == selection.end()) selection.push_back(id);
        else if (!selected && found != selection.end()) selection.erase(found);
    }

    void NeoClearTimelineSpanSelection()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        sequencerData[currentSequencer].SpanSelection.clear();
    }

    bool NeoWasSelectionClearedByBackgroundClick()
    {
        const auto found = sequencerData.find(currentSequencer);
        return found != sequencerData.end() && found->second.BackgroundSelectionClearedThisFrame;
    }

    bool NeoIsSelecting()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.StateOfSelection == SelectionState::Selecting;
    }

    bool NeoHasSelection()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return !context.Selection.empty();
    }

    bool NeoIsDraggingSelection()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.StateOfSelection == SelectionState::Dragging;
    }

    uint32_t GetNeoKeyframeSelectionSize()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        if (!context.DeleteEnabled)
            return 0;

        IM_ASSERT(!context.TimelineStack.empty() && "Not in timeline!");
        const ImGuiID timelineId = context.TimelineStack.back();

        for (auto&& deleteSelection: context.SelectionData)
        {
            if (deleteSelection.TimelineID == timelineId)
                return deleteSelection.KeyframesToDelete.size();
        }

        return 0;
    }

    void GetNeoKeyframeSelection(FrameIndexType * selection)
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        if (!context.DeleteEnabled)
            return;

        IM_ASSERT(!context.TimelineStack.empty() && "Not in timeline!");
        const ImGuiID timelineId = context.TimelineStack.back();

        for (auto&& deleteSelection: context.SelectionData)
        {
            if (deleteSelection.TimelineID == timelineId)
            {
                for (int32_t i = 0; i < deleteSelection.KeyframesToDelete.size(); i++)
                {
                    selection[i] = deleteSelection.KeyframesToDelete[i];
                }
                return;
            }
        }

    }

    bool IsNeoKeyframeSelectionRightClicked()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.IsSelectionRightClicked;
    }

    bool NeoCanDeleteSelection()
    {
        IM_ASSERT(inSequencer && "Not in active sequencer!");
        auto& context = sequencerData[currentSequencer];

        return context.DeleteEnabled && NeoHasSelection() && !NeoIsSelecting() && !NeoIsDraggingSelection();
    }
}

ImGuiNeoSequencerStyle::ImGuiNeoSequencerStyle()
{
    Colors[ImGuiNeoSequencerCol_Bg] = ImVec4{0.31f, 0.31f, 0.31f, 1.00f};
    Colors[ImGuiNeoSequencerCol_TopBarBg] = ImVec4{0.22f, 0.22f, 0.22f, 0.84f};
    Colors[ImGuiNeoSequencerCol_SelectedTimeline] = ImVec4{0.98f, 0.706f, 0.322f, 0.88f};
    Colors[ImGuiNeoSequencerCol_TimelinesBg] = Colors[ImGuiNeoSequencerCol_TopBarBg];
    Colors[ImGuiNeoSequencerCol_TimelineBorder] = Colors[ImGuiNeoSequencerCol_Bg] * ImVec4{0.5f, 0.5f, 0.5f, 1.0f};

    Colors[ImGuiNeoSequencerCol_FramePointer] = ImVec4{0.98f, 0.24f, 0.24f, 0.50f};
    Colors[ImGuiNeoSequencerCol_FramePointerHovered] = ImVec4{0.98f, 0.15f, 0.15f, 1.00f};
    Colors[ImGuiNeoSequencerCol_FramePointerPressed] = ImVec4{0.98f, 0.08f, 0.08f, 1.00f};

    Colors[ImGuiNeoSequencerCol_Keyframe] = ImVec4{0.59f, 0.59f, 0.59f, 0.50f};
    Colors[ImGuiNeoSequencerCol_KeyframeHovered] = ImVec4{0.98f, 0.39f, 0.36f, 1.00f};
    Colors[ImGuiNeoSequencerCol_KeyframePressed] = ImVec4{0.98f, 0.39f, 0.36f, 1.00f};
    Colors[ImGuiNeoSequencerCol_KeyframeSelected] = ImVec4{0.32f, 0.23f, 0.98f, 1.00f};

    Colors[ImGuiNeoSequencerCol_FramePointerLine] = ImVec4{0.98f, 0.98f, 0.98f, 0.8f};

    Colors[ImGuiNeoSequencerCol_ZoomBarBg] = ImVec4{0.59f, 0.59f, 0.59f, 0.90f};
    Colors[ImGuiNeoSequencerCol_ZoomBarSlider] = ImVec4{0.8f, 0.8f, 0.8f, 0.60f};
    Colors[ImGuiNeoSequencerCol_ZoomBarSliderHovered] = ImVec4{0.98f, 0.98f, 0.98f, 0.80f};
    Colors[ImGuiNeoSequencerCol_ZoomBarSliderEnds] = ImVec4{0.59f, 0.59f, 0.59f, 0.90f};
    Colors[ImGuiNeoSequencerCol_ZoomBarSliderEndsHovered] = ImVec4{0.93f, 0.93f, 0.93f, 0.93f};

    Colors[ImGuiNeoSequencerCol_SelectionBorder] = ImVec4{0.98f, 0.706f, 0.322f, 0.61f};
    Colors[ImGuiNeoSequencerCol_Selection] = ImVec4{0.98f, 0.706f, 0.322f, 0.33f};

}
