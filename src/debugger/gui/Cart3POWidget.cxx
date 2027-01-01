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

#include "Cart3PO.hxx"
#include "EditTextWidget.hxx"
#include "Layout.hxx"
#include "Cart3POWidget.hxx"

using Common::Base;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge3POWidget::Cartridge3POWidget(
      GuiObject* boss, const GUI::Font& lfont, const GUI::Font& nfont,
      Cartridge3PO& cart)
  : Cartridge3EPlusWidget(boss, lfont, nfont, cart, false),
    myCart3PO{cart}
{
  initialize();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Cartridge3POWidget::description()
{
  const ByteSpan image = myCart.getImage();

  // Eventually, we should query this from the debugger/disassembler
  const uInt16 start = (((U32(image[0x400 - 3]) << 8U) |
                          U32(image[0x400 - 4])) / 0x1000) * 0x1000;

  return std::format(
    "3PO cartridge - (3E+ with outer banks, 1{}16MB ROM + RAM)\n"
    "  {} 1K ROM banks + {} 512b RAM banks\n"
    "  mapped into four segments\n"
    "ROM bank & segment selected by writing to $3F\n"
    "RAM bank & segment selected by writing to $3E\n"
    "  Lower 512b of segment for read access\n"
    "  Upper 512b of segment for write access\n"
    "Upper bits of the ROM bank set by writing to $2F\n"
    "Upper bits of the RAM bank set by writing to $2E\n"
    "Startup bank = -1/-1/-1/0 (ROM)\n"
    "Bank RORG = ${:04X}\n",
    ELLIPSIS, myCart.romBankCount(), myCart.ramBankCount(), start);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge3POWidget::createBankWidgets()
{
  Cartridge3EPlusWidget::createBankWidgets();

  myOuterLbl = new LabelWidget(_boss, _font, "ROM outer bank ($2F)");
  myOuter = new EditTextWidget(_boss, _font, 1);
  myOuter->setEditable(false, true);

  myRamOuterLbl = new LabelWidget(_boss, _font, "RAM outer bank ($2E)");
  myRamOuter = new EditTextWidget(_boss, _font, 1);
  myRamOuter->setEditable(false, true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge3POWidget::layoutBankSelect(GUI::BoxLayout& col) const
{
  Cartridge3EPlusWidget::layoutBankSelect(col);

  GUI::alignLabels({{myOuterLbl}, {myRamOuterLbl}});
  col.addAuto(GUI::labeledRow(myOuterLbl, myOuter, 0, 0, true));
  col.addSpace(VGAP);
  col.addAuto(GUI::labeledRow(myRamOuterLbl, myRamOuter, 0, 0, true));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge3POWidget::loadConfig()
{
  Cartridge3EPlusWidget::loadConfig();

  // Show the banks the next write to $3F or $3E can select
  const auto outerStr = [](uInt8 outer, uInt16 bankCount) {
    const uInt32 first = (outer * 64U) % bankCount;
    return std::format("${} (banks #{}-#{})", Base::hex2(outer), first,
                       std::min(first + 63U, bankCount - 1U));
  };
  myOuter->setText(outerStr(myCart3PO.outer(), myCart.romBankCount()));
  myRamOuter->setText(outerStr(myCart3PO.ramOuter(), myCart.ramBankCount()));
}
