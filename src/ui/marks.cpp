#include "ui/marks.hpp"

#include "imgui_internal.h"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

namespace poe2::ui {
namespace {

using game::Mark;
using game::MarkKind;
using game::Rarity;

// A monster's kind, by its rarity, awake and asleep.
constexpr std::string_view kMonsterKeys[4][2] = {
    {"monster", "monster asleep"},
    {"magic monster", "magic monster asleep"},
    {"rare monster", "rare monster asleep"},
    {"unique monster", "unique monster asleep"},
};

constexpr const char* kShapeNames =
    "dot\0ring\0ring and dot\0square\0diamond\0triangle\0cross\0plus\0star\0chest\0person\0speech bubble\0"
    "skull\0";
constexpr int kShapes = 13;
constexpr int kMarkKinds = 6;

// A kind of mark: what it was first seen as (for its defaults) and its style.
struct Kind {
    MarkKind kind = MarkKind::Poi;
    bool active = true;
    MarkStyle style;
};

std::map<std::string, Kind, std::less<>> g_kinds;
bool g_here_only = false;

// A chest's rarity before its name, as a monster's: "magic EzomyteChest_05".
constexpr std::string_view kRarityPrefix[4] = {"", "magic ", "rare ", "unique "};

std::string key_of(const Mark& m) {
    switch (m.kind) {
        case MarkKind::Monster:
            return std::string(kMonsterKeys[static_cast<int>(m.rarity)][m.active ? 0 : 1]);
        case MarkKind::OtherPlayer:
            return "player";
        case MarkKind::Chest:
            return std::string(kRarityPrefix[static_cast<int>(m.rarity)]) +
                   (m.name.empty() ? "(unnamed)" : m.name);
        case MarkKind::Exit:
        case MarkKind::Poi:
        case MarkKind::Interactable:
            break;
    }
    return m.name.empty() ? std::string("(unnamed)") : m.name;
}

// The built-in kinds sort before the icons'.
bool built_in(const Kind& k) {
    return k.kind == MarkKind::Monster || k.kind == MarkKind::OtherPlayer;
}

MarkStyle default_style(MarkKind kind, bool active, std::string_view key) {
    MarkStyle s;
    switch (kind) {
        case MarkKind::Monster:
            s.shape = active ? Shape::Dot : Shape::Ring;
            s.rgb = 0xEB463C;
            s.size = 0.8f;
            if (key.starts_with("magic")) {
                s.rgb = 0x6E8CFF;
                s.size = 0.9f;
            } else if (key.starts_with("rare")) {
                s.rgb = 0xFFD23C;
                s.size = 1.1f;
            } else if (key.starts_with("unique")) {
                // Bosses.
                s.shape = Shape::Skull;
                s.rgb = 0xFF8C28;
                s.size = 1.7f;
            }
            return s;
        case MarkKind::OtherPlayer:
            s.shape = Shape::Person;
            s.rgb = 0x5ADC78;
            return s;
        case MarkKind::Exit:
            s.shape = Shape::Triangle;
            s.rgb = 0xFAD25A;
            s.label = true;
            return s;
        case MarkKind::Chest:
            // By rarity, as monsters.
            s.shape = Shape::Chest;
            s.rgb = 0xC8B48C;
            s.size = 0.7f;
            if (key.starts_with(kRarityPrefix[1])) {
                s.rgb = 0x6E8CFF;
                s.size = 0.85f;
            } else if (key.starts_with(kRarityPrefix[2])) {
                s.rgb = 0xFFD23C;
                s.size = 1.0f;
            } else if (key.starts_with(kRarityPrefix[3])) {
                s.rgb = 0xFF8C28;
                s.size = 1.2f;
            }
            return s;
        case MarkKind::Interactable:
            s.shape = Shape::Diamond;
            s.rgb = 0x5AD2C8;
            s.size = 0.8f;
            return s;
        case MarkKind::Poi:
            break;
    }
    s.label = true;
    if (key == "Waypoint") {
        s.shape = Shape::RingDot;
        s.rgb = 0x6EC8FA;
    } else if (key == "Checkpoint") {
        s.rgb = 0x96AAFF;
    } else if (key == "NPC") {
        s.shape = Shape::Speech;
        s.rgb = 0xE6C8FF;
        s.label = false;
    } else if (key == "Strongbox") {
        s.shape = Shape::Chest;
        s.rgb = 0xFF9A3C;
    }
    return s;
}

// m's kind and its key, made on first sight. A kind saved for another kind
// of mark under the same key starts over from m's defaults.
std::pair<const std::string, Kind>& kind_of(const Mark& m) {
    const std::string key = key_of(m);
    auto it = g_kinds.find(key);
    if (it == g_kinds.end()) {
        it = g_kinds.emplace(key, Kind{m.kind, m.active, default_style(m.kind, m.active, key)}).first;
        ImGui::MarkIniSettingsDirty();
    } else if (it->second.kind != m.kind) {
        it->second = Kind{m.kind, m.active, default_style(m.kind, m.active, key)};
        ImGui::MarkIniSettingsDirty();
    }
    return *it;
}

// ---- Settings ------------------------------------------------------------------

// One line a kind: <key>=<kind>,<active>,<shape>,<show>,<size>,<rgb>,<label>,<text>
void* settings_open(ImGuiContext*, ImGuiSettingsHandler*, const char* name) {
    return std::strcmp(name, "kinds") == 0 ? &g_kinds : nullptr;
}

void settings_line(ImGuiContext*, ImGuiSettingsHandler*, void*, const char* line) {
    const char* eq = std::strchr(line, '=');
    if (eq == nullptr || eq == line) {
        return;
    }
    int kind = 0;
    int active = 0;
    int shape = 0;
    int show = 0;
    float size = 0.0f;
    int rgb = 0;
    int label = 0;
    int text = -1;
    if (sscanf_s(eq + 1, "%d,%d,%d,%d,%f,%d,%d,%n", &kind, &active, &shape, &show, &size, &rgb,
                 &label, &text) != 7 ||
        text < 0 || kind < 0 || kind >= kMarkKinds || shape < 0 || shape >= kShapes) {
        return;
    }
    Kind& k = g_kinds[std::string(line, eq)];
    k.kind = static_cast<MarkKind>(kind);
    k.active = active != 0;
    k.style = {.show = show != 0,
               .shape = static_cast<Shape>(shape),
               .rgb = rgb & 0xFFFFFF,
               .size = std::clamp(size, 0.25f, 4.0f),
               .label = label != 0,
               .text = eq + 1 + text};
}

void settings_write(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buf) {
    buf->appendf("[%s][kinds]\n", handler->TypeName);
    for (const auto& [key, k] : g_kinds) {
        const MarkStyle& s = k.style;
        buf->appendf("%s=%d,%d,%d,%d,%.2f,%d,%d,%s\n", key.c_str(), static_cast<int>(k.kind),
                     k.active ? 1 : 0, static_cast<int>(s.shape), s.show ? 1 : 0, s.size, s.rgb,
                     s.label ? 1 : 0, s.text.c_str());
    }
    buf->append("\n");
}

// ---- The marks view ---------------------------------------------------------------

// One kind's row; true when it changed.
bool kind_row(const std::string& key, Kind& k, int here, std::span<const int> in_use) {
    MarkStyle& s = k.style;
    bool dirty = false;
    ImGui::PushID(key.c_str());
    ImGui::TableNextRow();

    ImGui::TableNextColumn();
    dirty |= ImGui::Checkbox("##show", &s.show);
    tooltip("Shown on the map.");

    ImGui::TableNextColumn();
    {
        const float h = ImGui::GetFrameHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(h, h));
        const float r = std::min(3.0f * s.size, h * 0.3f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 c(at.x + h * 0.5f, at.y + h * 0.5f);
        draw_shape(dl, s.shape, c, r, 1.0f, IM_COL32(0, 0, 0, 200));
        draw_shape(dl, s.shape, c, r, 0.0f, with_alpha(s.rgb, s.show ? 1.0f : 0.35f));
    }

    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    if (here > 0) {
        ImGui::Text("%s", key.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%d", here);
    } else {
        ImGui::TextDisabled("%s", key.c_str());
    }

    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    int shape = static_cast<int>(s.shape);
    if (ImGui::Combo("##shape", &shape, kShapeNames)) {
        s.shape = static_cast<Shape>(shape);
        dirty = true;
    }

    ImGui::TableNextColumn();
    dirty |= color_edit("colour", &s.rgb, in_use);

    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.5f);
    dirty |= ImGui::DragFloat("##size", &s.size, 0.02f, 0.25f, 4.0f, "%.2fx",
                              ImGuiSliderFlags_AlwaysClamp);
    tooltip("Size, times the layout's mark size.");

    ImGui::TableNextColumn();
    dirty |= ImGui::Checkbox("##label", &s.label);
    tooltip("Its label beside it.");
    ImGui::SameLine();
    char text[64];
    std::snprintf(text, sizeof(text), "%s", s.text.c_str());
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
    if (ImGui::InputTextWithHint("##text", key.c_str(), text, sizeof(text))) {
        s.text = text;
        dirty = true;
    }
    tooltip("The label; its name when empty.");

    ImGui::TableNextColumn();
    if (ImGui::SmallButton("reset")) {
        s = default_style(k.kind, k.active, key);
        dirty = true;
    }
    ImGui::PopID();
    return dirty;
}

}  // namespace

MarkStyle& mark_style(const Mark& m, std::string_view* label) {
    auto& [key, k] = kind_of(m);
    *label = k.style.text.empty() ? std::string_view(key) : std::string_view(k.style.text);
    return k.style;
}

namespace {

// color with its red, green and blue scaled by k.
ImU32 darker(ImU32 color, float k) {
    const auto ch = [&](int shift) {
        return static_cast<ImU32>(static_cast<float>((color >> shift) & 0xFF) * k) << shift;
    };
    return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) |
           (color & IM_COL32_A_MASK);
}

// A chest: a lid rounded on top over a box, the seam between them and a lock
// in a darker shade (left out of the halo and when too small to see).
void draw_chest(ImDrawList* dl, ImVec2 p, float r, float grow, ImU32 color) {
    const float hw = r * 1.35f + grow;
    const float top = p.y - r * 1.05f - grow;
    const float seam = p.y - r * 0.2f;
    const float bottom = p.y + r * 0.95f + grow;
    dl->AddRectFilled(ImVec2(p.x - hw, top), ImVec2(p.x + hw, seam + 0.5f), color, r * 0.55f + grow,
                      ImDrawFlags_RoundCornersTop);
    dl->AddRectFilled(ImVec2(p.x - hw, seam), ImVec2(p.x + hw, bottom), color);
    if (grow > 0.0f || r < 2.5f) {
        return;
    }
    const ImU32 dark = darker(color, 0.4f);
    const float line = (std::max)(1.0f, r * 0.18f);
    dl->AddLine(ImVec2(p.x - hw, seam), ImVec2(p.x + hw, seam), dark, line);
    const float lock = (std::max)(1.0f, r * 0.28f);
    dl->AddRectFilled(ImVec2(p.x - lock, seam - lock), ImVec2(p.x + lock, seam + lock * 1.4f), dark);
}

// A person: a head over rounded shoulders, a gap between them (filled in the
// halo).
void draw_person(ImDrawList* dl, ImVec2 p, float r, float grow, ImU32 color) {
    dl->AddCircleFilled(ImVec2(p.x, p.y - r * 0.6f), r * 0.55f + grow, color, 12);
    const float hw = r * 1.05f + grow;
    dl->AddRectFilled(ImVec2(p.x - hw, p.y + r * 0.1f - grow), ImVec2(p.x + hw, p.y + r * 1.1f + grow),
                      color, r * 0.7f + grow, ImDrawFlags_RoundCornersTop);
}

// A speech bubble: a rounded box with a tail down to the left and three dots
// in a darker shade (left out of the halo and when too small to see).
void draw_speech(ImDrawList* dl, ImVec2 p, float r, float grow, ImU32 color) {
    const float hw = r * 1.35f + grow;
    const float top = p.y - r * 1.0f - grow;
    const float bottom = p.y + r * 0.55f;
    dl->AddRectFilled(ImVec2(p.x - hw, top), ImVec2(p.x + hw, bottom + grow), color, r * 0.5f + grow);
    dl->AddTriangleFilled(ImVec2(p.x - r * 0.8f - grow, bottom - 0.5f),
                          ImVec2(p.x - r * 0.05f + grow, bottom - 0.5f),
                          ImVec2(p.x - r * 0.95f - grow, p.y + r * 1.25f + grow * 1.4f), color);
    if (grow > 0.0f || r < 2.5f) {
        return;
    }
    const ImU32 dark = darker(color, 0.4f);
    const float y = (top + bottom) * 0.5f;
    const float dot = (std::max)(0.8f, r * 0.2f);
    for (int i = -1; i <= 1; ++i) {
        dl->AddCircleFilled(ImVec2(p.x + static_cast<float>(i) * r * 0.65f, y), dot, dark, 6);
    }
}

// A skull: a round cranium over a narrower jaw, the eyes and the nose in a
// darker shade (left out of the halo and when too small to see).
void draw_skull(ImDrawList* dl, ImVec2 p, float r, float grow, ImU32 color) {
    const ImVec2 c(p.x, p.y - r * 0.2f);
    dl->AddCircleFilled(c, r * 1.1f + grow, color, 16);
    const float jaw = r * 0.6f + grow;
    dl->AddRectFilled(ImVec2(p.x - jaw, p.y + r * 0.4f), ImVec2(p.x + jaw, p.y + r * 1.25f + grow), color,
                      r * 0.25f + grow, ImDrawFlags_RoundCornersBottom);
    if (grow > 0.0f || r < 2.5f) {
        return;
    }
    const ImU32 dark = darker(color, 0.3f);
    const float eye = r * 0.32f;
    dl->AddCircleFilled(ImVec2(p.x - r * 0.42f, c.y + r * 0.1f), eye, dark, 8);
    dl->AddCircleFilled(ImVec2(p.x + r * 0.42f, c.y + r * 0.1f), eye, dark, 8);
    dl->AddTriangleFilled(ImVec2(p.x, c.y + r * 0.45f), ImVec2(p.x + r * 0.16f, c.y + r * 0.78f),
                          ImVec2(p.x - r * 0.16f, c.y + r * 0.78f), dark);
}

}  // namespace

