#include "ui/panel.hpp"

#include "build_id.hpp"
#include "game/danger.hpp"
#include "game/guard.hpp"
#include "game/image.hpp"
#include "host/overlay.hpp"
#include "host/parts.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <shlobj.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace poe2::ui {
namespace {

bool g_panel = true;

std::string utf8(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr,
                                      0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr,
                        nullptr);
    return out;
}

// %APPDATA%\poe2-re\imgui.ini, the directory made; empty when there is none.
std::string ini_path() {
    PWSTR appdata = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata))) {
        return {};
    }
    std::filesystem::path dir = std::filesystem::path(appdata) / L"poe2-re";
    CoTaskMemFree(appdata);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return ec ? std::string() : utf8((dir / L"imgui.ini").wstring());
}

std::string utc(std::uint32_t timestamp) {
    const std::time_t t = timestamp;
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tm);
    return buf;
}

// Build, overlay, game, renderer, area and where the event log goes.
void status_tab(const game::Scene& scene) {
    ImGui::TextDisabled("build %s", poe2::kBuildId);
    if (const auto* slot = poe2::overlay::slot()) {
        const auto status = static_cast<poe2::overlay::Status>(slot->status);
        ImGui::Text("status: %s   faults: %ld", poe2::overlay::status_name(status), slot->faults);
        if (slot->note[0] != '\0') {
            ImGui::TextWrapped("note: %s", slot->note);
        }
    }
    ImGui::SeparatorText("game");
    const auto& image = poe2::game::image();
    ImGui::Text("pid %lu   base 0x%llx   size 0x%x", GetCurrentProcessId(),
                static_cast<unsigned long long>(image.base), image.size);
    ImGui::Text("build stamp 0x%08x (%s)", image.timestamp, utc(image.timestamp).c_str());
    ImGui::SeparatorText("renderer");
    const auto& frames = poe2::overlay::frame_stats();
    ImGui::Text("%s  %ux%u  %.0f fps  %llu frames", frames.api, frames.width, frames.height,
                frames.fps, static_cast<unsigned long long>(frames.frames));
    ImGui::SeparatorText("area");
    if (scene.ok) {
        ImGui::Text("%s (%s)", scene.area_name.c_str(), scene.area_id.c_str());
    } else {
        ImGui::TextDisabled("%s", scene.why.c_str());
    }
    ImGui::SeparatorText("event log");
    ImGui::TextWrapped("%s", poe2::overlay::g_events.path().c_str());
}

// What is dangerous, and where it shows (game/danger.hpp).
void danger_tab() {
    auto& options = game::danger_options();
    const auto toggle = [](const char* label, std::atomic<bool>& option, const char* tip) {
        bool on = option.load();
        if (ImGui::Checkbox(label, &on)) {
            option.store(on);
            ImGui::MarkIniSettingsDirty();
        }
        ImGui::SetItemTooltip("%s", tip);
    };
    ImGui::SeparatorText("what");
    toggle("attacks under way", options.attacks,
           "a melee swing's reach towards its aim, or a line to where an attack aims,\n"
           "filling up until it hits");
    toggle("ground effects", options.grounds,
           "hostile burning, chilled, caustic, ... ground, fading out as it ends");
    toggle("monsters' reach", options.reach, "a faint ring: how far each monster attacks from");
    toggle("projectiles", options.projectiles,
           "hostile projectiles in flight: where each will be over the next second");
    ImGui::SeparatorText("where");
    toggle("on the large map", options.on_map, "on the game's large map, with its marks");
    toggle("in the world", options.in_world, "on the ground where it is, under the game's UI");
}

// What the guard does (game/guard.hpp), and how it stands.
void guard_tab(const game::Scene& scene) {
    auto& o = game::guard_options();
    if (const auto& why = game::guard_unavailable(); !why.empty()) {
        ImGui::TextWrapped("unavailable: %s", why.c_str());
        return;
    }
    // A checkbox and its threshold (percent of the pool).
    const auto rule = [](const char* label, std::atomic<bool>& on, std::atomic<float>& at,
                         const char* tip) {
        ImGui::PushID(label);
        bool v = on.load();
        if (ImGui::Checkbox(label, &v)) {
            on.store(v);
            ImGui::MarkIniSettingsDirty();
        }
        ImGui::SetItemTooltip("%s", tip);
        ImGui::SameLine(200);
        ImGui::SetNextItemWidth(-1);
        float pct = at.load() * 100.0f;
        if (ImGui::SliderFloat("##at", &pct, 5.0f, 95.0f, "at %.0f%%")) {
            at.store(pct / 100.0f);
            ImGui::MarkIniSettingsDirty();
        }
        ImGui::PopID();
    };
    ImGui::SeparatorText("flasks");
    rule("life flask", o.life_flask, o.life_flask_at,
         "the first life flask with charges, when life (unreserved) falls to this");
    rule("mana flask", o.mana_flask, o.mana_flask_at,
         "the first mana flask with charges, when mana (unreserved) falls to this");
    float every = o.flask_every_s.load();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##every", &every, 0.5f, 10.0f, "again at most every %.1f s")) {
        o.flask_every_s.store(every);
        ImGui::MarkIniSettingsDirty();
    }
    ImGui::SetItemTooltip("while the pool stays at or below its threshold");
    ImGui::SeparatorText("pause");
    rule("pause", o.pause, o.pause_at,
         "opens the Esc menu (the game pauses) once when life + energy shield fall\n"
         "to this; not again until they have been above it");
    ImGui::SeparatorText("now");
    if (scene.ok) {
        const auto pool = [](const char* name, const game::Pool& p) {
            ImGui::Text("%-6s %6d / %-6d %3.0f%%", name, p.current, p.max, p.fraction() * 100.0f);
        };
        pool("life", scene.life);
        pool("mana", scene.mana);
        pool("es", scene.es);
        if (scene.paused) {
            ImGui::TextDisabled("paused");
        }
    } else {
        ImGui::TextDisabled("%s", scene.why.c_str());
    }
    if (const std::string note = game::guard_note(); !note.empty()) {
        ImGui::TextWrapped("last: %s", note.c_str());
    }
}

