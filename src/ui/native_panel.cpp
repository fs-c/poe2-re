#include "ui/native_panel.hpp"

#include "base/event_log.hpp"
#include "game/game_files.hpp"
#include "game/memory.hpp"
#include "game/offsets.hpp"

#include <windows.h>

#include <shlobj.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace poe2::ui::native {
namespace {

namespace gu = game::ui;
using game::utf16;
using game::utf8;
using std::uintptr_t;

constexpr std::wstring_view kPanelFile = L"Metadata/UI/poe2-re/Panel.ui";
// The ids of the file's top-level blocks: the panel (a child of the UI
// root), the contents of its tabs (moved into the tabs' pages), its entry in
// the HUD's menu.
constexpr std::wstring_view kPanelId = L"poe2re_panel";
constexpr std::wstring_view kTabContentsId = L"poe2re_tab_contents";
constexpr std::wstring_view kMenuButtonId = L"poe2re_menu_button";
// The HUD's menu (HUD.ui): the "menu" StackLayout in HUDLeft.
constexpr std::wstring_view kHudMenu = L"HUDLeft.menu";

// The panel: a page of every kind of control, each saying what it did.
constexpr wchar_t kPanelUi[] = LR"ui(
<DEFINITIONS>

template Label
	id = TEMPLATE_POE2RE_LABEL;
	font = Fonts.NormalSC;
	foreground_colour = Colours.LabelTextColour;
	auto_size = true;
	margin = 0, 6, 0, 6;
end

template Button
	id = TEMPLATE_POE2RE_BUTTON;
	size = 320, Sizes[ "Button" ].Size.Height;
	margin = 0, 4, 0, 4;
end

template StackLayout
	id = TEMPLATE_POE2RE_TAB;
	width = 700;
	auto_size = false, true;
	padding = 20, 20, 20, 20;
end

begin Frame
	id = poe2re_panel;
	propagate_properties = false;
	visible = false;
	location = 200, 140;
	width = 820;
	auto_size = false, true;
	padding = 40, 30, 40, 30;
	background = "Art/2DArt/UIImages/Common/Background1", tile;
	border = normal,
		"Art/2DArt/UIImages/Common/OrnateTopLeft", "Art/2DArt/UIImages/Common/OrnateTop", "Art/2DArt/UIImages/Common/OrnateTopRight",
		"Art/2DArt/UIImages/Common/OrnateLeft", "Art/2DArt/UIImages/Common/OrnateRight",
		"Art/2DArt/UIImages/Common/OrnateBottomLeft", "Art/2DArt/UIImages/Common/OrnateBottom", "Art/2DArt/UIImages/Common/OrnateBottomRight";
	border_position = inside;

	begin StackLayout
		id = page;
		width = 740;
		auto_size = false, true;

		begin Label
			id = title;
			font = Fonts.LargeSC;
			foreground_colour = Colours.TitleTextColour;
			auto_size = true;
			text = "poe2-re: every control";
		end

		begin Label based on TEMPLATE_POE2RE_LABEL
			id = status;
			text = "Nothing done yet";
		end

		begin Label based on TEMPLATE_POE2RE_LABEL
			id = clock;
			font = Fonts.Small;
			text = "";
		end

		begin TabContainer
			id = tabs;
			size = 740, 560;
			margin = 0, 8, 0, 8;
		end

		begin Button based on TEMPLATE_POE2RE_BUTTON
			id = close;
			text = "Close";
		end
	end
end

begin Frame
	id = poe2re_tab_contents;

	begin StackLayout based on TEMPLATE_POE2RE_TAB
		id = tab_buttons;

		begin Button based on TEMPLATE_POE2RE_BUTTON
			id = button;
			text = "A Button";
			tip_text = "Counts its clicks";
		end

		begin GreenButton
			id = green_button;
			size = 320, Sizes[ "Button" ].Size.Height;
			margin = 0, 4, 0, 4;
			text = "A GreenButton";
		end

