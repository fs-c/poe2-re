# The user interface (UI::Controls)

Names are the database's (re/symbols.json), types and fields re/types.h's;
neither the addresses nor the offsets are repeated here. "confirmed" =
unambiguous from the code; "guess" = inferred; **confirmed live [build]** =
read in the running game.

## Map

The UI root is `InGameState.ui_root` (`States::InGameState::get_ui`, valid
while `InGameState.ui_root_valid`); how to reach the InGameState is in
[README.md "How to reach things"](README.md#how-to-reach-things).

```
InGameState.ui_root -> UiRoot: UI::Controls::InGame::UserInterface_MouseAndKeyboard (PC)
                        (gamepad: UserInterface_Gamepad; both derive ClientCommonUserInterface)
  a Control: its children (UiControl.children_*) hold every HUD part and panel
  UiRoot.open_panels[2]   the open side panels, left / right
  UiRoot.inventory, .stash, .passive_tree, .character, .world_screen, .npc_buy_window, ...
                          the panels (122 members, 113 held a control live)
  UiRoot.hud              the HUD container; UiRoot.floating_pause_screen below it
  UiRoot.maps             the large map and the corner minimap (rendering.md)
TheGame.slots[3] -> EscapeState.pause_screen_part -> the PauseScreen (Esc menu that pauses)
```

## Control (base class)

Every control is a `UI::Controls::Control` (`UiControl`): its ctor
`UI::Controls::Control::Control(this, ControlManager&)` runs first in every
control's ctor chain, usually through the common widget base
`ui_construct_widget_base` (`UiWidget`, no RTTI name), from which most
widgets derive. The known vtable slots are in the comment of
`UI::Controls::Control::vftable`; the flag bits in `UiControl.flags`'.

- **Children**: `UiControl.children_*`; the name is `UiControl.name` (as in
  the .ui file). `UI::Controls::Control::find_child_by_path` takes a dotted
  path ("a.b.c") from the "children holder" (`&UiControl.self`); the
  PauseScreen looks up "escape_menu_inner" with it.
  `UI::Controls::Control::insert_child` appends.
- **Size** is virtual (Control vslots 18/19 width/height, 20 the pair); the
  widget base keeps it in `UiWidget.width/height`.
- **Visible**: flag 0x800, set by `UI::Controls::Control::show` (and
  `UI::Controls::Control::set_visible`); tested by
  `UserTogglePanel` and hundreds of `OnUpdate`s. A control is on screen only
  if every parent is visible too (guess: PoE 1's walk; not seen as a
  function).

## UI units to pixels

1. `maybe_UI::Controls::ControlManager::update_viewport` letterboxes the window
   to a maximum aspect ratio into `g_ui_viewport_rect`, then for each of 3
   presets computes `sx = viewport_w / BaseResolution.w`, `sy = viewport_h /
   BaseResolution.h` (`ui_get_base_resolution` reads the config key) into
   `g_ui_scale_xy` (sx, sy), `g_ui_scale_yy` (sy, sy), `g_ui_scale_xx` (sx, sx).
2. `UI::Controls::ControlManager::get_scale_for_mode` picks one by the
   control's `UiControl.scale_mode` (1 xx, 2 yy, 3 xy, else (1, 1)); the
   preset comes from `maybe_g_ui_platform` (guess: the platform).
3. `UI::Controls::Control::get_absolute_position` sums the positions
   (`UiControl.pos_*`) up the parents in UI units, rescaling where a parent's
   mode or scale differs; `UI::Controls::Control::ui_rect_to_screen` scales a
   rect to pixels. `UI::Controls::Control::contains_screen_point` (the mouse
   test) is both together; `UI::Controls::Control::screen_to_local` the inverse.

So a control is at `abs * scale(mode)` pixels, plus perhaps
`g_ui_viewport_rect.left/top`: the code above does not add the viewport
origin, which is 0 unless letterboxed (open). PoE 1 used one 2560x1600
reference space; PoE 2 has one per preset and a mode per control.

## Factory: .ui type names to classes (mechanical naming)

- `UI::Controls::Detail::register_all_control_types` registers every control
  a .ui file can name: for each it builds the name ("ExperienceBar", "Label",
  "MapView", ...) and calls `Register<T>(name)` (sometimes inlined), which
  puts a `std::function` creator into `g_ui_control_type_registry`
  (`UI::Controls::Detail::get_control_type_registry`), a
  `std::map<wstring, function>`; the creator's signature (RTTI) is
  `ControlUniquePtr<Control> (*)(ControlFactory&, ControlManager&, ...)`.
- Each creator is a lambda with RTTI
  `.?AV<lambda_1>@...Register@V<Class>@<Ns>@Controls@UI@@@Detail@Controls@UI@@...`
  (57 of them). Mechanically: the lambda's type descriptor -> its only code
  xref is `_Func_impl::_Target_type` -> the `.rdata` slot holding that is in
  the Func_impl vtable, whose `_Do_call` slot is the creator (named
  `UI::Controls::Detail::create_<Class>`): `alloc(N)`, `ctor(obj,
  ControlManager&)`, `UiControl.alloc_size = N`. The ctor's last vtable store
  to `this` is the class vtable; accepted when that vtable's clone (slot 12)
  stores the same N. The registered name is the wstring loaded before the
  Register call in `register_all_control_types`.
- Second source: 34 strings `UI::Controls::...::<Class>` are referenced only
  by that class's unimplemented copy constructor (the clone target): it
  stores the class vtable, then throws `UnimplementedCloneException(name)`.
  String xref -> function -> last vtable stored to `this` = `<Class>::vftable`.
  Both sources agree where they overlap (MagmaManaOrb, MOTDDisplay,
  MinionDisplay, BuffDisplay, FlaskBar, TrinitySupportHudDisplay, SkillsList,
  Orb, ExperienceBar).
- Named this way: the 57 `create_*`, ctors and vtables of Label, ComboBox,
  Button, GreenButton, BasicButton, IconLabelButton, ImageButton, CheckBox,
  TextBox, Picture, Popup, ControlListBox, MapView, PoiseBar, SkillIcon,
  WaitingForOtherPlayersDisplay, Login* (pre-game), and 25 vtables from the
  clone strings (among them `UI::Controls::InGame::Panel::vftable`, likely
  the side panels' base). Not resolved: types whose ctor is shared or
  inlined (ContextMenu vs MicrotransactionContextMenu, CreditsPicture vs
  SkillBinder_Console) and creators that go through another helper
  (ScrollableFrame, Frame, Table, layouts...).
- Most game panels are **not** factory types: they are built in C++ (`new
  X(ControlManager&, ...)`) and filled from a .ui by
  `UI::Controls::Control::load_ui_file`. Their classes are named only by the
  RTTI of lambdas inside their methods
  (`.?AV<lambda_N>@...<Method>@<Class>@InGame@Controls@UI@@`): lambda type
  descriptor -> `_Target_type` -> Func_impl vtable -> its code xref is the
  method. ~1000 such strings: a good subagent sweep (methods only; vtables
  through the ctors, `??0<Class>`).

## The in-game UI root and panels

- The root `UserInterface_MouseAndKeyboard` opens and closes panels with
  `ShowPanel`, `HidePanel`, `UserTogglePanel` (hides a visible panel, else
  shows it) and `HideWindows`; its `OnUpdate` is its vslot 44.
  `HidePanel` acts only on the two controls in `UiRoot.open_panels`, the
  open side panels (left / right as PoE 1's inventory / stash pairing).
  `maybe_..::on_menu_button_clicked` maps the HUD buttons
  (`UiRoot.menu_buttons`) to panels.
  **confirmed live [0x6b1c55aa]**: the inventory is `UiRoot.inventory` and
  opens right; the stash (`maybe_UI::Controls::InGame::StashPanel`) and the
  character panel (`maybe_UI::Controls::InGame::CharacterPanel`) open left;
  the passive tree (`maybe_UI::Controls::InGame::PassiveSkillTreePanel`), the
  map menu (WorldScreen) and the vendor's NPCBuyWindow are in neither slot.
  `tools/deploy.sh capture` logs the slots and which panel members are
  visible (`ui.open_panels`, `ui.visible_panels`).
- **Escape menu**: two controls, neither on the state stack. The one that
  pauses belongs to `States::EscapeState` (TheGame's slot 3; with the menu
  open the stack held only the InGameState, **confirmed live [0x6b1c55aa]**):
  `States::EscapeState::Activated` builds a
  `UI::Controls::InGame::PauseScreen` and keeps it in
  `EscapeState.pause_screen_part`, null while closed (live). The map hides
  while that PauseScreen is visible. The one that does not pause (in town) is
  the `UI::Controls::InGame::FloatingPauseScreen` in
  `UiRoot.floating_pause_screen` (**confirmed live [0x6b1d2c23]**: opening
  Esc in town shows it; its visible flag follows the menu); the root's ctor
  makes it (`maybe_..::create_floating_pause_screen`) under the HUD container.
  Opening it (confirmed: decompiled [0x6b1e2cdf]): Esc goes to the UI root
  (`maybe_UserInterface_MouseAndKeyboard::handle_escape`), which closes the
  topmost open panel, or with none open calls
  `States::InGameState::open_escape_menu`. That one does nothing unless the
  InGameState is the top state (`TheGame::is_top`); it shows the floating
  menu where the root has one
  (`maybe_UserInterface_MouseAndKeyboard::show_floating_pause_screen`) and
  otherwise pushes the EscapeState over the InGameState
  (`TheGame::push_overlay_state`), whose `Activated` plays the "game paused"
  sound and builds the PauseScreen. The overlay's pause calls
  `open_escape_menu` on the window thread (`src/game/guard.cpp`); whether
  that pauses the world (`ClientGameWorld.paused`) as Esc does is to be
  confirmed live.
- **Chat**: `UI::Controls::InGame::ChatBox`, made and appended to a
  control's children by `ui_create_chat_box`; ChatBoxMessageList,
  ChatInputBox and ChatBox_Console exist too (RTTI).
- **Maps**: `MapView` (factory type "MapView"); the large map and the corner
  minimap hang off `UiRoot.maps` (rendering.md, world.md "Minimap").
- **Item tooltip**: `UI::Controls::ItemControls::ItemPopup` (its unimplemented
  copy ctor names it); its vtable is not resolved. The hovered item: not found.

## Side panels

The side panels (the character panel, the stash, Options, ...) derive from
`UI::Controls::InGame::Panel`; its ctor (`UI::Controls::InGame::Panel::Panel`)
builds the frame they share: docked left or right, scale mode 2, the base
resolution's full height and 986 wide (unless the subclass passes a width);
a `Border2*` border, the `PanelFiller` background, the `PanelTitleBar` image
drawn inside the border at the top, `label_title` (the theme's
`Fonts[ "Panel" ].Title`, black), `client_area`, and `close_button` (the
`ButtonClose*` art, sized to its image, at the theme's `CloseButtonOffset`
from the top right). `maybe_UI::Controls::InGame::OptionsPanel::OptionsPanel`
adds the Options art (`OptionsMenu/*`, `Common/PanelBottom`).
**Read live [0x6b1e2cdf]** on the character panel: 986 x 1600;
`label_title` at 0, 86, 986 x 42; `close_button` at 911, 80, 41 x 41;
`client_area` at 8, 102, 970 x 1144; its title bar image 970 x 124 and a
bottom image 970 x 316. A .ui file cannot make an InGame::Panel (not a
registered type): the overlay's panel copies this frame (below, "Our own
controls").

## The .ui language

`UI::Controls::Control::load_ui_file(control, path)` reads a `Metadata/UI/*.ui`
file (through `file_open_read_all`, data.md "File system") and makes its
top-level blocks the control's children. The parser
(`maybe_UI::ui_scanner_init`, `ui_parser_property_assignment`) collects every
error as "path(line, col): error: ..." (also into the game's log) and, when
there was one, removes **all** of the control's children and throws a
`RuntimeError` with them joined; load only into a control of one's own.
What the game's files show (dumped live [0x6b1e2cdf]):

```
<DEFINITIONS>
const $x = 47;                         // constants, arithmetic: $x * 2 + 1
template Button                        // a template: "begin Button based on T_BUTTON"
	id = T_BUTTON;
	height = Sizes[ "Button" ].Size.Height;
end

begin Frame                            // a control of a registered type
	id = my_frame;                     // UiControl.name (find_child_by_path); not a keyword ("text" is one)
	location = 200, 140;  size = 820, 400;   width = 90%;   auto_size = false, true;
	float = center;  vertical_float = middle;  margin = 0, 4, 0, 4;  padding = 40, 30, 40, 30;
	background = "Art/2DArt/UIImages/Common/Background1", tile;   background_colour = argb( 255, 0, 0, 0 );
	border = normal, <8 Art/... paths>;  border_position = inside;
	visible = false;  propagate_properties = false;
	begin Label
		text = { LocKey };   text = "a string";   font = Fonts.NormalSC;   foreground_colour = Colours.LabelTextColour;
		tip_text = "a tooltip";            // a Popup made and attached (ui_parser_tip_text_assignment)
	end
end
```

Fonts and colours are the theme's (`Fonts.Normal`, `Fonts[ "TextBox" ].Normal`,
`Colours.TitleTextColour`, ...). The registered types are
`register_all_control_types`' (57: Frame, Label, Button, GreenButton,
IconLabelButton, ImageButton, CheckBox, TextBox, ComboBox, FourComboBox,
ProgressBar, Picture, Popup, StackLayout, FlowLayout, TabContainer,
ScrollableFrame, CollapsableFrame, Table, ContextMenu, ... and the HUD's
own). No slider is registered. Classes with no keywords of their own
(TabContainer, ScrollableFrame, CollapsableFrame, ProgressBar) take only the
common ones; a TabContainer's tabs and a slider are made in code.

## Events

A control's event is a 1-byte member; its address keys the signal
(`EventSignal`) in a global map, one per signature, each with its getter
(`maybe_event_get_signal_a`: BasicButton's click, CheckBox's change, the
combo boxes' pick, the slider's change, CollapsableFrame's collapse and
expand; `maybe_event_get_signal_b`: Label's and TextBox's text change;
`maybe_event_get_signal_textbox`: the TextBox's own; others for the
TabContainer's). Firing calls every entry's `EventEntryVtbl.invoke`; a
control's destruction takes its signals out. The game's connect helpers (and
the overlay, `game::ui::connect`) append an entry after the last one,
growing the buffer with `maybe_event_signal_grow` when the entry and the
terminator do not fit.

Per control (each named in the database, its comment saying how; what the
overlay uses is in `include/game/offsets.hpp`):

- **Label**: its text interface (`Label::get_text_iface`): `Label::get_text`
  (a view of the control's own string), `Label::set_text` (takes a
  `std::wstring&&` and frees it: the string must be the game's,
  `wstring_assign`), `Label::set_text_colour`. `Label::on_text_changed` fires
  the change only when the text changed.
- **TextBox** (a Label): typing fires the Label's change
  (`TextBox::on_char` -> `TextBox::insert_char`); no submit event: Enter goes
  on to the Control's key-down event. Its text-input interface
  (`TextBox::get_text_input_iface`): `TextBox::set_mode` (password, digits,
  ...), `TextBox::set_empty_text`. Focus: `ControlManager::set_focus`; the
  Control's focus events are fired by `Control::on_focus_gained` /
  `Control::on_focus_lost`.
- **Button** / **CheckBox** (a Button): the click event of BasicButton; the
  CheckBox's change, its checked byte and `set_checked` (a vslot; it may
  notify).
- **ComboBox**, **FourComboBox**: the item interface (`get_item_interface` of
  each): `add_item` (text and an empty `std::any` moved from; the first item
  added is selected), `clear_items`, `get_selected`; `set_selected` does not
  fire the pick event (`fire_selection_changed` does).
- **Slider** (two classes, no names of the game's): `ui_create_child_slider`
  (the Common art), `ui_create_child_options_slider`; the slider interface
  (`ui_slider_iface_set_value`, `ui_slider_iface_set_range`, ...); a change
  fires on every step of a drag.
- **ProgressBar**: a fraction and a colour (no setter in the game: written,
  then `ProgressBar::update_fill`).
- **TabContainer**: `TabContainer::add_tab_simple` (a title), then
  `TabContainer::get_page` gives the page to fill; `get_selected_tab`,
  `set_selected_tab`; its selection event is of another signature (the old
  and new index).
- **ScrollableFrame**: scrolls its direct children by itself (bars shown when
  they overflow). **CollapsableFrame**: `CollapsableFrame::set_collapsed`
  (its height kept, hidden).
- **ColourPicker** (code only): `ColourPicker::ColourPicker`,
  `ColourPicker::SetColour`; its change is an inline signal of its own.

## Our own controls

The overlay's panel (`ui/native_panel.cpp`, `game/ui_controls.cpp`) is made
of these controls, laid out as a side panel docked left (above, "Side
panels"; `aspect_mode = scaley` gives scale mode 2; a Picture keeps a 1 x 1
size whatever its `size`, so the art is Frames' backgrounds; the close
button's size is copied from the character panel's). It is put among
the UI root's children just after the character panel: the children draw
in their order, and the HUD comes later (live [0x6b1e2cdf]: of 137
children, the character panel at 35, the HUD at 103), so the HUD's orbs
are drawn over it as over the game's side panels. Esc closes it: the UI
root's key handler (`maybe_UserInterface_MouseAndKeyboard::handle_escape`,
connected by the root's ctor to its ControlManager's key event) is hooked;
with the panel open, Esc closes it and is marked handled, so the game
neither closes a window of its own nor opens the Esc menu. (The game's
`open_panels` cannot hold it: closing one there calls a vslot only an
InGame::Panel has.) **Confirmed live [0x6b1e2cdf]**:

- Its .ui file is served by the overlay: its hook on `file_open_read_all`
  fills the stream buffer itself for paths under `Metadata/UI/poe2-re/`
  (a `file_streambuf_ctor` buffer, as `file_open_read_all` leaves it).
- In the in-game UI root's `OnUpdate` (`UiRoot`'s vslot 44, every frame on
  the main thread): a "Frame" made by `UI::Controls::create_control_by_type_name`
  gets the file (`load_ui_file`); its top-level blocks are moved
  (`UI::Controls::Control::remove_child_at`, `UI::Controls::Control::insert_child`)
  into the UI root (the panel) and into the HUD's menu (`UiRoot.hud`'s
  "HUDLeft.menu", HUD.ui: an IconLabelButton as the game's own menu
  buttons); the holder is destroyed (`UI::Controls::destroy_control`).
