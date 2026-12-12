# The user interface (UI::Controls)

Build 6b1badc3. All addresses are RVAs (image base 0x140000000). "confirmed" =
unambiguous from the code or a string/RTTI name; "guess" = inferred. Nothing
here was read live yet.

## Map

```
InGameState (vtable 0x3662840, the state agent's)
  vslot 17 States::InGameState::get_ui (0x11d7fc0): +0x318 byte ? *(+0x308) : null
    -> UI::Controls::InGame::UserInterface_MouseAndKeyboard  (PC; vtable 0x36601a8, 631 slots)
       (Gamepad: UserInterface_Gamepad; both derive ClientCommonUserInterface)
       is a Control: children at +0x10..+0x18, every HUD part and panel below it
       +0x710 / +0x718  the two open-panel slots (left / right side panel;
                        confirmed live [0x6b1c55aa]: the inventory opens in +0x718)
       +0x4A0..         HUD menu buttons; +0x748.. +0xB18 panel pointers
                        (confirmed live [0x6b1c55aa]: +0x748 the inventory panel,
                        +0x750 the stash panel, +0x770 the passive tree,
                        +0x780 the character panel, +0x7C8 WorldScreen (the map
                        menu), +0x8C8 NPCBuyWindow; 113 of
                        the 122 slots hold a control)
Escape menu: **not** on the state stack with the menu open (confirmed live
  [0x6b1c55aa]: the stack held only the InGameState). `States::EscapeState`
  (TheGame slot 3) builds its PauseScreen in `Activated` (vslot 9, 0x104dbf0)
  and keeps `PauseScreen+0x2C8` at `+0xF40`, null while closed (live); the
  map hides while that PauseScreen is visible. Its UI is
  UI::Controls::InGame::PauseScreen (ctor 0x30ebc0), loaded from
  Metadata/UI/InGameState/EscapeMenu.ui (HotCoolEscapeMenu.ui when the bool is set).
  The Esc menu that does not pause (in town) is another control: the
  FloatingPauseScreen at UI root +0xB58 ("What covers the view").
```

## Control (base class)

`UI::Controls::Control::Control` (0x2be9e10) takes `(this, ControlManager&)`
and sets the vtable `UI::Controls::Control::vftable` (0x3b4d848).
`sizeof(Control) = 0x228` (its Clone allocates 0x228). Every control's ctor
starts by calling it, often through an intermediate base of size 0x2c8
(ctor 0x2c1a820, vtable 0x3444450, secondary vtables at +0x228/+0x230/+0x238,
holds the size at +0x270), from which most widgets derive.

