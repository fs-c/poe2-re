#pragma once

// The game's own UI controls, made and driven by the overlay
// (docs/game/ui.md "Our own controls"): controls made by type name or from a
// .ui file (game/game_files.hpp serves ours), found by their id, put into
// the game's tree and taken out again; their text, their state, and their
// events connected to the overlay.
//
// Everything but control_sites and delegates_init runs on the game's UI
// thread (in the UI root's update, or in an event the game fires there), and
// inside a guard: the calls are the game's code, which may fault, and
// load_ui throws when a file does not parse.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace poe2::game::ui {

// The game's functions the overlay calls, found by pattern once; nothing when
// one does not match once (`why` says which).
struct ControlSites {
    std::uintptr_t create_by_type_name = 0;
    std::uintptr_t load_ui_file = 0;
    std::uintptr_t find_child_by_path = 0;
    std::uintptr_t insert_child = 0;
    std::uintptr_t remove_child_at = 0;
    std::uintptr_t destroy_control = 0;
    std::uintptr_t set_visible = 0;
    std::uintptr_t wstring_assign = 0;
    std::uintptr_t get_signal_a = 0;
    std::uintptr_t get_signal_b = 0;
    std::uintptr_t signal_grow = 0;
    std::uintptr_t create_child_slider = 0;
    std::uintptr_t add_tab = 0;
    std::uintptr_t set_collapsed = 0;
};
[[nodiscard]] const ControlSites* control_sites(std::string* why);

// ---- The tree ----------------------------------------------------------------

// A new control of a type the game registers ("Frame", "Label", ...),
// owned by no one yet; 0 for a type it does not know.
[[nodiscard]] std::uintptr_t create_control(const ControlSites& s, std::uintptr_t manager,
                                            const std::wstring& type);
// The control's ControlManager (a control made for the tree takes its
// parent's).
[[nodiscard]] std::uintptr_t control_manager(std::uintptr_t control);
// The top-level blocks of the .ui file at `path` made children of `control`.
// Throws the game's error when the file does not parse (every child of
// `control` then removed): load into a control of the overlay's own.
void load_ui(const ControlSites& s, std::uintptr_t control, const std::wstring& path);
// The descendant at `path` (ids joined by "."), 0 when there is none.
[[nodiscard]] std::uintptr_t find_child(const ControlSites& s, std::uintptr_t control,
                                        std::wstring_view path);
[[nodiscard]] std::size_t child_count(std::uintptr_t control);
[[nodiscard]] std::uintptr_t child_at(std::uintptr_t control, std::size_t index);
[[nodiscard]] std::uintptr_t parent(std::uintptr_t control);
// `child` (with no parent) the last of `parent`'s children, or at `index`
// among them (children draw in their order: a later one over an earlier).
void add_child(const ControlSites& s, std::uintptr_t parent, std::uintptr_t child);
void insert_child(const ControlSites& s, std::uintptr_t parent, std::size_t index,
                  std::uintptr_t child);
// Where `child` is among `parent`'s children; nothing when it is not one.
[[nodiscard]] std::optional<std::size_t> child_index(std::uintptr_t parent, std::uintptr_t child);
// `child` taken out of its parent's children and returned (its parent
// cleared); 0 when it has no parent.
std::uintptr_t take_out(const ControlSites& s, std::uintptr_t child);
// A control out of the tree destroyed, and its children with it.
void destroy(const ControlSites& s, std::uintptr_t control);
// The control's id (UiControl.name).
[[nodiscard]] std::string id(std::uintptr_t control);
void set_id(const ControlSites& s, std::uintptr_t control, std::wstring_view id);

void set_visible(const ControlSites& s, std::uintptr_t control, bool visible);
[[nodiscard]] bool visible(std::uintptr_t control);
void set_size(std::uintptr_t control, float width, float height);

// ---- Text and state -------------------------------------------------------

// A Label's text (a TextBox's too, a Button's is its label's).
[[nodiscard]] std::string text(std::uintptr_t label);
void set_text(const ControlSites& s, std::uintptr_t label, std::wstring_view text);
[[nodiscard]] std::uintptr_t button_label(std::uintptr_t button);

[[nodiscard]] bool checked(std::uintptr_t check_box);
// `notify`: the change event fires (as for a click).
void set_checked(std::uintptr_t check_box, bool checked, bool notify);

// The combo boxes' items (ComboBox, FourComboBox): one added at the end
// (the first added is selected); the selected one.
void add_item(const ControlSites& s, std::uintptr_t combo_box, std::wstring_view text);
[[nodiscard]] std::optional<std::size_t> selected_item(std::uintptr_t combo_box);

// A slider (made in code only) the last child of `parent`.
[[nodiscard]] std::uintptr_t create_slider(const ControlSites& s, std::uintptr_t parent);
void set_slider_range(std::uintptr_t slider, int min, int max);
void set_slider_value(std::uintptr_t slider, int value, bool notify);
[[nodiscard]] int slider_value(std::uintptr_t slider);

// A ProgressBar's fill: `fraction` (0..1) of it in `argb`.
void set_progress(std::uintptr_t bar, float fraction, std::uint32_t argb);

// A TabContainer's tab (made in code only) added, its index returned; its
// page (a control to put the tab's content in); the selected tab.
std::size_t add_tab(const ControlSites& s, std::uintptr_t tabs, std::wstring_view title);
[[nodiscard]] std::uintptr_t tab_page(std::uintptr_t tabs, std::size_t index);
[[nodiscard]] std::optional<std::size_t> selected_tab(std::uintptr_t tabs);

// A CollapsableFrame collapsed (its height kept, hidden) or expanded.
void set_collapsed(const ControlSites& s, std::uintptr_t frame, bool collapsed);
[[nodiscard]] bool collapsed(std::uintptr_t frame);

// ---- Events -----------------------------------------------------------------

// The overlay's delegates: game event entries whose code is not the DLL's
// (a page made once and never freed), so that an entry the game keeps after
// the DLL has gone does nothing rather than fault. Each calls the dispatch
// with the id it was connected with and the event's argument; with no
// dispatch set, nothing. False (`why`) when the page cannot be made.
bool delegates_init(std::string* why);
using Dispatch = void (*)(std::uintptr_t id, std::uintptr_t arg);
// Set on start, null before the DLL goes.
void set_dispatch(Dispatch dispatch);

// Which event signature an event member is of (each has its getter).
enum class Signal {
    A,  // BasicButton's click, CheckBox's change: the control the argument
    B,  // Label's (and TextBox's) text change: the control the argument
};
// The event at `event` (a control's event member) calls the dispatch with
// `id` until the control is destroyed.
void connect(const ControlSites& s, Signal signal, std::uintptr_t event, std::uintptr_t id);

}  // namespace poe2::game::ui