- Three tabs (`add_tab_simple`, `get_page`) take the contents of a third
  block; the combo boxes their items; a slider is made in its slot; the
  ProgressBar follows it. A parse error comes back as the message the game
  threw.
- Text set from the update (`Label::set_text`) shows; `UI::Controls::Control::set_visible`
  opens and closes the panel; taking it down (before the DLL goes) is
  `remove_child_at` and `destroy_control`, in the update.
- Its entries in the signals are not the DLL's code: a page of their own,
  never freed, that calls the overlay while it is loaded and nothing after
  (an entry the game keeps then does no harm).

To confirm live: the events (the clicks, the CheckBox, the TextBox's typing,
the combo boxes' picks, the slider's drag), whether the open dropdowns draw
outside the panel, and whether the game's hotkeys stop while the TextBox has
the focus.

## What covers the view

What covers the game's view (the overlay's first map, drawn with ImGui, hid
under it; that map is gone):

- another state over the InGameState (a loading screen), or an Esc menu (the
  PauseScreen or the FloatingPauseScreen, above);
- a window in the middle, or windows on both sides. A window is a visible
  child of the UI root with flag 0x40000 (**confirmed live [0x6b1d2c23]**:
  the inventory, stash, skill panel, NPCBuyWindow, the NPC dialogue
  (`maybe_UI::Controls::InGame::NPCDialogueWindow::vftable`), the quest reward
  window, WorldScreen, the passive tree; not the HUD's containers, not item
  tooltips), except `UiRoot.world_overlay` ("world_overlay", the world's own
  full-view control, always visible). Its side is where its middle is: left
  of 40% of the view's width, right of 60%, else the middle;