void draw_shape(ImDrawList* dl, Shape shape, ImVec2 p, float r, float grow, ImU32 color) {
    const float ring = (std::max)(1.2f, r * 0.4f) + 2.0f * grow;
    const float rg = r + grow;
    switch (shape) {
        case Shape::Dot:
            dl->AddCircleFilled(p, rg, color, 12);
            break;
        case Shape::Ring:
            dl->AddCircle(p, r, color, 14, ring);
            break;
        case Shape::RingDot:
            dl->AddCircle(p, r * 1.6f, color, 16, (std::max)(1.5f, r * 0.6f) + 2.0f * grow);
            dl->AddCircleFilled(p, r * 0.6f + grow, color, 10);
            break;
        case Shape::Square:
            dl->AddRectFilled(ImVec2(p.x - r * 0.9f - grow, p.y - r * 0.9f - grow),
                              ImVec2(p.x + r * 0.9f + grow, p.y + r * 0.9f + grow), color);
            break;
        case Shape::Diamond: {
            const float d = r * 1.3f + grow * 1.41f;
            dl->AddQuadFilled(ImVec2(p.x, p.y - d), ImVec2(p.x + d, p.y), ImVec2(p.x, p.y + d),
                              ImVec2(p.x - d, p.y), color);
            break;
        }
        case Shape::Triangle: {
            // Centred on its centroid; grow moves each side out by about grow.
            const float t = r + grow * 0.55f;
            dl->AddTriangleFilled(ImVec2(p.x, p.y - t * 1.8f - grow), ImVec2(p.x + t * 1.6f + grow, p.y + t),
                                  ImVec2(p.x - t * 1.6f - grow, p.y + t), color);
            break;
        }
        case Shape::Cross:
        case Shape::Plus: {
            const float a = (shape == Shape::Cross ? r * 0.95f : r * 1.3f) + grow;
            const float w = (std::max)(1.5f, r * 0.5f) + 2.0f * grow;
            if (shape == Shape::Cross) {
                dl->AddLine(ImVec2(p.x - a, p.y - a), ImVec2(p.x + a, p.y + a), color, w);
                dl->AddLine(ImVec2(p.x - a, p.y + a), ImVec2(p.x + a, p.y - a), color, w);
            } else {
                dl->AddLine(ImVec2(p.x - a, p.y), ImVec2(p.x + a, p.y), color, w);
                dl->AddLine(ImVec2(p.x, p.y - a), ImVec2(p.x, p.y + a), color, w);
            }
            break;
        }
        case Shape::Star: {
            // Ten triangles about the centre: the star is not convex.
            ImVec2 pts[10];
            for (int i = 0; i < 10; ++i) {
                const float a = -IM_PI * 0.5f + static_cast<float>(i) * IM_PI / 5.0f;
                const float rr = (i % 2 == 0 ? r * 1.6f : r * 0.7f) + grow * (i % 2 == 0 ? 1.6f : 1.0f);
                pts[i] = ImVec2(p.x + std::cos(a) * rr, p.y + std::sin(a) * rr);
            }
            for (int i = 0; i < 10; ++i) {
                dl->AddTriangleFilled(p, pts[i], pts[(i + 1) % 10], color);
            }
            break;
        }
        case Shape::Chest:
            draw_chest(dl, p, r, grow, color);
            break;
        case Shape::Person:
            draw_person(dl, p, r, grow, color);
            break;
        case Shape::Speech:
            draw_speech(dl, p, r, grow, color);
            break;
        case Shape::Skull:
            draw_skull(dl, p, r, grow, color);
            break;
    }
}

