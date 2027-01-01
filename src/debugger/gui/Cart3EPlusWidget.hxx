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
// Copyright (c) 1995-2027 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#ifndef CARTRIDGE_3EPLUS_WIDGET_HXX
#define CARTRIDGE_3EPLUS_WIDGET_HXX

class Cartridge3EPlus;
class ButtonWidget;
class EditTextWidget;
class PopUpWidget;

#include "CartEnhancedWidget.hxx"

class Cartridge3EPlusWidget : public CartridgeEnhancedWidget
{
  public:
    Cartridge3EPlusWidget(GuiObject* boss, const GUI::Font& lfont,
                          const GUI::Font& nfont,
                          Cartridge3EPlus& cart, bool isLeaf = true);
    ~Cartridge3EPlusWidget() override = default;

    void loadConfig() override;

    string internalRamDescription() override;

  protected:
    string manufacturer() override { return "Thomas Jentzsch"; }
    string description() override;
    void createBankWidgets() override;
    void layoutBankSelect(GUI::BoxLayout& col) const override;
    void handleCommand(CommandSender* sender, GuiCmd::Code cmd, int data, int id) override;

    void updateUIState();

  private:
    Cartridge3EPlus& myCart3EP;

    std::array<LabelWidget*, 4> mySegLbl{nullptr};
    std::array<LabelWidget*, 8> myAddrLbl{nullptr};
    std::array<LabelWidget*, 4> myBankWidgetLbl{nullptr};
    std::array<LabelWidget*, 4> myBankTypeLbl{nullptr};
    std::array<PopUpWidget*, 4> myBankType{nullptr};
    std::array<ButtonWidget*, 4> myBankCommit{nullptr};
    std::array<EditTextWidget*, 8> myBankState{nullptr};

    struct Cmd {
      static constexpr GuiCmd::Code
        RomRamChanged = GuiCmd::of("Cartridge3EPlusWidget.RomRamChanged"),
        ChangeBank    = GuiCmd::of("Cartridge3EPlusWidget.ChangeBank");
    };

  private:
    // Following constructors and assignment operators not supported
    Cartridge3EPlusWidget() = delete;
    Cartridge3EPlusWidget(const Cartridge3EPlusWidget&) = delete;
    Cartridge3EPlusWidget(Cartridge3EPlusWidget&&) = delete;
    Cartridge3EPlusWidget& operator=(const Cartridge3EPlusWidget&) = delete;
    Cartridge3EPlusWidget& operator=(Cartridge3EPlusWidget&&) = delete;
};

#endif  // CARTRIDGE_3EPLUS_WIDGET_HXX
