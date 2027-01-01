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

#ifndef CARTRIDGE_3PO_WIDGET_HXX
#define CARTRIDGE_3PO_WIDGET_HXX

class Cartridge3PO;

#include "Cart3EPlusWidget.hxx"

class Cartridge3POWidget : public Cartridge3EPlusWidget
{
  public:
    Cartridge3POWidget(GuiObject* boss, const GUI::Font& lfont,
                       const GUI::Font& nfont,
                       Cartridge3PO& cart);
    ~Cartridge3POWidget() override = default;

    void loadConfig() override;

  protected:
    string manufacturer() override { return "Newbroo Games"; }
    string description() override;
    void createBankWidgets() override;
    void layoutBankSelect(GUI::BoxLayout& col) const override;

  private:
    Cartridge3PO& myCart3PO;

    LabelWidget* myOuterLbl{nullptr};
    LabelWidget* myRamOuterLbl{nullptr};
    EditTextWidget* myOuter{nullptr};
    EditTextWidget* myRamOuter{nullptr};

  private:
    // Following constructors and assignment operators not supported
    Cartridge3POWidget() = delete;
    Cartridge3POWidget(const Cartridge3POWidget&) = delete;
    Cartridge3POWidget(Cartridge3POWidget&&) = delete;
    Cartridge3POWidget& operator=(const Cartridge3POWidget&) = delete;
    Cartridge3POWidget& operator=(Cartridge3POWidget&&) = delete;
};

#endif  // CARTRIDGE_3PO_WIDGET_HXX