| Off | Type | Meaning | How |
|---|---|---|---|
| 0x00 | void** | vtable | confirmed |
| 0x08 | Control* | points to itself; `this+8` is the "children holder" passed to find_child_by_path / insert_child | confirmed (ctor, callers) |
| 0x10/0x18/0x20 | Control** | children: begin/end/cap of a small-vector with 4 inline slots at +0x28 | confirmed (ctor; find_child_by_path, OnUpdate loops iterate +0x10..+0x18) |
| 0x48/0x50/0x58 | | second small-vector (inline at +0x60), unknown | confirmed shape |
| 0x88 | u64 | allocation size (Clone / factory store sizeof here) | confirmed |
| 0x90 | ControlManager* | | confirmed (ctor arg; get_scale_for_mode called on it) |
| 0x98 | std::wstring | name (as in the .ui file; find_child_by_path compares it) | confirmed |
| 0xB8 | Control* | parent | confirmed (get_absolute_position, show) |
| 0xC0 | std::wstring | unknown text | ctor |
| 0xF8 | float | effective/text scale (recomputed by set_scale) | guess |
| 0x100/0x104 | float x,y | position relative to parent, UI units | confirmed (get_absolute_position; vslot 24 adds a delta) |
| 0x108/0x10C | float | offset added to children having flag 0x400 (content/scroll offset) | confirmed code, meaning guess |
| 0x118 | float | scale | maybe (set_scale writes it; abs-pos compares it with the parent's) |
| 0x120/0x128 | | vector of 0x20-byte entries, non-empty => vslot 25 true | |
| 0x168 | u32 | flags (init 0x542EF3) | confirmed |
| 0x172 | u8 | scale mode (0 none, 1 sx,sx 2 sy,sy 3 sx,sy) | confirmed (get_scale_for_mode) |
| 0x175 | u8 | bit0 vslot 27, bit4 vslot 28 | |
| 0x176 | u8 | alpha 0..255 (vslot 16 clamps float*255) | confirmed |

Width/height are virtual (Control vslots 18/19 return floats, vslot 20 returns
the Vec2); for the common 0x2c8 base they read `+0x270/+0x274` (float, UI
units). Max size at `+0x280/+0x284` (init FLT_MAX).

Flags at +0x168 (same bit values as PoE 1's +0x1E8):
- `0x800` visible: `Control::show` (0x2126e0) sets it; hundreds of `OnUpdate`s and
  `UserTogglePanel` test it. confirmed. A control is on screen only if it and
  every parent have it (not seen as a function yet; PoE 1 did the same walk).
- `0x40000`: tested by the `Control::ControlUnderRect` hit-test lambda (vtable
  0x3b4dbe8); PoE 1's "panel" bit. guess: hit-testable/panel.
- `0x400`: child is offset by parent +0x108. `0x1000` vslot 14. `0x10000` vslot 41
  setter. `0x2` vslot 55 setter. `0x100` vslot 48. `0x200000` used by 0x2c1fe80.

Control vtable slots known: 11 scalar dtor, 12 Clone, 14 flag 0x1000, 15
set_scale, 16 set alpha, 18/19 width/height, 20 GetSize, 24 MoveBy (pos += d,
then vslot 102 position-changed), 25, 27/28, 41, 50 IsMouseOver (local pos vs
width/height), 52 contains_screen_point, 55, 63 on-shown, 102 position-changed.

## UI units to pixels

- `maybe_UI::Controls::ControlManager::update_viewport` (0x2bdf900) takes the
  window size (this+0x230, vslots 4/5), letterboxes it to a max aspect ratio
  into `g_ui_viewport_rect` (0x4bbdfc0, int32 left, top, right, bottom), then
  for each of 3 presets: `sx = vp_w / BaseResolution.w`, `sy = vp_h /
  BaseResolution.h` (`ui_get_base_resolution` 0x2bdfd20 reads the config key
  "BaseResolution"). Stored as `g_ui_scale_xy` (0x4bbdfa8, Vec2f[3] = (sx,sy)),
  `g_ui_scale_yy` (0x4bbdfd0, (sy,sy)), `g_ui_scale_xx` (0x4bbe010, (sx,sx)).
- `UI::Controls::ControlManager::get_scale_for_mode` (0x2bd0170): mode
  (Control+0x172) 1 -> xx, 2 -> yy, 3 -> xy, else (1,1). Preset index is the
  byte 0x4bbd4e4 (0/1/4 -> 0, 2 -> 1, 3 -> 2; 4906 xrefs, likely the platform),
  overridden by ControlManager+0x5B0 when +0x5B1 is set.
- `Control::get_absolute_position` (0x2beb4f0): sum of +0x100 up the parent
  chain (+ parent +0x108 for flag 0x400), re-scaled when a parent's mode/scale differs.
- `Control::ui_rect_to_screen` (0x18d530): rect * scale(mode).
  `Control::contains_screen_point` (0x212d30, vslot 52): rect = [abs, abs +
  GetSize] -> to screen -> compare with an int pixel point (the mouse).
  `Control::screen_to_local` (0x212c60) is the inverse.

So a click target is `px = abs * scale(mode)` (+ `g_ui_viewport_rect.left/top`?
the code above does not add the viewport origin; it is 0 unless letterboxed;
to confirm live). PoE 1 used one 2560x1600 reference space; PoE 2 makes it per
preset ("BaseResolution") and per control (mode).

## Factory: .ui type names to classes (mechanical naming)

- `UI::Controls::Detail::register_all_control_types` (0x1f8650) is the large
  shared function: for each type it builds a name wstring ("ExperienceBar",
  "Label", "MapView", "Login_TextBox", ...) and calls `Register<T>(name)`
  (sometimes inlined), which inserts a `std::function` into the static
  `std::map<wstring, function>` `g_ui_control_type_registry` (0x4d56260, via
  `get_control_type_registry` 0x2befe70). The function signature (RTTI):
  `ControlUniquePtr<Control> (*)(ControlFactory&, ControlManager&, ...)`.
- Each creator is a lambda with RTTI
  `.?AV<lambda_1>@...Register@V<Class>@<Ns>@Controls@UI@@@Detail@Controls@UI@@...`
  (57 of them). Mechanically: lambda type descriptor (string - 0x10) -> its only
  code xref is `_Func_impl::_Target_type` -> the `.rdata` slot holding that is
  Func_impl vtable + 0x18 -> vtable slot 2 is `_Do_call` (named
  `UI::Controls::Detail::create_<Class>`): `alloc(N)`, `ctor(obj, ControlManager&)`,
  `obj+0x88 = N`. The ctor's last vtable store to `this` is the class vtable;
  accepted when the vtable's Clone (slot 12) also stores N at +0x88.
  Registration name: the wstring loaded before the Register call (or the call
  to the out-of-line Register<T>) in register_all_control_types.
- Second source: 34 strings `UI::Controls::...::<Class>` are referenced only by
  that class's copy constructor, which is unimplemented: it stores the class
  vtable, then throws `UnimplementedCloneException(name)`. Clone (slot 12) ->
  noreturn thunks -> that copy ctor. Mechanically: string xref -> function ->
  last vtable stored to `this` = `<Class>::vftable`. Both sources agree where
  they overlap (MagmaManaOrb, MOTDDisplay, MinionDisplay, BuffDisplay, FlaskBar,
  TrinitySupportHudDisplay, SkillsList, Orb, ExperienceBar).
- Named this way: 57 `create_*`, ctors and vtables of Label, ComboBox, Button,
  GreenButton, BasicButton, IconLabelButton, ImageButton, CheckBox, TextBox,
  Picture, Popup, ControlListBox, MapView, PoiseBar, SkillIcon,
  WaitingForOtherPlayersDisplay, Login* (pre-game), and 25 vtables from the
  clone strings (incl. `UI::Controls::InGame::Panel::vftable` 0x353def0, likely
  the side-panel base). Not resolved: types whose ctor is shared/inlined
  (ContextMenu vs MicrotransactionContextMenu, CreditsPicture vs
  SkillBinder_Console) and creators that call another helper (ScrollableFrame,
  Frame, Table, layouts...).
- Most game panels are NOT factory types: they are built in C++ with
  `new X(ControlManager&, ...)` and populated from a .ui by
  `Control::load_ui_file` (0x2bea810, parses with a scanner whose keywords live
  near 0x3b4eec8: "visible", "clip", "font_size", "accepts_focus", anchors
  "TopLeft".., "scalex"/"scaley"...). Their classes are named only by RTTI of
  lambdas inside their methods (`.?AV<lambda_N>@...<Method>@<Class>@InGame@Controls@UI@@`):
  lambda TD -> target_type -> Func_impl vtable -> code xref = the method.
  ~1000 such strings: a good subagent sweep (methods only, vtables via ctor
  methods `??0<Class>`).

## Children, names, paths

`UI::Controls::Control::find_child_by_path` (0x2bc6760, this = control+8):
"a.b.c" path, compares each child's +0x98 name; e.g. PauseScreen looks up
"escape_menu_inner". `maybe_..::insert_child` (0x2bc5db0, (control+8, index,
child)) appends a child.

## The in-game UI root and panels

- `States::InGameState::get_ui` (0x11d7fc0, InGameState vslot 17): UI root at
  InGameState+0x308, valid when byte +0x318 != 0. The GEAL builtin at 0x1b7f730
  throws "Unable to get InGameState"/"Unable to get UI" around it, and calls its
  vslot 403. (PoE 1: InGameState+0x10C0.)
- PC root: `UserInterface_MouseAndKeyboard` (ctor 0x118a260, vtable 0x36601a8).
  `ShowPanel` 0x119fe50, `HidePanel` 0x11a0700, `UserTogglePanel` 0x11a0ec0,
  `HideWindows` 0x11b1d80, `OnUpdate` 0x11b4310 (vslot 44).
  HidePanel only acts on the controls held in **+0x710 / +0x718** (bytes
  +0x720/+0x721 per slot): the two open side panels (left/right, like PoE 1's
  inventory/stash pairing). guess on left/right; confirmed that these two hold
  the open panels HidePanel can close.
  `maybe_..::on_menu_button_clicked` (0x119f870) maps HUD buttons (+0x4A0..
  +0x650) to panels (+0x768, +0x780, +0x788, +0x790, +0x798, +0x7A8, +0x7D0,
  +0xB18; ShowPanel elsewhere with +0x748, +0x750, +0x760, +0x7D8, +0x7E0).
  Which offset is the inventory/stash/... is not identified.
- Escape menu: the PauseScreen of `States::EscapeState` (RTTI:
  `PauseScreen(ControlManager&, EscapeState&, bool)`), PauseScreen+0x2E0 =
  "escape_menu_inner"; or the FloatingPauseScreen (UI root +0xB58), which
  does not pause. Neither is on the state stack (live).
- Chat: `UI::Controls::InGame::ChatBox::ChatBox` (0x2159a0, size 0x600),
  created by 0x11be090 and appended to a control's children. Classes
  ChatBoxMessageList, ChatInputBox, ChatBox_Console exist (RTTI).
- Map: `MapView` (factory type "MapView", ctor 0x1a18ef0, size 0x448).
- Item tooltip: `UI::Controls::ItemControls::ItemPopup` (unimplemented copy
  ctor 0x1a2dd40); its vtable was not resolved (the stub builds it through a
  helper). Hovered item: not found.

## What covers the view

What covers the view (the overlay's first map, drawn with ImGui, hid under
it; that map is gone, the game's own map is under the game's windows
anyway):

- another state over the InGameState (a loading screen), or an Esc menu:
  the PauseScreen of the EscapeState (above), or the FloatingPauseScreen,
  the Esc menu that does not pause (confirmed live [0x6b1d2c23]: opening
  Esc in town shows it; its visible flag follows the menu). The root's ctor
  makes it (`create_floating_pause_screen` 0x11c1150, ctor 0x316300, vtable
  0x3468fb8), a child of the HUD container (UI root +0x3B8, named "HUD"),
  and keeps it at UI root **+0xB58**;
- a window in the middle, or windows on both sides. A window is a visible
  child of the UI root with flag `0x40000` (live [0x6b1d2c23]: the inventory,
  stash, skill panel, NPCBuyWindow, the NPC dialogue `0x3528948`, the quest
  reward window `0x3622088`, WorldScreen, the passive tree `0x35a3e98`; not the HUD's containers, not item
  tooltips), except `+0x840` `world_overlay`, the world's own full-view
  control (always visible). Its side is where its middle is: left of 40% of
  the view's width, right of 60%, else the middle.
- Its width in view fractions: position `+0x100` and size `+0x270` (Control
  vslots 18/19 read it) times scale `+0x118`, over the view's width in the
  control's units: the root's width (2560, BaseResolution) for modes 1 and 3,
  the root's height times the aspect for mode 2 (most panels: their units
  are the height's).

The game's own rule for its large map (`full_view_panel_open` 0x11a4610):
a list of full-view panels (+0x770, +0x778, +0x7B0..+0x7C8, +0x9D8, +0x728);
while one is open, 0x11a4c10 sets flag 0x1000 on the large map (+0x808 ->
+0x368). Side panels in +0x710/+0x718 shrink +0x808 to the free area
between them (0x1058490 lays it out); the NPCBuyWindow is in neither slot.

## PoE 1 comparison

PoE 1 (poe-re offsets.hpp): children +0xC0, parent +0x1E0, flags +0x1E8 (0x800
visible, 0x40000 panel, 0x80000 input), pos +0x144, size +0x268, self +0xB8,
UI root InGameState+0x10C0. PoE 2: the control is much smaller at the base
(0x228): self +0x08, children +0x10, parent +0xB8, pos +0x100, flags +0x168
(same bit values), size via vslot 20 (+0x270 in the common base). Root through
InGameState vslot 17 / +0x308.

## Open questions / to confirm live

1. InGameState+0x308 is the UI root: read it, check vtable == 0x36601a8 (PC),
   walk children (+0x10..+0x18), print names (+0x98), flags (+0x168),
   abs position (sum of +0x100 up +0xB8) and size (vslot 20, or +0x270).
2. Open panels: watch UI+0x710/+0x718 while opening inventory, stash, character,
   passive tree; name the +0x748..+0xB18 members by which becomes visible.
   `tools/deploy.sh capture` logs both (`ui.open_panels`, `ui.visible_panels`
   by offset). Done for the inventory (+0x748, opens right), the stash
   (+0x750, opens left; class `maybe_UI::Controls::InGame::StashPanel`, one of
   two root children of that class), the passive tree (+0x770, in neither
   slot; `maybe_UI::Controls::InGame::PassiveSkillTreePanel`) and the vendor's
   NPCBuyWindow (+0x8C8, in neither slot), and the character panel (+0x780,
   opens left; `maybe_UI::Controls::InGame::CharacterPanel`).
3. Screen mapping: compare `abs * scale(mode) (+ viewport left/top)` with a
   known on-screen control (e.g. the flask bar) at two resolutions; read
   `g_ui_viewport_rect`, `g_ui_scale_*`, byte 0x4bbd4e4.
4. Which flag means "takes mouse input" (PoE 1 0x80000). 0x40000 is on the
   windows and not on the HUD (live, "What covers the view").
5. Hovered item / tooltip: find the ItemPopup owner (UI root member) and its
   item pointer; map device: unidentified.

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
