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

#ifndef GLOBAL_PROPS_DIALOG_HXX
#define GLOBAL_PROPS_DIALOG_HXX

class CommandSender;
class DialogContainer;
class CheckboxWidget;
class PopUpWidget;
class LabelWidget;
class OSystem;

#include "Control.hxx"
#include "Dialog.hxx"
#include "bspf.hxx"

/**
  Dialog for temporarily overriding a ROM's power-on properties
  (bankswitch/difficulty/TV type, controllers, held buttons) without
  changing its saved Properties.

  @author  Stephen Anthony and Thomas Jentzsch
*/
class GlobalPropsDialog : public Dialog, public CommandSender
{
  public:
    GlobalPropsDialog(GuiObject* boss, const GUI::Font& font);
    ~GlobalPropsDialog() override = default;

    // Populates all controls from settings
    void loadConfig() override;
    // Writes all controls back to settings
    void saveConfig() override;
    void setDefaults() override;

  protected:
    void layout() override;
    // OK saves, closes, and asks the launcher to load the ROM; Defaults
    // resets every control and saves immediately
    void handleCommand(CommandSender* sender, GuiCmd::Code cmd, int data, int id) override;

  private:
    // What can be held down on a controller; a button without a label isn't there
    struct HoldItems {
      bool upDown{false};
      bool leftRight{false};
      bool keypad{false};
      std::array<string_view, 3> buttons{};
    };

    // The controls of one controller port; the checkboxes cover all controllers,
    // and only those of the current one are shown
    struct Port {
      PopUpWidget* difficulty{nullptr};
      PopUpWidget* controller{nullptr};
      LabelWidget* holdLbl{nullptr};
      std::array<CheckboxWidget*, 4> dirs{nullptr};
      std::array<CheckboxWidget*, 3> buttons{nullptr};
      std::array<CheckboxWidget*, 12> keys{nullptr};

      // Used for the 'Default' and 'Auto-detect' controllers
      Controller::Type romType{Controller::Type::Joystick};
      Controller::Type detectedType{Controller::Type::Joystick};
    };

    static HoldItems holdItems(Controller::Type type, Controller::Jack jack);

    // Builds the checkboxes of both ports and the console Select/Reset ones
    void createHoldWidgets(const GUI::Font& font, WidgetArray& wid);

    // Finds the controllers the selected ROM uses by default
    void detectControllers();
    static Controller::Type controllerType(const Port& port);

    // Shows only what the selected controllers have
    void updateHoldWidgets();

    // Converts between the checkboxes and a holdjoy0/holdjoy1 setting
    static void loadHoldState(const Port& port, string_view codes);
    string holdState(Controller::Jack jack) const;

    // The three groups of buttons which can be held down at power-on: one
    // per controller, and the console's Select/Reset
    unique_ptr<GUI::Layout> holdLayout();
    unique_ptr<GUI::Layout> portLayout(const Port& port,
                                       const HoldItems& items) const;
    unique_ptr<GUI::Layout> consoleLayout();

  private:
    struct Cmd {
      static constexpr GuiCmd::Code
        ControllerChanged = GuiCmd::of("GlobalPropsDialog.ControllerChanged");
    };

    // Indices into Port::dirs
    enum: uInt8 { kUp, kDown, kLeft, kRight };

    // Power-on option pop-ups, each labelled below
    PopUpWidget* myBSType{nullptr};
    PopUpWidget* myTVType{nullptr};

    // Left and right port, indexed by Controller::Jack
    std::array<Port, 2> myPorts;

    // Console Select/Reset checkboxes
    CheckboxWidget* myHoldSelect{nullptr};
    CheckboxWidget* myHoldReset{nullptr};
    CheckboxWidget* myDebug{nullptr};

    LabelWidget* myBSLbl{nullptr};
    LabelWidget* myTVLbl{nullptr};
    LabelWidget* myLeftLbl{nullptr};
    LabelWidget* myRightLbl{nullptr};
    LabelWidget* myDiffLbl{nullptr};
    LabelWidget* myControllerLbl{nullptr};
    LabelWidget* myHeldLbl{nullptr};
    LabelWidget* myReleasedLbl{nullptr};
    LabelWidget* myConsoleLbl{nullptr};
    LabelWidget* myInfo1{nullptr};
    LabelWidget* myInfo2{nullptr};

    // Codes stored in the holdjoy0/holdjoy1 settings, in the order of the
    // checkboxes in Port
    static constexpr string_view DIR_CODES    = "UDLR";
    static constexpr string_view BUTTON_CODES = "FBT";
    static constexpr string_view KEY_CODES    = "123456789*0#";

  private:
    // Following constructors and assignment operators not supported
    GlobalPropsDialog() = delete;
    GlobalPropsDialog(const GlobalPropsDialog&) = delete;
    GlobalPropsDialog(GlobalPropsDialog&&) = delete;
    GlobalPropsDialog& operator=(const GlobalPropsDialog&) = delete;
    GlobalPropsDialog& operator=(GlobalPropsDialog&&) = delete;
};

#endif  // GLOBAL_PROPS_DIALOG_HXX