		begin CheckBox
			id = check_box;
			size = 500, 40;
			margin = 0, 6, 0, 6;
			text_side = right;
			font = Fonts.NormalSC;
			foreground_colour = Colours.LabelTextColour;
			text = "A CheckBox";
		end

		begin Button based on TEMPLATE_POE2RE_BUTTON
			id = collapse;
			text = "Collapse";
			tip_text = "Collapses and expands the frame below";
		end

		begin CollapsableFrame
			id = collapsable;
			size = 600, 90;
			margin = 0, 6, 0, 6;
			background_colour = argb( 255, 30, 26, 20 );

			begin Label based on TEMPLATE_POE2RE_LABEL
				location = 20, 20;
				text = "Inside a CollapsableFrame";
			end
		end
	end

	begin StackLayout based on TEMPLATE_POE2RE_TAB
		id = tab_text;

		begin TextBox
			id = text_box;
			size = 600, 55;
			margin = 0, 6, 0, 6;
			font = Fonts[ "TextBox" ].Normal;
		end

		begin Label based on TEMPLATE_POE2RE_LABEL
			id = echo;
			text = "The TextBox's text shows here";
		end

		begin ComboBox
			id = combo_box;
			size = 400, Sizes[ "Button" ].Size.Height;
			margin = 0, 6, 0, 6;
			font = Fonts.Normal;
			foreground_colour = Colours.TitleTextColour;
			drop_height = 200;
		end

		begin FourComboBox
			id = four_combo_box;
			size = 500, 58;
			margin = 0, 6, 0, 6;
			drop_height = 300;
		end
	end

	begin StackLayout based on TEMPLATE_POE2RE_TAB
		id = tab_values;

		begin Label based on TEMPLATE_POE2RE_LABEL
			text = "A slider (made in code), and a ProgressBar following it";
		end

		begin Frame
			id = slider_slot;
			size = 500, 40;
			margin = 0, 6, 0, 6;
		end

		begin ProgressBar
			id = progress;
			size = 500, 24;
			margin = 0, 6, 0, 6;
			background_colour = argb( 255, 20, 20, 20 );
		end

		begin Label based on TEMPLATE_POE2RE_LABEL
			id = slider_value;
			text = "";
		end

		begin ScrollableFrame
			id = scroll;
			size = 600, 160;
			margin = 0, 6, 0, 6;

			begin StackLayout
				id = lines;
				width = 560;
				auto_size = false, true;

				begin Label based on TEMPLATE_POE2RE_LABEL text = "A ScrollableFrame: line 1"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 2"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 3"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 4"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 5"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 6"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 7"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 8"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 9"; end
				begin Label based on TEMPLATE_POE2RE_LABEL text = "Line 10: the last"; end
			end
		end
	end
end

begin IconLabelButton
	id = poe2re_menu_button;
	size = 47, 45;
	margin = 0, 0, 0, 7;
	tip_text = "poe2-re";
	normal_image  = "Art/2DArt/UIImages/InGame/HUDOptionsPanelNormal";
	pressed_image = "Art/2DArt/UIImages/InGame/HUDOptionsPanelDown";
	hover_image   = "Art/2DArt/UIImages/InGame/HUDOptionsPanelHover";
end
)ui";

// The tabs, in order: their titles, and the ids of their contents.
struct Tab {
    const wchar_t* title;
    std::wstring_view contents;
};
constexpr std::array kTabs = {
    Tab{L"Buttons", L"tab_buttons"},
    Tab{L"Text", L"tab_text"},
    Tab{L"Values", L"tab_values"},
};

// The combo boxes' items.
constexpr std::array<std::wstring_view, 3> kItems = {L"First", L"Second", L"Third"};

// The slider's colour of the ProgressBar's fill.
constexpr std::uint32_t kProgressColour = 0xFFC8A040;

// What a delegate's id says fired.
enum Id : uintptr_t {
    kMenuButton = 1,
    kButton,
    kGreenButton,
    kCheckBox,
    kCollapse,
    kTextBox,
    kComboBox,
    kFourComboBox,
    kSlider,
    kClose,
};

