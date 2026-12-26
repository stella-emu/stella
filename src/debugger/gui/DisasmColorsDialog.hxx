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

#ifndef DISASM_COLORS_DIALOG_HXX
#define DISASM_COLORS_DIALOG_HXX

class ColorWidget;
class LabelWidget;
class PopUpWidget;
class Settings;

namespace GUI {
  class Layout;
}  // namespace GUI

#include "CartDebug.hxx"
#include "Dialog.hxx"
#include "Command.hxx"

/**
  Dialog for customising the syntax-highlighting colour map used in the
  disassembly view.  Each DisasmSegColor role can be assigned any of the
  16 DisasmPaletteArray hues, or set to DISASM_COLOR_TEXT (no highlight).
  Built-in named themes pre-populate the entire map at once.

  On OK the dialog writes the chosen indices to the "dis.color" setting and
  sends RomListWidget::Cmd::DisasmColorsChanged to its boss, so that
  RomListWidget reloads its cached colour map.
*/
class DisasmColorsDialog : public Dialog, public CommandSender
{
  public:
    struct Cmd {
      static constexpr GuiCmd::Code
        ThemeChanged = GuiCmd::of("DisasmColorsDialog.ThemeChanged"),
        RoleChanged  = GuiCmd::of("DisasmColorsDialog.RoleChanged");
    };

  public:
    DisasmColorsDialog(GuiObject* boss, const GUI::Font& font);
    ~DisasmColorsDialog() override = default;

    /**
      The colour map stored in the "dis.color" setting: a comma-separated list
      of one palette index per role.  Missing or invalid entries use the
      Default theme.
    */
    static CartDebug::DisasmColorMap colorMap(const Settings& settings);

    void loadConfig() override;
    void saveConfig() override;
    void setDefaults() override;

  protected:
    void handleCommand(CommandSender* sender, GuiCmd::Code cmd, int data, int id) override;
    void layout() override;

  private:
    // Show the given colour map in all controls
    void showColorMap(const CartDebug::DisasmColorMap& map);
    // Show the colour currently selected for 'role' in its swatch
    void updateSwatch(int role);
    // Select the theme matching the current colours, or 'Custom' if none does
    void updateTheme();

    // A heading with the rows of roles 'first' to 'last' indented below it
    unique_ptr<GUI::Layout> groupLayout(LabelWidget* heading, int first, int last);

  private:
    static constexpr int NUM_ROLES  = CartDebug::NUM_DISASM_ROLES;
    static constexpr int NUM_THEMES = I32(CartDebug::ourDisasmThemes.size());

    LabelWidget* myThemeLbl{nullptr};
    PopUpWidget* myTheme{nullptr};

    LabelWidget* myLabelsLbl{nullptr};
    LabelWidget* myMnemonicsLbl{nullptr};
    LabelWidget* myOperandsLbl{nullptr};
    LabelWidget* myDataLbl{nullptr};

    // Indexed by DisasmSegColor; entry 0 (the Default role) is unused
    std::array<LabelWidget*, NUM_ROLES + 1> myRoleLbl{};
    std::array<PopUpWidget*, NUM_ROLES + 1> myRole{};
    std::array<ColorWidget*, NUM_ROLES + 1> mySwatch{};

    // The colours currently selected in the dialog
    CartDebug::DisasmColorMap myColorMap{};

  private:
    // Following constructors and assignment operators not supported
    DisasmColorsDialog() = delete;
    DisasmColorsDialog(const DisasmColorsDialog&) = delete;
    DisasmColorsDialog(DisasmColorsDialog&&) = delete;
    DisasmColorsDialog& operator=(const DisasmColorsDialog&) = delete;
    DisasmColorsDialog& operator=(DisasmColorsDialog&&) = delete;
};

#endif  // DISASM_COLORS_DIALOG_HXX
