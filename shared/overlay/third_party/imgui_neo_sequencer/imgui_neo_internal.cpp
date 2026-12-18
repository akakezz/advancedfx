//
// Created by Matty on 2022-01-28.
//

#define IMGUI_DEFINE_MATH_OPERATORS

#include "imgui_neo_internal.h"
#include "imgui_internal.h"
#include "imgui_neo_sequencer.h"
#include <cstdint>

namespace ImGui {
    void RenderNeoSequencerBackground(const ImVec4 &color, const ImVec2 & cursor, const ImVec2 &size, ImDrawList * drawList, float sequencerRounding) {
        if(!drawList) drawList = ImGui::GetWindowDrawList();

        const ImRect area = {cursor, cursor + size};

        drawList->AddRectFilled(area.Min, area.Max, ColorConvertFloat4ToU32(color), sequencerRounding);
    }

    void RenderNeoSequencerTopBarBackground(const ImVec4 &color, const ImVec2 &cursor, const ImVec2 &size,
                                            ImDrawList *drawList, float sequencerRounding) {
        if(!drawList) drawList = ImGui::GetWindowDrawList();

        const ImRect barArea = {cursor, cursor + size};

        drawList->AddRectFilled(barArea.Min, barArea.Max, ColorConvertFloat4ToU32(color), sequencerRounding);
    }

    void
    RenderNeoSequencerTopBarOverlay(float zoom, float valuesWidth,uint32_t startFrame, uint32_t endFrame, uint32_t offsetFrame, const ImVec2 &cursor, const ImVec2 &size,
                                    ImDrawList *drawList, bool drawFrameLines,
                                    bool drawFrameText, float maxPixelsPerTick) {
        if(!drawList) drawList = ImGui::GetWindowDrawList();

        const auto & style = GetStyle();

        const ImRect barArea = {cursor + ImVec2{style.FramePadding.x + valuesWidth,style.FramePadding.y}, cursor + size };

        const uint32_t viewEnd = endFrame + offsetFrame;
        const uint32_t viewStart = startFrame + offsetFrame;

        const auto &neo = GetNeoSequencerStyle();
        const auto &ruler = neo.Ruler;
        const double ipt = neo.RulerTickInterval;
        if (ruler.Mode != 0 && ruler.Valid() && std::isfinite(ipt) && ipt > 0 && drawFrameLines) {
            const double width = GetPerFrameWidth(size.x, valuesWidth, endFrame, startFrame, zoom);
            if (!(width > 0)) return;
            const double pixelsPerSecond = width / ipt;
            const double start = double(viewStart)*ipt;
            const double end = start+(barArea.Max.x-barArea.Min.x)/pixelsPerSecond;
            float lastLabel = -1e20f;
            drawList->PushClipRect(barArea.Min,barArea.Max,true);
            for(const auto &mark : advancedfx::TimelineRulerMarks(ruler,start,end,pixelsPerSecond,8.0)) {
                const float x=barArea.Min.x+float((mark.Time-start)*pixelsPerSecond);
                const bool major=mark.Kind==2;
                const float lineHeight = barArea.GetHeight() * (major ? 1.0f : mark.Kind == 1 ? 0.62f : 0.32f);
                const ImU32 lineColor = major ? IM_COL32(218, 228, 242, 210)
                    : mark.Kind == 1 ? IM_COL32(145, 163, 185, 135) : IM_COL32(105, 123, 146, 78);
                drawList->AddLine({x,barArea.Max.y},{x,barArea.Max.y-lineHeight},lineColor,major?1.35f:1.0f);
                if(drawFrameText && mark.Kind>0 && (major || x-lastLabel>70.f)) {
                    char label[48];
                    if(ruler.Mode==2) ruler.Position(mark.Time,label,sizeof(label));
                    else snprintf(label,sizeof(label),"%.6gs",mark.Time);
                    if(x>lastLabel+2.f){drawList->AddText({x+2,barArea.Min.y},IM_COL32(235,240,248,235),label);lastLabel=x+CalcTextSize(label).x+4;}
                }
            }
            drawList->PopClipRect();
            return;
        }
        if(drawFrameLines) {
            const auto count = (int32_t)((float)((viewEnd + 1) - viewStart) / zoom);

            // Determine major/minor tick spacing so that major ticks are at least maxPixelsPerTick apart
            float perFrameWidthOrig = GetPerFrameWidth(size.x, valuesWidth, endFrame, startFrame, zoom);
            if(perFrameWidthOrig <= 0.0f) return;

            uint32_t primaryFrames = 1;    // minor tick step in frames
            uint32_t secondaryFrames = 10; // major tick step in frames

            while (perFrameWidthOrig * primaryFrames < maxPixelsPerTick)
            {
                primaryFrames *= 10;
                secondaryFrames *= 10;
            }

            // Iterate only visible tick marks, not every demo tick at full zoom-out.
            const uint32_t firstTick = (primaryFrames - viewStart % primaryFrames) % primaryFrames;
            for(uint32_t i = firstTick; i < (uint32_t)count; i += primaryFrames) {
                const uint32_t frame = viewStart + i;
                const bool primaryFrame = (frame % primaryFrames) == 0;
                const bool secondaryFrame = (frame % secondaryFrames) == 0;
                if(!primaryFrame && !secondaryFrame) continue;

                const float lineHeight = secondaryFrame ? barArea.GetSize().y : barArea.GetSize().y * 0.5f;
                const float x = barArea.Min.x + (float)i * perFrameWidthOrig;
                const ImVec2 p1 = {x, barArea.Max.y};
                const ImVec2 p2 = {x, barArea.Max.y - lineHeight};
                drawList->AddLine(p1, p2,
                    secondaryFrame ? IM_COL32(210, 222, 238, 155) : IM_COL32(125, 143, 166, 92),
                    secondaryFrame ? 1.3f : 1.0f);

                if(drawFrameText && secondaryFrame) {
                    char text[16];
                    const int printRes = snprintf(text, sizeof(text), "%u", frame);
                    if(printRes > 0) {
                        drawList->AddText(NULL, 0, {p1.x + 2.0f, barArea.Min.y }, IM_COL32(235,240,248,235), text);
                    }
                }
            }
        }
    }