float shape_extent(Shape shape, float r) {
    switch (shape) {
        case Shape::RingDot:
            return r * 1.6f + 1.0f;
        case Shape::Diamond:
        case Shape::Plus:
            return r * 1.3f;
        case Shape::Chest:
        case Shape::Speech:
            return r * 1.35f;
        case Shape::Person:
            return r * 1.05f;
        case Shape::Skull:
            return r * 1.1f;
        case Shape::Triangle:
        case Shape::Star:
            return r * 1.6f;
        case Shape::Dot:
        case Shape::Ring:
        case Shape::Square:
        case Shape::Cross:
            break;
    }
    return r;
}

void marks_install_settings() {
    ImGuiSettingsHandler h;
    h.TypeName = "PoE2Marks";
    h.TypeHash = ImHashStr("PoE2Marks");
    h.ReadOpenFn = settings_open;
    h.ReadLineFn = settings_line;
    h.WriteAllFn = settings_write;
    ImGui::AddSettingsHandler(&h);
}

void marks_colors(std::vector<int>* out) {
    for (const auto& [key, k] : g_kinds) {
        out->push_back(k.style.rgb);
    }
}

void marks_options(const game::Scene& scene, std::span<const int> in_use) {
    // How many of each kind are in the area; every one of them known.
    std::map<const Kind*, int> here;
    for (const Mark& m : scene.marks) {
        ++here[&kind_of(m).second];
    }
    ImGui::Checkbox("only those in this area", &g_here_only);
    ImGui::SameLine();
    ImGui::TextDisabled("(%zu kinds seen)", g_kinds.size());

    // The built-in kinds, then those in the area, then the rest, each by name.
    std::vector<std::pair<const std::string*, Kind*>> rows;
    for (auto& [key, k] : g_kinds) {
        rows.emplace_back(&key, &k);
    }
    const auto rank = [&](const Kind* k) { return built_in(*k) ? 0 : here.contains(k) ? 1 : 2; };
    std::stable_sort(rows.begin(), rows.end(),
                     [&](const auto& a, const auto& b) { return rank(a.second) < rank(b.second); });

    bool dirty = false;
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
                                       ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH;
    const float height = ImGui::GetFrameHeightWithSpacing() *
                         static_cast<float>((std::min)(rows.size(), std::size_t{14}) + 1);
    if (ImGui::BeginTable("kinds", 8, kFlags, ImVec2(0.0f, height))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("kind", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("icon");
        ImGui::TableSetupColumn("");
        ImGui::TableSetupColumn("size");
        ImGui::TableSetupColumn("label");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (const auto& [key, k] : rows) {
            const auto it = here.find(k);
            const int n = it == here.end() ? 0 : it->second;
            if (g_here_only && n == 0) {
                continue;
            }
            dirty |= kind_row(*key, *k, n, in_use);
        }
        ImGui::EndTable();
    }
    if (dirty) {
        ImGui::MarkIniSettingsDirty();
    }
}

}  // namespace poe2::ui
