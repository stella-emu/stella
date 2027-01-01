//============================================================================
//
//   SSSS    tt          lll  lll
//  SS  SS   tt           ll   ll
//  SS     tttttt  eeee   ll   ll   aaaa
//   SSSS    tt   ee  ee  ll   ll      aa
//      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
//  SS  SS   tt   ee      ll   ll  aa  aa
//   SSSS     ttt  eeeee llll llll  aaaaa
//
// Copyright (c) 1995-2026 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#include "OSystem.hxx"
#include "Settings.hxx"
#include "Font.hxx"
#include "Widget.hxx"
#include "PopUpWidget.hxx"
#include "ColorWidget.hxx"
#include "Layout.hxx"
#include "RomListWidget.hxx"
#include "DisasmColorsDialog.hxx"

using SegColor = CartDebug::DisasmSegColor;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
DisasmColorsDialog::DisasmColorsDialog(GuiObject* boss, const GUI::Font& font)
  : Dialog(boss->instance(), boss->parent(), font, "Disassembly colors"),
    CommandSender(boss)
{
  // In DisasmSegColor order, starting at UserLabel
  static constexpr std::array<string_view, NUM_ROLES> ROLES = {
    "User label", "Auto label", "Address",
    "Branch", "Jump", "Load/store", "Other", "Undocumented",
    "TIA register", "RIOT register", "User label", "Auto label",
    "Immediate", "Zero page", "ROM address",
    "Player graphics", "Playfield", "Colors", "Audio", "Other", "Unused"
  };
  // In DisasmPaletteArray order
  static constexpr std::array<string_view, kNumColors - kUINColors> COLORS = {
    "Black", "Red", "Orange", "Yellow", "Lime", "Green", "Teal", "Cyan",
    "Blue", "Indigo", "Violet", "Magenta", "Pink", "Brown", "Gray", "White"
  };

  WidgetArray wid;
  VariantList items;

  // NOLINTBEGIN(cppcoreguidelines-prefer-member-initializer)
  // The entry past the built-in themes stands for any other set of colours
  myThemeLbl = new LabelWidget(this, font, "Theme");
  for(int i = 0; i < NUM_THEMES; ++i)
    VarList::push_back(items, CartDebug::ourDisasmThemes[i].name, i);
  VarList::push_back(items, "Custom", NUM_THEMES);
  myTheme = new PopUpWidget(this, font, items, Cmd::ThemeChanged);
  wid.push_back(myTheme);

  myLabelsLbl    = new LabelWidget(this, font, "Labels");
  myMnemonicsLbl = new LabelWidget(this, font, "Mnemonics");
  myOperandsLbl  = new LabelWidget(this, font, "Operands");
  myDataLbl      = new LabelWidget(this, font, "Data");

  items.clear();
  VarList::push_back(items, "Text", I32(CartDebug::DISASM_COLOR_TEXT));
  for(int i = 0; std::cmp_less(i, COLORS.size()); ++i)
    VarList::push_back(items, COLORS[i], i);

  for(int role = 1; role <= NUM_ROLES; ++role)
  {
    myRoleLbl[role] = new LabelWidget(this, font, ROLES[role - 1]);
    myRole[role] = new PopUpWidget(this, font, items, Cmd::RoleChanged);
    myRole[role]->setID(role);
    wid.push_back(myRole[role]);
    mySwatch[role] = new ColorWidget(this, font);
  }
  // NOLINTEND(cppcoreguidelines-prefer-member-initializer)

  addDefaultsOKCancelBGroup(wid, font);
  addToFocusList(wid);

  setHelpAnchor("DisassemblyColors");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<GUI::Layout> DisasmColorsDialog::groupLayout(LabelWidget* heading,
                                                        int first, int last)
{
  using GUI::BoxLayout;
  using GUI::anchoredItem;
  using GUI::labeledRow;
  using Dir = BoxLayout::Dir;

  auto group = std::make_unique<BoxLayout>(Dir::Vertical, Dialog::vGap());
  group->addAuto(anchoredItem(heading));
  for(int role = first; role <= last; ++role)
  {
    auto row = std::make_unique<BoxLayout>(Dir::Horizontal, Dialog::fontWidth());
    row->addAuto(labeledRow(myRoleLbl[role], myRole[role], 0, indent()));
    row->addAuto(anchoredItem(mySwatch[role]));
    group->addAuto(std::move(row));
  }
  return group;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::layout()
{
  using GUI::BoxLayout;
  using GUI::labeledRow;
  using Dir = BoxLayout::Dir;

  static constexpr int
    LABELS    = std::to_underlying(SegColor::UserLabel),
    MNEMONICS = std::to_underlying(SegColor::Branch),
    OPERANDS  = std::to_underlying(SegColor::TIAEquate),
    DATA      = std::to_underlying(SegColor::PlayerGfx);

  const int buttonHeight = Dialog::buttonHeight(),
            VBORDER      = Dialog::vBorder(),
            HBORDER      = Dialog::hBorder(),
            VGAP         = Dialog::vGap();

  // All role labels share one width, so both columns look the same
  std::array<GUI::LabeledControl, NUM_ROLES> labels;
  for(int role = 1; role <= NUM_ROLES; ++role)
    labels[role - 1] = {myRoleLbl[role], indent()};
  GUI::alignLabels(labels);
  GUI::alignLabels({{myThemeLbl}});

  // Pair the groups so that both columns are about the same height
  auto left = std::make_unique<BoxLayout>(Dir::Vertical, VGAP * 3);
  left->addAuto(groupLayout(myLabelsLbl, LABELS, MNEMONICS - 1));
  left->addAuto(groupLayout(myOperandsLbl, OPERANDS, DATA - 1));

  auto right = std::make_unique<BoxLayout>(Dir::Vertical, VGAP * 3);
  right->addAuto(groupLayout(myMnemonicsLbl, MNEMONICS, OPERANDS - 1));
  right->addAuto(groupLayout(myDataLbl, DATA, NUM_ROLES));

  auto columns = std::make_unique<BoxLayout>(Dir::Horizontal, Dialog::fontWidth() * 3);
  columns->addAuto(std::move(left));
  columns->addAuto(std::move(right));

  auto root = std::make_unique<BoxLayout>(Dir::Vertical, VGAP * 3, HBORDER, VBORDER);
  root->addAuto(labeledRow(myThemeLbl, myTheme));
  root->addAuto(std::move(columns));

  // As large as the content, and at least wide enough for the button row
  const Common::Size natural = root->naturalSize();

  _w = std::max(I32(natural.w), Dialog::buttonGroupWidth());
  _h = _th + I32(natural.h) + buttonHeight + VBORDER;

  root->doLayout(0, _th, _w, _h - _th);

  layoutButtonGroup();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartDebug::DisasmColorMap DisasmColorsDialog::colorMap(const Settings& settings)
{
  // The Default role is not configurable, and always uses the UI text colour
  CartDebug::DisasmColorMap map = CartDebug::ourDisasmThemes[0].map;
  map[0] = CartDebug::DISASM_COLOR_TEXT;

  std::istringstream ss(settings.getString("dis.color"));
  string token;
  for(int role = 1; role <= NUM_ROLES && std::getline(ss, token, ','); ++role)
  {
    const int idx = BSPF::stoi(token, -1);
    if(std::cmp_equal(idx, CartDebug::DISASM_COLOR_TEXT) ||
       (idx >= 0 && std::cmp_less(idx, kNumColors - kUINColors)))
      map[role] = U8(idx);
  }
  return map;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::showColorMap(const CartDebug::DisasmColorMap& map)
{
  myColorMap = map;
  for(int role = 1; role <= NUM_ROLES; ++role)
  {
    myRole[role]->setSelected(I32(myColorMap[role]));
    updateSwatch(role);
  }
  updateTheme();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::updateSwatch(int role)
{
  const uInt8 idx = myColorMap[role];
  mySwatch[role]->setColor(idx == CartDebug::DISASM_COLOR_TEXT
                           ? kTextColor : kDisasmBlack + idx);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::updateTheme()
{
  // Entry 0 is unused, and not part of the comparison
  const auto isSelected = [this](const auto& theme) {
    return std::ranges::equal(theme.map | std::views::drop(1),
                              myColorMap | std::views::drop(1));
  };
  const auto& themes = CartDebug::ourDisasmThemes;
  myTheme->setSelectedIndex(
    I32(std::distance(themes.begin(), std::ranges::find_if(themes, isSelected))));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::loadConfig()
{
  showColorMap(colorMap(instance().settings()));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::saveConfig()
{
  // The Default theme is stored as an empty string
  string result;
  if(myTheme->getSelected() != 0)
    for(int role = 1; role <= NUM_ROLES; ++role)
      result += std::format("{}{}", role > 1 ? "," : "", myColorMap[role]);

  instance().settings().setValue("dis.color", result);
  sendCommand(RomListWidget::Cmd::DisasmColorsChanged, 0, 0);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::setDefaults()
{
  showColorMap(CartDebug::ourDisasmThemes[0].map);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void DisasmColorsDialog::handleCommand(CommandSender* sender, GuiCmd::Code cmd,
                                       int data, int id)
{
  switch(cmd)
  {
    case GuiObject::Cmd::OK:
      saveConfig();
      close();
      break;

    case GuiObject::Cmd::Defaults:
      setDefaults();
      break;

    case Cmd::ThemeChanged:
      // 'Custom' has no colours of its own, so keep the current ones
      if(data < NUM_THEMES)
        showColorMap(CartDebug::ourDisasmThemes[data].map);
      else
        updateTheme();
      break;

    case Cmd::RoleChanged:
      // 'id' is the role
      myColorMap[id] = U8(myRole[id]->getSelectedTag().toInt());
      updateSwatch(id);
      updateTheme();
      break;

    default:
      Dialog::handleCommand(sender, cmd, data, id);
      break;
  }
}
