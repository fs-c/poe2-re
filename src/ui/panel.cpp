#include "ui/panel.hpp"

#include "build_id.hpp"
#include "game/danger.hpp"
#include "game/image.hpp"
#include "host/overlay.hpp"
#include "host/parts.hpp"

#include "imgui.h"
#include "imgui_internal.h"

#include <shlobj.h>

#include <array>
#include <atomic>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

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

// The danger's options in the ini, as [poe2-re][danger] with key=0/1 lines.
using Option = std::pair<std::string_view, std::atomic<bool> game::DangerOptions::*>;
constexpr std::array<Option, 6> kOptions = {{
    {"attacks", &game::DangerOptions::attacks},
    {"grounds", &game::DangerOptions::grounds},
    {"reach", &game::DangerOptions::reach},
    {"projectiles", &game::DangerOptions::projectiles},
    {"on_map", &game::DangerOptions::on_map},
    {"in_world", &game::DangerOptions::in_world},
}};

void install_danger_settings() {
    ImGuiSettingsHandler h;
    h.TypeName = "poe2-re";
    h.TypeHash = ImHashStr("poe2-re");
    h.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler*, const char* name) -> void* {
        return std::string_view(name) == "danger" ? &game::danger_options() : nullptr;
    };
    h.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
        auto* options = static_cast<game::DangerOptions*>(entry);
        const std::string_view l(line);
        for (const auto& [key, option] : kOptions) {
            if (l.size() > key.size() && l.starts_with(key) && l[key.size()] == '=') {
                (options->*option).store(l.substr(key.size() + 1) != "0");
            }
        }
    };
    h.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* out) {
        const auto& options = game::danger_options();
        out->appendf("[%s][danger]\n", handler->TypeName);
        for (const auto& [key, option] : kOptions) {
            out->appendf("%.*s=%d\n", static_cast<int>(key.size()), key.data(),
                         (options.*option).load() ? 1 : 0);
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
    install_danger_settings();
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