struct Panel {
    uintptr_t ui_root = 0;
    uintptr_t panel = 0;
    uintptr_t menu_button = 0;
    uintptr_t status = 0;
    uintptr_t clock = 0;
    uintptr_t tabs = 0;
    uintptr_t check_box = 0;
    uintptr_t collapsable = 0;
    uintptr_t text_box = 0;
    uintptr_t echo = 0;
    uintptr_t combo_box = 0;
    uintptr_t four_combo_box = 0;
    uintptr_t slider = 0;
    uintptr_t progress = 0;
    uintptr_t slider_value = 0;
    std::optional<std::size_t> tab;
    std::uint64_t frames = 0;
    int clicks = 0;
    int green_clicks = 0;
};
std::optional<Panel> g_panel;
// Said once while the HUD's menu is not there.
bool g_said_waiting = false;

// ---- The open state, kept between loads --------------------------------------

std::filesystem::path settings_path() {
    PWSTR appdata = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata))) {
        return {};
    }
    std::filesystem::path dir = std::filesystem::path(appdata) / L"poe2-re";
    CoTaskMemFree(appdata);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return ec ? std::filesystem::path() : dir / L"native_ui.ini";
}

bool load_open() {
    std::ifstream in(settings_path());
    std::string line;
    while (std::getline(in, line)) {
        if (line == "open=1") {
            return true;
        }
    }
    return false;
}

void save_open(bool open) {
    std::ofstream out(settings_path(), std::ios::trunc);
    out << "open=" << (open ? 1 : 0) << "\n";
}

// ---- Building ----------------------------------------------------------------

void say(std::string_view what, std::string_view detail = {}) {
    auto e = events().event("native_ui");
    e.add("what", what);
    if (!detail.empty()) {
        e.add("detail", detail);
    }
    events().write(std::move(e));
}

uintptr_t hud_menu(const gu::ControlSites& s, uintptr_t ui_root) {
    const uintptr_t hud = game::read_ptr(ui_root + game::off::kUiRootHud);
    return hud != 0 ? gu::find_child(s, hud, kHudMenu) : 0;
}

// Every control of the panel's in the game (an earlier overlay's too) taken
// out and destroyed.
void sweep(const gu::ControlSites& s, uintptr_t ui_root) {
    while (const uintptr_t p = gu::find_child(s, ui_root, kPanelId)) {
        gu::destroy(s, gu::take_out(s, p));
    }
    if (const uintptr_t menu = hud_menu(s, ui_root)) {
        while (const uintptr_t b = gu::find_child(s, menu, kMenuButtonId)) {
            gu::destroy(s, gu::take_out(s, b));
        }
    }
}

uintptr_t need(const gu::ControlSites& s, uintptr_t control, std::wstring_view path) {
    const uintptr_t c = gu::find_child(s, control, path);
    if (c == 0) {
        throw std::runtime_error("the panel has no " + utf8(path));
    }
    return c;
}

std::string item_name(std::optional<std::size_t> index) {
    if (!index) {
        return "nothing";
    }
    return *index < kItems.size() ? utf8(kItems[*index]) : "item " + std::to_string(*index);
}

void show_slider(const Panel& p) {
    const int v = gu::slider_value(p.slider);
    gu::set_progress(p.progress, static_cast<float>(v) / 100.0f, kProgressColour);
}

