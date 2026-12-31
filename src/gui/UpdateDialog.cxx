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
#include "FrameBuffer.hxx"
#include "Font.hxx"
#include "Layout.hxx"
#include "UpdateChecker.hxx"
#include "Version.hxx"
#include "Widget.hxx"

#include "UpdateDialog.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
UpdateDialog::UpdateDialog(OSystem& osystem, DialogContainer& parent)
  : Dialog(osystem, parent, osystem.frameBuffer().font(), "Update available")
{
  // NOLINTBEGIN(cppcoreguidelines-prefer-member-initializer)
  myLatest = new LabelWidget(this, _font,
    std::format("Stella {} is available.", osystem.updateChecker().latestVersion()));
  myCurrent = new LabelWidget(this, _font,
    std::format("You are using version {}.", STELLA_VERSION));
  // NOLINTEND(cppcoreguidelines-prefer-member-initializer)

  WidgetArray wid;
  addOKCancelBGroup(wid, _font, "Download", "Later");
  // Added last, as the first button has the focus and skipping is permanent
  addDefaultWidget(new ButtonWidget(this, _font, "Skip Version",
                                    GuiObject::Cmd::Defaults));
  wid.push_back(_defaultWidget);
  addToFocusList(wid);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void UpdateDialog::layout()
{
  using GUI::BoxLayout;
  using GUI::anchoredItem;
  using Dir = BoxLayout::Dir;

  const int VBORDER = Dialog::vBorder(),
            HBORDER = Dialog::hBorder(),
            VGAP    = Dialog::vGap();

  auto root = std::make_unique<BoxLayout>(Dir::Vertical, 0, HBORDER, VBORDER);
  root->addAuto(anchoredItem(myLatest));
  root->addSpace(VGAP);
  root->addAuto(anchoredItem(myCurrent));
  root->addSpace(VGAP * 2);

  // At least wide enough for the button row, which the content knows nothing about
  const Common::Size natural = root->naturalSize();
  _w = std::max(I32(natural.w), Dialog::buttonGroupWidth());
  _h = _th + I32(natural.h) + Dialog::buttonHeight() + VBORDER;

  root->doLayout(0, _th, _w, _h - _th);

  layoutButtonGroup();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void UpdateDialog::handleCommand(CommandSender* sender, GuiCmd::Code cmd,
                                 int data, int id)
{
  switch(cmd)
  {
    case GuiObject::Cmd::OK:
      close();
      instance().openURL("https://stella-emu.github.io/downloads.html");
      break;

    case GuiObject::Cmd::Defaults:
      instance().updateChecker().skipLatest();
      close();
      break;

    default:
      Dialog::handleCommand(sender, cmd, data, id);
  }
}
