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

#ifndef UPDATE_DIALOG_HXX
#define UPDATE_DIALOG_HXX

class LabelWidget;

#include "Dialog.hxx"

/**
  Announces a newer Stella release, offering to download it, to skip it for
  good, or to be reminded later.

  @author  Stephen Anthony
*/
class UpdateDialog : public Dialog
{
  public:
    UpdateDialog(OSystem& osystem, DialogContainer& parent);
    ~UpdateDialog() override = default;

  protected:
    void layout() override;
    // OK opens the download page, Defaults skips this version
    void handleCommand(CommandSender* sender, GuiCmd::Code cmd, int data, int id) override;

  private:
    LabelWidget* myLatest{nullptr};
    LabelWidget* myCurrent{nullptr};

  private:
    // Following constructors and assignment operators not supported
    UpdateDialog() = delete;
    UpdateDialog(const UpdateDialog&) = delete;
    UpdateDialog(UpdateDialog&&) = delete;
    UpdateDialog& operator=(const UpdateDialog&) = delete;
    UpdateDialog& operator=(UpdateDialog&&) = delete;
};

#endif  // UPDATE_DIALOG_HXX