    void RenderNeoTimelineLabel(const char * label,const ImVec2 & cursor,const ImVec2 & size, const ImVec4& color,bool isGroup, bool isOpen, ImDrawList *drawList)
    {
        const auto& imStyle = GetStyle();

        if(!drawList) drawList = ImGui::GetWindowDrawList();

        auto c = cursor;

        if(isGroup) {
            RenderArrow(drawList,c,IM_COL32_WHITE,isOpen ? ImGuiDir_Down : ImGuiDir_Right);
            c.x += size.y + imStyle.ItemSpacing.x;
        }

        drawList->AddText(c,ColorConvertFloat4ToU32(color),label, FindRenderedTextEnd(label));
    }

    void RenderNeoTimelinesBorder(const ImVec4 &color, const ImVec2 &cursor, const ImVec2 &size, ImDrawList *drawList,
                                  float rounding, float borderSize)
    {
        if(!drawList) drawList = ImGui::GetWindowDrawList();

        drawList->AddRect(cursor,cursor + size,ColorConvertFloat4ToU32(color),rounding, 0, borderSize);
    }

    void RenderNeoTimelane(bool selected,const ImVec2 & cursor, const ImVec2& size, const ImVec4& highlightColor, ImDrawList *drawList) {
        if(!drawList) drawList = ImGui::GetWindowDrawList();

        if(selected) {
            const ImRect area = {cursor, cursor + size};
            drawList->AddRectFilled(area.Min, area.Max, ColorConvertFloat4ToU32(highlightColor));
        }
    }

    float GetPerFrameWidth(float totalSizeX, float valuesWidth, uint32_t endFrame, uint32_t startFrame, float zoom) {
        const auto& imStyle = GetStyle();

        const auto size = totalSizeX - valuesWidth - imStyle.FramePadding.x;

        auto count = (endFrame + 1) - startFrame;

        return ((size / (float)count) * zoom);
    }

    struct Vec2Pair {
        ImVec2 a;
        ImVec2 b;
    };

    static Vec2Pair getCurrentFrameLine(const ImRect & pointerBB, float timelineHeight) {
        const auto center = ImVec2{pointerBB.Min.x, pointerBB.Max.y} + ImVec2{pointerBB.GetSize().x / 2.0f, 0};

        return Vec2Pair{ center, center + ImVec2{0, timelineHeight} };
    }

    void RenderNeoSequencerCurrentFrame(const ImVec4 &color, const ImVec4 &topColor, const ImRect &pointerBB,
                                               float timelineHeight, float lineWidth, ImDrawList *drawList) {
        if(!drawList) drawList = ImGui::GetWindowDrawList();

        const auto pair = getCurrentFrameLine(pointerBB, timelineHeight);

        drawList->AddLine(pair.a, pair.b, ColorConvertFloat4ToU32(color), lineWidth);

        drawList->PopClipRect();

        { //Top pointer has custom shape, we have to create it
            const auto size = pointerBB.GetSize();
            ImVec2 pts[5];
            pts[0] = pointerBB.Min;
            pts[1] = pointerBB.Min + ImVec2{size.x, 0};
            pts[2] = pointerBB.Min + ImVec2{size.x, size.y * 0.85f};
            pts[3] = pointerBB.Min + ImVec2{size.x / 2, size.y};
            pts[4] = pointerBB.Min + ImVec2{0, size.y * 0.85f};

            drawList->AddConvexPolyFilled(pts, sizeof(pts) / sizeof(*pts), ColorConvertFloat4ToU32(topColor));
        }
    }
}