void build(const gu::ControlSites& s, uintptr_t ui_root) {
    namespace o = game::off;
    const uintptr_t menu = hud_menu(s, ui_root);
    if (menu == 0) {
        if (!g_said_waiting) {
            say("waiting", "the HUD's menu is not there yet");
            g_said_waiting = true;
        }
        return;
    }
    sweep(s, ui_root);
    // Loaded into a control of ours (the file's top-level blocks its
    // children), then moved where they go.
    const uintptr_t holder = gu::create_control(s, gu::control_manager(ui_root), L"Frame");
    if (holder == 0) {
        throw std::runtime_error("no Frame was made");
    }
    gu::load_ui(s, holder, std::wstring(kPanelFile));
    const uintptr_t panel = need(s, holder, kPanelId);
    const uintptr_t contents = need(s, holder, kTabContentsId);
    const uintptr_t button = need(s, holder, kMenuButtonId);
    gu::take_out(s, panel);
    gu::take_out(s, button);
    gu::add_child(s, ui_root, panel);
    gu::add_child(s, menu, button);

    Panel p;
    p.ui_root = ui_root;
    p.panel = panel;
    p.menu_button = button;
    p.status = need(s, panel, L"page.status");
    p.clock = need(s, panel, L"page.clock");
    p.tabs = need(s, panel, L"page.tabs");
    const uintptr_t close = need(s, panel, L"page.close");

    const uintptr_t b = need(s, contents, L"tab_buttons.button");
    const uintptr_t green = need(s, contents, L"tab_buttons.green_button");
    const uintptr_t collapse = need(s, contents, L"tab_buttons.collapse");
    p.check_box = need(s, contents, L"tab_buttons.check_box");
    p.collapsable = need(s, contents, L"tab_buttons.collapsable");
    p.text_box = need(s, contents, L"tab_text.text_box");
    p.echo = need(s, contents, L"tab_text.echo");
    p.combo_box = need(s, contents, L"tab_text.combo_box");
    p.four_combo_box = need(s, contents, L"tab_text.four_combo_box");
    const uintptr_t slider_slot = need(s, contents, L"tab_values.slider_slot");
    p.progress = need(s, contents, L"tab_values.progress");
    p.slider_value = need(s, contents, L"tab_values.slider_value");

    // The tabs' contents into their pages.
    for (const Tab& t : kTabs) {
        const uintptr_t c = need(s, contents, t.contents);
        const std::size_t index = gu::add_tab(s, p.tabs, t.title);
        const uintptr_t page = gu::tab_page(p.tabs, index);
        if (page == 0) {
            throw std::runtime_error("a tab without a page");
        }
        gu::take_out(s, c);
        gu::add_child(s, page, c);
    }
    gu::take_out(s, contents);
    gu::destroy(s, contents);
    gu::destroy(s, holder);

    for (const std::wstring_view item : kItems) {
        gu::add_item(s, p.combo_box, item);
        gu::add_item(s, p.four_combo_box, item);
    }
    p.slider = gu::create_slider(s, slider_slot);
    gu::set_size(p.slider, 500.0f, 40.0f);
    gu::set_slider_range(p.slider, 0, 100);
    gu::set_slider_value(p.slider, 30, false);
    show_slider(p);
    p.tab = gu::selected_tab(p.tabs);

    using gu::Signal;
    gu::connect(s, Signal::A, button + o::kButtonClicked, kMenuButton);
    gu::connect(s, Signal::A, b + o::kButtonClicked, kButton);
    gu::connect(s, Signal::A, green + o::kButtonClicked, kGreenButton);
    gu::connect(s, Signal::A, p.check_box + o::kCheckBoxChanged, kCheckBox);
    gu::connect(s, Signal::A, collapse + o::kButtonClicked, kCollapse);
    gu::connect(s, Signal::B, p.text_box + o::kLabelTextChanged, kTextBox);
    gu::connect(s, Signal::A, p.combo_box + o::kComboBoxPicked, kComboBox);
    gu::connect(s, Signal::A, p.four_combo_box + o::kFourComboBoxPicked, kFourComboBox);
    gu::connect(s, Signal::A, p.slider + o::kSliderChanged, kSlider);
    gu::connect(s, Signal::A, close + o::kButtonClicked, kClose);

    gu::set_visible(s, panel, load_open());
    g_panel = p;
    g_said_waiting = false;
    say("built");
}

// Ours are where they were put: the game has not taken them down.
bool still_there(const gu::ControlSites& s, uintptr_t ui_root) {
    const Panel& p = *g_panel;
    if (p.ui_root != ui_root || gu::find_child(s, ui_root, kPanelId) != p.panel) {
        return false;
    }
    const uintptr_t menu = hud_menu(s, ui_root);
    return menu != 0 && gu::find_child(s, menu, kMenuButtonId) == p.menu_button;
}

