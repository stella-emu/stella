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

#include "CartWD.hxx"
#include "CartWDWidget.hxx"

using Common::Base;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartridgeWDWidget::CartridgeWDWidget(
      GuiObject* boss, const GUI::Font& lfont, const GUI::Font& nfont,
      CartridgeWD& cart)
  : CartridgeEnhancedWidget(boss, lfont, nfont, cart),
    myCartWD{cart}
{
  initialize();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartridgeWDWidget::description()
{
  return std::format(
    "8K + RAM Wickstead Design cartridge, \n"
    "  eight 1K banks, mapped into four segments\n"
    "Hotspots ${} - ${}, "
    "each hotspot selects a [predefined bank mapping]\n"
    "{}",
    Base::hex4(myCart.hotspot()),
    Base::hex4(myCart.hotspot() + 7),
    ramDescription());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartridgeWDWidget::hotspotStr(int bank, int, bool prefix)
{
  const auto& banks = CartridgeWD::ourBankOrg[bank];
  return std::format("({}${}) [{}, {}, {}, {}]",
    prefix ? "hotspot " : "",
    Base::hex4(myCart.hotspot() + bank),
    U16(banks[0]), U16(banks[1]), U16(banks[2]), U16(banks[3]));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartridgeWDWidget::bankState()
{
  return std::format("Configuration #{} {}", myCartWD.myConfiguration,
                     hotspotStr(myCartWD.myConfiguration, 0, true));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartridgeWDWidget::selectedBank(int) const
{
  return myCartWD.myConfiguration;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartridgeWDWidget::selectBank(uInt16 bank, int)
{
  myCartWD.bankConfiguration(bank);
}
