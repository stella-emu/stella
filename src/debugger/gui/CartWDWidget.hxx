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

#ifndef CARTRIDGE_WD_WIDGET_HXX
#define CARTRIDGE_WD_WIDGET_HXX

class CartridgeWD;

#include "CartEnhancedWidget.hxx"

class CartridgeWDWidget : public CartridgeEnhancedWidget
{
  public:
    CartridgeWDWidget(GuiObject* boss, const GUI::Font& lfont,
                      const GUI::Font& nfont,
                      CartridgeWD& cart);
    ~CartridgeWDWidget() override = default;

    string bankState() override;

  protected:
    string manufacturer() override { return "Wickstead Design"; }
    string description() override;
    string hotspotStr(int bank, int seg = 0, bool prefix = false) override;

    // The hotspots select a configuration for all segments, not a bank
    uInt16 bankSegs() const override { return 1; }
    uInt16 selectedBank(int seg) const override;
    void selectBank(uInt16 bank, int seg) override;
    string_view bankName() const override { return "configuration"; }

  private:
    CartridgeWD& myCartWD;

  private:
    // Following constructors and assignment operators not supported
    CartridgeWDWidget() = delete;
    CartridgeWDWidget(const CartridgeWDWidget&) = delete;
    CartridgeWDWidget(CartridgeWDWidget&&) = delete;
    CartridgeWDWidget& operator=(const CartridgeWDWidget&) = delete;
    CartridgeWDWidget& operator=(CartridgeWDWidget&&) = delete;
};

#endif  // CARTRIDGE_WD_WIDGET_HXX
