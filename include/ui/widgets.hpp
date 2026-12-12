#pragma once

// Small ImGui helpers the panel's tabs share.

#include "imgui.h"

#include <algorithm>
#include <span>

namespace poe2::ui {

inline void tooltip(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("%s", text);
    }
}

// A 0..1 value as 0..100 %.
inline bool percent_slider(const char* label, float* v) {
    float pct = *v * 100.0f;
    if (ImGui::SliderFloat(label, &pct, 0.0f, 100.0f, "%.0f%%")) {
        *v = pct / 100.0f;
        return true;
    }
    return false;
}

// An 0xRRGGBB colour as ImGui's.
inline ImVec4 rgb_vec(int rgb) {
    return ImVec4(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
                  static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                  static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f);
}

// A swatch for an 0xRRGGBB colour, its name in the tooltip. A click opens a
// picker and, below it, `in_use` (the colours set anywhere) to pick from.
inline bool color_edit(const char* name, int* rgb, std::span<const int> in_use) {
    bool changed = false;
    ImGui::PushID(name);
    if (ImGui::ColorButton("##colour", rgb_vec(*rgb), ImGuiColorEditFlags_NoTooltip)) {
        ImGui::OpenPopup("pick");
    }
    tooltip(name);
    if (ImGui::BeginPopup("pick")) {
        ImGui::TextUnformatted(name);
        const float width = ImGui::GetFontSize() * 12.0f;
        const ImVec4 v = rgb_vec(*rgb);
        float c[3] = {v.x, v.y, v.z};
        ImGui::SetNextItemWidth(width);
        if (ImGui::ColorPicker3("##picker", c, ImGuiColorEditFlags_NoSidePreview)) {
            *rgb = static_cast<int>(c[0] * 255.0f + 0.5f) << 16 |
                   static_cast<int>(c[1] * 255.0f + 0.5f) << 8 |
                   static_cast<int>(c[2] * 255.0f + 0.5f);
            changed = true;
        }
        ImGui::SeparatorText("in use");
        const float side = ImGui::GetFrameHeight();
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const int per_row = (std::max)(1, static_cast<int>((width + gap) / (side + gap)));
        for (int i = 0; i < static_cast<int>(in_use.size()); ++i) {
            if (i % per_row != 0) {
                ImGui::SameLine();
            }
            ImGui::PushID(i);
            if (ImGui::ColorButton("##in use", rgb_vec(in_use[i]), 0, ImVec2(side, side))) {
                *rgb = in_use[i];
                changed = true;
            }
            if (in_use[i] == *rgb) {
                ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                    ImGui::GetColorU32(ImGuiCol_Text), 0.0f, 0, 2.0f);
            }
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

inline ImU32 with_alpha(int rgb, float alpha) {
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF,
                    static_cast<int>((alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha) * 255.0f));
}

}  // namespace poe2::ui