void set_open(const gu::ControlSites& s, bool open) {
    gu::set_visible(s, g_panel->panel, open);
    save_open(open);
}

void set_status(const gu::ControlSites& s, const std::string& text) {
    gu::set_text(s, g_panel->status, utf16(text));
}

}  // namespace

void serve_files() {
    game::serve_file(std::wstring(kPanelFile), kPanelUi);
}

void update(const gu::ControlSites& s, uintptr_t ui_root) {
    if (g_panel && !still_there(s, ui_root)) {
        say("rebuilding", "the panel is no longer where it was put");
        g_panel.reset();
    }
    if (!g_panel) {
        build(s, ui_root);
        if (!g_panel) {
            return;
        }
    }
    Panel& p = *g_panel;
    ++p.frames;
    if (!gu::visible(p.panel)) {
        return;
    }
    if (p.frames % 60 == 0) {
        gu::set_text(s, p.clock, L"Frame " + std::to_wstring(p.frames) + L" of the panel");
    }
    // The tab has no event of the kind connect makes: its selection read.
    const std::optional<std::size_t> tab = gu::selected_tab(p.tabs);
    if (tab != p.tab) {
        p.tab = tab;
        const std::string name =
            tab && *tab < kTabs.size() ? utf8(kTabs[*tab].title) : "no tab";
        set_status(s, "The tab: " + name);
        say("tab", name);
    }
}

void on_event(const gu::ControlSites& s, uintptr_t id, uintptr_t arg) {
    if (!g_panel) {
        return;
    }
    Panel& p = *g_panel;
    std::string what;
    std::string detail;
    switch (id) {
        case kMenuButton:
            what = "menu button";
            set_open(s, !gu::visible(p.panel));
            break;
        case kClose:
            what = "close";
            set_open(s, false);
            break;
        case kButton:
            what = "button";
            detail = std::to_string(++p.clicks) + " clicks";
            set_status(s, "The Button: " + detail);
            break;
        case kGreenButton:
            what = "green button";
            detail = std::to_string(++p.green_clicks) + " clicks";
            set_status(s, "The GreenButton: " + detail);
            break;
        case kCheckBox:
            what = "check box";
            detail = gu::checked(p.check_box) ? "checked" : "not checked";
            set_status(s, "The CheckBox: " + detail);
            break;
        case kCollapse:
            what = "collapse";
            gu::set_collapsed(s, p.collapsable, !gu::collapsed(p.collapsable));
            detail = gu::collapsed(p.collapsable) ? "collapsed" : "expanded";
            set_status(s, "The CollapsableFrame: " + detail);
            break;
        case kTextBox:
            what = "text box";
            detail = gu::text(p.text_box);
            gu::set_text(s, p.echo, L"The TextBox: \"" + utf16(detail) + L"\"");
            break;
        case kComboBox:
            what = "combo box";
            detail = item_name(gu::selected_item(p.combo_box));
            set_status(s, "The ComboBox: " + detail);
            break;
        case kFourComboBox:
            what = "four combo box";
            detail = item_name(gu::selected_item(p.four_combo_box));
            set_status(s, "The FourComboBox: " + detail);
            break;
        case kSlider:
            what = "slider";
            detail = std::to_string(gu::slider_value(p.slider));
            show_slider(p);
            gu::set_text(s, p.slider_value, L"The slider: " + utf16(detail));
            break;
        default:
            what = "unknown id " + std::to_string(id);
            break;
    }
    auto e = events().event("native_ui");
    e.add("what", "event").add("of", what).hex("arg", arg);
    if (!detail.empty()) {
        e.add("detail", detail);
    }
    events().write(std::move(e));
}

void take_down(const gu::ControlSites& s, uintptr_t ui_root) {
    if (g_panel) {
        sweep(s, ui_root);
        g_panel.reset();
        say("taken down");
    }
}

}  // namespace poe2::ui::native
