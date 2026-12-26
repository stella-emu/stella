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
#include "FrameBuffer.hxx"
#include "FBSurface.hxx"
#include "Font.hxx"
#include "Widget.hxx"
#include "Dialog.hxx"
#include "DialogContainer.hxx"
#include "Layout.hxx"
#include "RomListWidget.hxx"
#include "RomListSettings.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
RomListSettings::RomListSettings(GuiObject* boss, const GUI::Font& font)
  : Dialog(boss->instance(), boss->parent(), font),
    CommandSender(boss)
{
  WidgetArray wid;

  // NOLINTBEGIN(cppcoreguidelines-prefer-member-initializer)
  // Action buttons
  mySetPC = new ButtonWidget(this, font, "Set PC @ current line",
                             RomListWidget::Cmd::SetPC);
  wid.push_back(mySetPC);
  myRuntoPC = new ButtonWidget(this, font, "RunTo PC @ current line",
                               RomListWidget::Cmd::RunToPC);
  wid.push_back(myRuntoPC);
  mySetTimer = new ButtonWidget(this, font, "Set timer @ current line",
                                RomListWidget::Cmd::SetTimer);
  wid.push_back(mySetTimer);
  myDisassemble = new ButtonWidget(this, font, "Disassemble @ current line",
                                   RomListWidget::Cmd::Disassemble);
  wid.push_back(myDisassemble);

  // Settings for Distella
  myShowTentative = new CheckboxWidget(this, font, "Show tentative code",
                                       RomListWidget::Cmd::TentativeCode);
  myShowTentative->setToolTip("Check to differentiate between tentative code\n"
                              "vs. data sections via static code analysis.");
  wid.push_back(myShowTentative);
  myShowAddresses = new CheckboxWidget(this, font, "Show PC addresses",
                                       RomListWidget::Cmd::PCAddresses);
  myShowAddresses->setToolTip("Check to show program counter addresses as labels.");
  wid.push_back(myShowAddresses);
  myShowGFXBinary = new CheckboxWidget(this, font, "Show GFX as binary",
                                       RomListWidget::Cmd::GfxAsBinary);
  myShowGFXBinary->setToolTip("Check to allow editing GFX sections in binary format.");
  wid.push_back(myShowGFXBinary);
  myUseRelocation = new CheckboxWidget(this, font, "Use address relocation",
                                       RomListWidget::Cmd::AddressRelocation);
  myUseRelocation->setToolTip("Check to relocate calls out of address range.");
  wid.push_back(myUseRelocation);

  myColors = new ButtonWidget(this, font, "Disassembly colors" + ELLIPSIS,
                              RomListWidget::Cmd::DisasmColors);
  wid.push_back(myColors);
  // NOLINTEND(cppcoreguidelines-prefer-member-initializer)

  addToFocusList(wid);

  // We don't have a close/cancel button, but we still want the cancel
  // event to be processed
  processCancelWithoutWidget(true);

  setHelpAnchor("DisassemblySettings");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void RomListSettings::layout()
{
  using GUI::BoxLayout;
  using GUI::anchoredItem;
  using GUI::indentedItem;
  using Dir = BoxLayout::Dir;

  const int VBORDER = Dialog::vBorder(),
            HBORDER = Dialog::hBorder(),
            VGAP    = Dialog::vGap();

  // The buttons form one column, so they share the widest one's width
  GUI::alignButtons({mySetPC, myRuntoPC, mySetTimer, myDisassemble, myColors});

  auto root = std::make_unique<BoxLayout>(Dir::Vertical, 0, HBORDER, VBORDER);
  root->addAuto(anchoredItem(mySetPC));       root->addSpace(VGAP);
  root->addAuto(anchoredItem(myRuntoPC));     root->addSpace(VGAP);
  root->addAuto(anchoredItem(mySetTimer));    root->addSpace(VGAP);
  root->addAuto(anchoredItem(myDisassemble));
  root->addSpace(VGAP * 3);
  root->addAuto(indentedItem(myShowTentative, indent() / 2)); root->addSpace(VGAP);
  root->addAuto(indentedItem(myShowAddresses, indent() / 2)); root->addSpace(VGAP);
  root->addAuto(indentedItem(myShowGFXBinary, indent() / 2)); root->addSpace(VGAP);
  root->addAuto(indentedItem(myUseRelocation, indent() / 2));
  root->addSpace(VGAP * 3);
  root->addAuto(anchoredItem(myColors));

  // No title bar (_th == 0); the dialog is exactly as large as its content
  const Common::Size natural = root->naturalSize();

  _w = I32(natural.w);
  _h = I32(natural.h);

  root->doLayout(0, _th, _w, _h - _th);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void RomListSettings::show(uInt32 x, uInt32 y, const Common::Rect& bossRect, int data)
{
  const uInt32 scale = instance().frameBuffer().hidpiScaleFactor(window());
  _xorig = bossRect.x() + x * scale;
  _yorig = bossRect.y() + y * scale;

  // Only show if we're inside the visible area
  if(!bossRect.contains(_xorig, _yorig))
    return;

  _item = data;
  open();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void RomListSettings::setPosition()
{
  // First set position according to original coordinates
  surface().setDstPos(_xorig, _yorig);

  // Now make sure that the entire menu can fit inside the screen bounds
  // If not, we reset its position
  if(!FrameBuffer::screenRect(window()).adjustToFit(
      _xorig, _yorig, surface().dstRect()))
    surface().setDstPos(_xorig, _yorig);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void RomListSettings::loadConfig()
{
  myShowTentative->setState(instance().settings().getBool("dis.resolve"));
  myShowAddresses->setState(instance().settings().getBool("dis.showaddr"));
  myShowGFXBinary->setState(instance().settings().getString("dis.gfxformat") == "2");
  myUseRelocation->setState(instance().settings().getBool("dis.relocate"));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void RomListSettings::handleMouseDown(int x, int y, MouseButton b, int clickCount)
{
  // Close dialog if mouse click is outside it (simulates a context menu)
  // Otherwise let the base dialog class process it
  if(x >= 0 && x < _w && y >= 0 && y < _h)
    Dialog::handleMouseDown(x, y, b, clickCount);
  else
    close();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void RomListSettings::handleCommand(CommandSender* sender, GuiCmd::Code cmd,
                                    int data, int id)
{
  // We remove the dialog when the user has selected an item
  // Make sure the dialog is removed before sending any commands,
  // since one consequence of sending a command may be to add another
  // dialog/menu
  close();

  switch(cmd)
  {
    case RomListWidget::Cmd::SetPC:
    case RomListWidget::Cmd::RunToPC:
    case RomListWidget::Cmd::SetTimer:
    case RomListWidget::Cmd::Disassemble:
    {
      sendCommand(cmd, _item, -1);
      break;
    }
    case RomListWidget::Cmd::TentativeCode:
    {
      sendCommand(cmd, myShowTentative->getState(), -1);
      break;
    }
    case RomListWidget::Cmd::PCAddresses:
    {
      sendCommand(cmd, myShowAddresses->getState(), -1);
      break;
    }
    case RomListWidget::Cmd::GfxAsBinary:
    {
      sendCommand(cmd, myShowGFXBinary->getState(), -1);
      break;
    }
    case RomListWidget::Cmd::AddressRelocation:
    {
      sendCommand(cmd, myUseRelocation->getState(), -1);
      break;
    }
    case RomListWidget::Cmd::DisasmColors:
    {
      sendCommand(cmd, 0, -1);
      break;
    }
    default:
      break;
  }
}
