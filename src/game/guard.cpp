#include "game/guard.hpp"

#include "base/event_log.hpp"
#include "game/access.hpp"
#include "game/image.hpp"
#include "game/offsets.hpp"
#include "game/pattern.hpp"

#include <format>
#include <mutex>

namespace poe2::game {
namespace {

using std::uintptr_t;
namespace o = off;

using FindFlaskOfClassFn = o::FlaskSlotFound* (*)(o::FlaskSlotFound* out, uintptr_t session,
                                                  std::uint32_t item_class);
using UseFlaskSlotFn = std::uint8_t (*)(uintptr_t session, std::uint32_t slot);
using OpenEscapeMenuFn = void (*)(uintptr_t in_game_state);

struct Sites {
    FindFlaskOfClassFn find_flask_of_class = nullptr;
    UseFlaskSlotFn use_flask_slot = nullptr;
    OpenEscapeMenuFn open_escape_menu = nullptr;
    std::string why;  // "" when every one is found
};

Sites find_sites() {
    Sites s;
    if (image().timestamp != o::kBuild) {
        s.why = std::format("the game is build 0x{:08x}, the offsets are of 0x{:08x}",
                            image().timestamp, o::kBuild);
        return s;
    }
    const auto site = [&](std::string_view aob, const char* name) -> uintptr_t {
        std::string w;
        const auto hit = find_unique(aob, &w);
        if (!hit) {
            s.why += std::string(name) + ": " + w + "; ";
            return 0;
        }
        return *hit;
    };
    s.find_flask_of_class = reinterpret_cast<FindFlaskOfClassFn>(
        site(o::kFindFlaskOfClassAob, "find_flask_of_class"));
    s.use_flask_slot = reinterpret_cast<UseFlaskSlotFn>(site(o::kUseFlaskSlotAob, "use_flask_slot"));
    s.open_escape_menu =
        reinterpret_cast<OpenEscapeMenuFn>(site(o::kOpenEscapeMenuAob, "open_escape_menu"));
    auto e = events().event("scan");
    e.add("what", "guard").add("ok", s.why.empty()).add("why", s.why);
    events().write(std::move(e));
    return s;
}

// Found once, by whichever thread asks first.
const Sites& sites() {
    static const Sites found = find_sites();
    return found;
}

std::mutex g_note_mu;
std::string g_note;

void set_note(std::string note) {
    std::lock_guard<std::mutex> lock(g_note_mu);
    g_note = std::move(note);
}

}  // namespace

GuardOptions& guard_options() {
    static GuardOptions options;
    return options;
}

const char* act_name(Act act) {
    switch (act) {
        case Act::LifeFlask:
            return "life_flask";
        case Act::ManaFlask:
            return "mana_flask";
        case Act::Pause:
            return "pause";
    }
    return "?";
}

const std::string& guard_unavailable() {
    return sites().why;
}

std::vector<ActRequest> Guard::update(const Scene& scene) {
    std::vector<ActRequest> out;
    const auto& opt = guard_options();
    const bool any = opt.life_flask.load() || opt.mana_flask.load() || opt.pause.load();
    if (!scene.ok || scene.paused || scene.life.current <= 0 || !any ||
        !guard_unavailable().empty()) {
        return out;
    }
    const double now = scene_clock();
    const double every = opt.flask_every_s.load();
    const auto flask = [&](bool on, float at, const Pool& pool, double* last, Act act) {
        const float f = pool.fraction();
        if (on && pool.max > 0 && f <= at && now - *last >= every) {
            *last = now;
            out.push_back({act, f});
        }
    };
    flask(opt.life_flask.load(), opt.life_flask_at.load(), scene.life, &life_flask_at_,
          Act::LifeFlask);
    flask(opt.mana_flask.load(), opt.mana_flask_at.load(), scene.mana, &mana_flask_at_,
          Act::ManaFlask);

    const Pool health{scene.life.current + scene.es.current, scene.life.max + scene.es.max};
    const float h = health.fraction();
    if (h > opt.pause_at.load()) {
        pause_armed_ = true;
    } else if (pause_armed_) {
        pause_armed_ = false;
        if (opt.pause.load()) {
            out.push_back({Act::Pause, h});
        }
    }
    return out;
}

void perform(const ActRequest& request) {
    const Sites& s = sites();
    auto e = events().event("guard");
    e.add("what", act_name(request.act)).add("at", request.at);
    const auto done = [&](bool ok, const std::string& note) {
        e.add("ok", ok);
        events().write(std::move(e));
        set_note(std::format("{} at {:.0f}%: {}", act_name(request.act), request.at * 100.0f, note));
    };
    if (!s.why.empty()) {
        e.add("why", s.why);
        done(false, s.why);
        return;
    }
    const Roots r = read_roots();
    if (r.in_game == 0 || r.instance_session == 0) {
        done(false, "not in game");
        return;
    }
    switch (request.act) {
        case Act::LifeFlask:
        case Act::ManaFlask: {
            const std::uint32_t item_class =
                request.act == Act::LifeFlask ? o::kItemClassLifeFlask : o::kItemClassManaFlask;
            o::FlaskSlotFound found{};
            s.find_flask_of_class(&found, r.instance_session, item_class);
            if (found.found == 0) {
                done(false, "no flask of its class with charges");
                return;
            }
            const std::uint8_t result = s.use_flask_slot(r.instance_session, found.slot);
            e.add("slot", found.slot).add("result", std::uint32_t{result});
            done(result == 0, std::format("slot {} -> {}", found.slot + 1,
                                          result == 0   ? "used"
                                          : result == 1 ? "no charges"
                                                        : "not used"));
            return;
        }
        case Act::Pause: {
            s.open_escape_menu(r.in_game);
            // The EscapeState builds its menu as it is pushed: none in town,
            // where the game does not pause (its floating menu instead).
            const bool menu = pause_screen(r.the_game) != 0;
            e.add("menu", menu);
            done(menu, menu ? "the Esc menu is open" : "no Esc menu (town?)");
            return;
        }
    }
}

std::string guard_note() {
    std::lock_guard<std::mutex> lock(g_note_mu);
    return g_note;
}

}  // namespace poe2::game
