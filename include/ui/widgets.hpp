#pragma once

// Small ImGui helpers the panel's tabs share.

#include "imgui.h"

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

// A swatch for an 0xRRGGBB colour, its name in the tooltip.
inline bool color_edit(const char* name, int* rgb) {
    float c[3] = {static_cast<float>((*rgb >> 16) & 0xFF) / 255.0f,
                  static_cast<float>((*rgb >> 8) & 0xFF) / 255.0f,
                  static_cast<float>(*rgb & 0xFF) / 255.0f};
    ImGui::PushID(name);
    const bool changed =
        ImGui::ColorEdit3("##colour", c, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel |
                                         ImGuiColorEditFlags_NoTooltip);
    ImGui::PopID();
    tooltip(name);
    if (changed) {
        *rgb = static_cast<int>(c[0] * 255.0f + 0.5f) << 16 |
               static_cast<int>(c[1] * 255.0f + 0.5f) << 8 | static_cast<int>(c[2] * 255.0f + 0.5f);
    }
    return changed;
}

inline ImU32 with_alpha(int rgb, float alpha) {
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF,
                    static_cast<int>((alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha) * 255.0f));
}

}  // namespace poe2::ui