// The options in the ini, as [poe2-re][<section>] with key=value lines: the
// danger's (0/1) and the guard's (0/1, fractions, seconds).
struct Setting {
    std::string_view section;
    std::string_view key;
    std::atomic<bool>* flag = nullptr;
    std::atomic<float>* number = nullptr;
};

const std::vector<Setting>& settings() {
    static const std::vector<Setting> all = [] {
        auto& d = game::danger_options();
        auto& g = game::guard_options();
        return std::vector<Setting>{
            {"danger", "attacks", &d.attacks},
            {"danger", "grounds", &d.grounds},
            {"danger", "reach", &d.reach},
            {"danger", "projectiles", &d.projectiles},
            {"danger", "on_map", &d.on_map},
            {"danger", "in_world", &d.in_world},
            {"guard", "life_flask", &g.life_flask},
            {"guard", "life_flask_at", nullptr, &g.life_flask_at},
            {"guard", "mana_flask", &g.mana_flask},
            {"guard", "mana_flask_at", nullptr, &g.mana_flask_at},
            {"guard", "flask_every_s", nullptr, &g.flask_every_s},
            {"guard", "pause", &g.pause},
            {"guard", "pause_at", nullptr, &g.pause_at},
        };
    }();
    return all;
}

void install_option_settings() {
    ImGuiSettingsHandler h;
    h.TypeName = "poe2-re";
    h.TypeHash = ImHashStr("poe2-re");
    // The entry is the section's name, one of settings()' (static).
    h.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler*, const char* name) -> void* {
        for (const auto& s : settings()) {
            if (s.section == name) {
                return const_cast<char*>(s.section.data());
            }
        }
        return nullptr;
    };
    h.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
        const std::string_view section(static_cast<const char*>(entry));
        const std::string_view l(line);
        for (const auto& s : settings()) {
            if (s.section != section || l.size() <= s.key.size() || !l.starts_with(s.key) ||
                l[s.key.size()] != '=') {
                continue;
            }
            const std::string value(l.substr(s.key.size() + 1));
            if (s.flag != nullptr) {
                s.flag->store(value != "0");
            } else {
                s.number->store(std::strtof(value.c_str(), nullptr));
            }
        }
    };
    h.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* out) {
        std::string_view section;
        for (const auto& s : settings()) {
            if (s.section != section) {
                out->appendf("%s[%s][%.*s]\n", section.empty() ? "" : "\n", handler->TypeName,
                             static_cast<int>(s.section.size()), s.section.data());
                section = s.section;
            }
            if (s.flag != nullptr) {
                out->appendf("%.*s=%d\n", static_cast<int>(s.key.size()), s.key.data(),
                             s.flag->load() ? 1 : 0);
            } else {
                out->appendf("%.*s=%g\n", static_cast<int>(s.key.size()), s.key.data(),
                             static_cast<double>(s.number->load()));
            }
        }
        out->append("\n");
    };
    ImGui::AddSettingsHandler(&h);
}

void draw_panel(const game::Scene& scene) {
    ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(420, 0), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("poe2-re", &g_panel)) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("status")) {
            status_tab(scene);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("danger")) {
            danger_tab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("guard")) {
            guard_tab(scene);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("F10 this panel · Ctrl+wheel zooms the game's map");
    ImGui::PopStyleColor();
    ImGui::End();
}

}  // namespace

void install_settings() {
    static const std::string path = ini_path();
    install_option_settings();
    ImGui::GetIO().IniFilename = path.empty() ? nullptr : path.c_str();
    auto e = poe2::overlay::host_event("settings", !path.empty());
    e.add("path", path);
    events().write(std::move(e));
}

bool visible() {
    return g_panel;
}

void draw(const game::Scene& scene) {
    if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) {
        g_panel = !g_panel;
    }
    if (g_panel) {
        draw_panel(scene);
    }
}

}  // namespace poe2::ui