- its width as a fraction of the view: position `UiControl.pos_x` and size
  `UiWidget.width` times `UiControl.scale`, over the view's width in the
  control's units: the root's width (2560, BaseResolution) for modes 1 and
  3, the root's height times the aspect for mode 2 (most panels: their units
  are the height's).

The game's own rule for its large map:
`maybe_..::UserInterface_MouseAndKeyboard::update_large_map_hidden` sets flag
0x1000 on it while `maybe_..::full_view_panel_open` (a fixed list of
full-view panels, among them the passive tree and WorldScreen) or two other
controls say so. Side panels in `UiRoot.open_panels` shrink the maps'
container to the free area between them
(`maybe_ui_layout_between_side_panels`); the NPCBuyWindow is in neither slot.

## Open questions / to confirm live

1. The remaining panel members: name them by which becomes visible
   (`ui.visible_panels` in `tools/deploy.sh capture`).
2. Screen mapping: compare `abs * scale(mode)` (+ viewport left/top?) with a
   known control on screen (e.g. the flask bar) at two resolutions; read
   `g_ui_viewport_rect`, `g_ui_scale_*`, `maybe_g_ui_platform`.
3. Which flag means "takes mouse input" (PoE 1: 0x80000).
4. Hovered item / tooltip: find the ItemPopup's owner (a UI root member) and
   its item pointer. The map device: unidentified.
