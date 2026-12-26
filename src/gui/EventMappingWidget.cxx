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

#include "bspf.hxx"
#include "OSystem.hxx"
#include "GuiObject.hxx"
#include "PopUpWidget.hxx"
#include "EventHandler.hxx"
#include "Event.hxx"
#include "EditTextWidget.hxx"
#include "StringListWidget.hxx"
#include "Widget.hxx"
#include "Font.hxx"
#include "ComboDialog.hxx"
#include "Variant.hxx"

#include "Layout.hxx"
#include "EventMappingWidget.hxx"

static constexpr int ACTION_LINES = 2;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
EventMappingWidget::EventMappingWidget(GuiObject* boss, const GUI::Font& font)
  : Widget(boss, font),
    CommandSender(boss)
{
  VariantList items;

  // Widgets are only created here (at placeholder geometry); setArea() assigns
  // all positions/sizes from the current font and area, so it reflows on font
  // and dialog-size changes.

  VarList::push_back(items, "Emulation", Event::Group::Emulation);
  VarList::push_back(items, " Miscellaneous", Event::Group::Misc);
  VarList::push_back(items, " Video & Audio", Event::Group::AudioVideo);
  VarList::push_back(items, " States", Event::Group::States);
  VarList::push_back(items, " Console", Event::Group::Console);
  VarList::push_back(items, " Joystick", Event::Group::Joystick);
  VarList::push_back(items, " Paddles", Event::Group::Paddles);
  VarList::push_back(items, " Driving", Event::Group::Driving);
  VarList::push_back(items, " Keyboard", Event::Group::Keyboard);
  VarList::push_back(items, " Input Devices & Ports", Event::Group::Devices);
  VarList::push_back(items, " Combo", Event::Group::Combo);
  VarList::push_back(items, " Debug", Event::Group::Debug);
  VarList::push_back(items, "User Interface", Event::Group::Menu);

  // NOLINTBEGIN(cppcoreguidelines-prefer-member-initializer)
  myFilterPopupLbl = new LabelWidget(boss, font, "Events");
  myFilterPopup = new PopUpWidget(boss, font, items, Cmd::Filter);
  myFilterPopup->setTarget(this);
  addFocusWidget(myFilterPopup);

  myActionsList = new StringListWidget(boss, font);
  myActionsList->setTarget(this);
  myActionsList->setEditable(false);
  addFocusWidget(myActionsList);

  // Remap, cancel, erase, reset and combo buttons (font-derived fixed width)
  myMapButton = new ButtonWidget(boss, font,
                                 "Map" + ELLIPSIS, Cmd::StartMap);
  myMapButton->setTarget(this);
  addFocusWidget(myMapButton);

  myCancelMapButton = new ButtonWidget(boss, font,
                                       "Cancel", Cmd::StopMap);
  myCancelMapButton->setToolTip("Cancel current mapping.");
  myCancelMapButton->setTarget(this);
  myCancelMapButton->clearFlags(Widget::Flag::Enabled);
  addFocusWidget(myCancelMapButton);

  myEraseButton = new ButtonWidget(boss, font,
                                   "Erase", Cmd::Erase);
  myEraseButton->setTarget(this);
  myEraseButton->setToolTip("Erase any mapping for selected event.");
  addFocusWidget(myEraseButton);

  myResetButton = new ButtonWidget(boss, font,
                                   "Reset", Cmd::Reset);
  myResetButton->setToolTip("Reset mapping for selected event to defaults.");
  myResetButton->setTarget(this);
  addFocusWidget(myResetButton);

  myComboButton = new ButtonWidget(boss, font,
                                   "Combo" + ELLIPSIS, Cmd::Combo);
  myComboButton->setTarget(this);
  addFocusWidget(myComboButton);

  // One standard width for the column, matching the dialog's own buttons
  GUI::alignButtons({myMapButton, myCancelMapButton, myEraseButton,
                     myResetButton, myComboButton},
                    boss->dialog().standardButtonWidth());

  myComboDialog = std::make_unique<ComboDialog>(boss, font, EventHandler::getComboList());

  // Label and (read-only) display for the currently selected event's mapping
  myActionLbl = new LabelWidget(boss, font, "Action");
  myKeyMapping = new EditTextWidget(boss, font, 1, ACTION_LINES);
  myKeyMapping->setEditable(false, true);
  myKeyMapping->clearFlags(Widget::Flag::RetainFocus);
  // NOLINTEND(cppcoreguidelines-prefer-member-initializer)
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::Size EventMappingWidget::naturalSize() const
{
  // The actions list needs the room (an event's description) and sizes everything
  // else, so this tab is its width plus the buttons; its height is whatever it gets
  const int fontWidth   = dialog().fontWidth(),
            buttonWidth = myMapButton->getWidth(),
            HBORDER     = dialog().hBorder();

  return Common::Size(HBORDER * 2 + listWidth() + fontWidth + buttonWidth, 0);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::setArea(int x, int y, int w, int h)
{
  using GUI::BoxLayout;
  using GUI::alignedItem;
  using GUI::widgetItem;
  using GUI::stretchedItem;
  using GUI::labeledRow;
  using GUI::HAlign;
  using GUI::VAlign;
  using Dir = BoxLayout::Dir;

  setPos(x, y);
  Widget::setWidth(w);
  Widget::setHeight(h);

  // The buttons share one width; re-derived here so a live font change is picked
  // up (each button first re-sizes itself to its own label, see refreshFont)
  GUI::alignButtons({myMapButton, myCancelMapButton, myEraseButton,
                     myResetButton, myComboButton}, dialog().standardButtonWidth());

  const int fontWidth    = dialog().fontWidth(),
            buttonWidth  = myMapButton->getWidth(),
            VBORDER      = dialog().vBorder(),
            HBORDER      = dialog().hBorder(),
            VGAP         = dialog().vGap();
  // The width the list actually gets: what is left beside the button column
  const int listArea = w - buttonWidth - HBORDER * 2 - fontWidth;

  // Event-group filter popup, flush with the actions list below it
  GUI::alignLabels({{myFilterPopupLbl}});

  auto filterRow = std::make_unique<BoxLayout>(Dir::Horizontal);
  filterRow->addFixed(labeledRow(myFilterPopupLbl, myFilterPopup, 0, 0, true), listArea);
  filterRow->addStretchSpace();

  // The buttons form a column to the right of the list, aligned to its top
  auto buttonCol = std::make_unique<BoxLayout>(Dir::Vertical);
  buttonCol->addAuto(stretchedItem(myMapButton));
  buttonCol->addSpace(VGAP);
  buttonCol->addAuto(stretchedItem(myCancelMapButton));
  buttonCol->addSpace(VGAP * 2);
  buttonCol->addAuto(stretchedItem(myEraseButton));
  buttonCol->addSpace(VGAP);
  buttonCol->addAuto(stretchedItem(myResetButton));
  buttonCol->addSpace(VGAP * 2);
  buttonCol->addAuto(stretchedItem(myComboButton));
  buttonCol->addStretchSpace();

  // The list widens with the dialog, but how narrow it may be sets the dialog's width
  auto listRow = std::make_unique<BoxLayout>(Dir::Horizontal);
  listRow->addStretch(widgetItem(myActionsList, listWidth()));
  listRow->addSpace(fontWidth);
  listRow->addFixed(std::move(buttonCol), buttonWidth);

  // Selected event's label and its (read-only) key-mapping display.  The display
  // is a multi-line box, so the two sit on its FIRST line: centering the label
  // would drop it to the middle of a box whose lower lines are there to be used
  auto actionRow = std::make_unique<BoxLayout>(Dir::Horizontal);
  actionRow->addAuto(alignedItem(myActionLbl, HAlign::Left, VAlign::Baseline));
  actionRow->addSpace(fontWidth);
  actionRow->addStretch(alignedItem(myKeyMapping, HAlign::Fill, VAlign::Baseline));

  auto col = std::make_unique<BoxLayout>(Dir::Vertical, 0, HBORDER, VBORDER);
  col->addAuto(std::move(filterRow));
  col->addSpace(VGAP * 2);
  // The actions list takes whatever height the rows around it leave over
  col->addStretch(std::move(listRow));
  col->addSpace(VGAP * 2);
  col->addAuto(std::move(actionRow));
  col->doLayout(x, y, w, h);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::loadConfig()
{
  if(myFirstTime)
  {
    myFilterPopup->setSelectedIndex(0);
    myFirstTime = false;
  }

  // Make sure remapping is turned off, just in case the user didn't properly
  // exit last time
  if(myRemapStatus)
    stopRemapping();

  updateActions();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::updateActions()
{
  myEventGroup = static_cast<Event::Group>(myFilterPopup->getSelectedTag().toInt());
  myEventMode = myEventGroup == Event::Group::Menu
    ? EventMode::kMenuMode
    : EventMode::kEmulationMode;

  myActionsList->setList(EventHandler::getActionList(myEventGroup));
  myActionSelected = myActionsList->getSelected();
  drawKeyMapping();
  enableButtons(true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::setDefaults()
{
  instance().eventHandler().setDefaultMapping(Event::NoType, myEventMode);
  drawKeyMapping();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::startRemapping()
{
  if(myActionSelected < 0 || myRemapStatus)
    return;

  // Must be done first, since it releases an axis held in the UI
  instance().eventHandler().startJoyAxisMapping();

  // Set the flags for the next event that arrives
  myRemapStatus = true;

  // Reset all previous events for determining correct axis/hat values
  resetLastEvent();

  // Disable all other widgets while in remap mode, except enable 'Cancel'
  enableButtons(false);

  // And show a message indicating which key is being remapped
  myKeyMapping->setText(std::format("Select action for '{}' event",
    EventHandler::actionAtIndex(myActionSelected, myEventGroup)));
  myKeyMapping->setTextColor(kTextColorEm);

  // Make sure that this widget receives all raw data, before any
  // pre-processing occurs
  myActionsList->setFlags(Widget::Flag::WantsRawData);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::eraseRemapping()
{
  if(myActionSelected < 0)
    return;

  const Event::Type event =
    EventHandler::eventAtIndex(myActionSelected, myEventGroup);
  instance().eventHandler().eraseMapping(event, myEventMode);

  drawKeyMapping();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::resetRemapping()
{
  if(myActionSelected < 0)
    return;

  const Event::Type event =
    EventHandler::eventAtIndex(myActionSelected, myEventGroup);
  instance().eventHandler().setDefaultMapping(event, myEventMode);

  drawKeyMapping();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::stopRemapping()
{
  // Must be done first, since it releases the detected axis
  instance().eventHandler().stopJoyAxisMapping();

  // Turn off remap mode
  myRemapStatus = false;

  // Reset all previous events for determining correct axis/hat values
  resetLastEvent();
  // And re-enable all the widgets
  enableButtons(true);

  // Make sure the list widget is in a known state
  drawKeyMapping();

  // Widget is now free to process events normally
  myActionsList->clearFlags(Widget::Flag::WantsRawData);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::drawKeyMapping()
{
  if(myActionSelected >= 0)
  {
    myKeyMapping->setTextColor(kTextColor);
    myKeyMapping->setText(EventHandler::keyAtIndex(myActionSelected, myEventGroup));
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::enableButtons(bool state)
{
  myActionsList->setEnabled(state);
  myMapButton->setEnabled(state);
  myCancelMapButton->setEnabled(!state);
  myEraseButton->setEnabled(state);
  myResetButton->setEnabled(state);

  const Event::Type e = EventHandler::eventAtIndex(myActionSelected, myEventGroup);

  myComboButton->setEnabled(state && e >= Event::Combo1 && e <= Event::Combo16);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool EventMappingWidget::handleKeyDown(StellaKey key, StellaMod mod)
{
  // Remap keys in remap mode
  if(myRemapStatus && myActionSelected >= 0)
  {
    // Mod keys are only recorded if no other key has been recorded before
    if(!StellaKeyTest::isModifierKey(key)
      || myLastKey == StellaKey::UNKNOWN || StellaKeyTest::isModifierKey(myLastKey))
    {
      myLastKey = key;
    }
    myMod |= mod;
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool EventMappingWidget::handleKeyUp(StellaKey key, StellaMod mod)
{
  // Remap keys in remap mode
  if(myRemapStatus && myActionSelected >= 0
    && (mod & (StellaMod::CTRL | StellaMod::SHIFT |
               StellaMod::ALT  | StellaMod::GUI)) == StellaMod::NONE)
  {
    const Event::Type event =
      EventHandler::eventAtIndex(myActionSelected, myEventGroup);

    if(instance().eventHandler().addKeyMapping(event, myEventMode,
        myLastKey, myMod))
      stopRemapping();
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool EventMappingWidget::isRemapping(int stick) const
{
  return myRemapStatus && myActionSelected >= 0 &&
    instance().eventHandler().isPhysicalJoystickRemappable(stick);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::handleJoyDown(int stick, int button, bool longPress)
{
  // Remap joystick buttons in remap mode
  if(isRemapping(stick))
  {
    // Don't combine a button with the axis or hat of another joystick
    if(myLastStick != stick)
      resetLastEvent();
    myLastStick = stick;
    myLastButton = button;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::handleJoyUp(int stick, int button)
{
  // Remap joystick buttons in remap mode
  if(isRemapping(stick) &&
     myLastStick == stick && myLastButton == button)
  {
    EventHandler& eh = instance().eventHandler();
    const Event::Type event =
        EventHandler::eventAtIndex(myActionSelected, myEventGroup);

    // map either button/hat, solo button or button/axis combinations
    if(myLastHat != JOY_CTRL_NONE)
    {
      if(eh.addJoyHatMapping(event, myEventMode, stick, button, myLastHat, myLastHatDir))
        stopRemapping();
    }
    else if(eh.addJoyMapping(event, myEventMode, stick, button, myLastAxis, myLastDir))
      stopRemapping();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::handleJoyAxis(int stick, JoyAxis axis, JoyDir adir, int button)
{
  // Remap joystick axes in remap mode
  // There are two phases to detection:
  //   First, detect axis 'on' events; the last one is for the axis which
  //   moved furthest
  //   Then, detect the same axis 'off' event
  if(isRemapping(stick))
  {
    const bool axisOnly = myLastButton == JOY_CTRL_NONE && myLastHat == JOY_CTRL_NONE;

    if(axis == JoyAxis::NONE)
    {
      // The axis didn't move far enough, so forget it
      if(myLastStick == stick)
      {
        myLastAxis = JoyAxis::NONE;
        myLastDir = JoyDir::NONE;
        if(axisOnly)
          myLastStick = JOY_CTRL_NONE;
      }
    }
    else if(adir != JoyDir::NONE)
    {
      if(myLastStick == stick || axisOnly)
      {
        myLastStick = stick;
        myLastAxis = axis;
        myLastDir = adir;
      }
    }
    // Detect the first axis event that matches a previously set
    // stick and axis, but turns the axis 'off'
    else if(myLastStick == stick && axis == myLastAxis && adir == JoyDir::NONE)
    {
      EventHandler& eh = instance().eventHandler();
      const Event::Type event =
          EventHandler::eventAtIndex(myActionSelected, myEventGroup);

      if(eh.addJoyMapping(event, myEventMode, stick, myLastButton, axis, myLastDir))
        stopRemapping();
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool EventMappingWidget::handleEvent(Event::Type event)
{
  if(event != Event::UIReload)
    return false;

  if(!myRemapStatus)
    drawKeyMapping();
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::tick()
{
  if(myRemapStatus)
    instance().eventHandler().updateJoyAxisMapping();

  Widget::tick();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool EventMappingWidget::handleJoyHat(int stick, int hat, JoyHatDir hdir, int button)
{
  // Remap joystick hats in remap mode
  // There are two phases to detection:
  //   First, detect a hat direction event
  //   Then, detect the same hat 'center' event
  if(isRemapping(stick))
  {
    // Detect the first hat event that represents a valid direction
    if((myLastStick == JOY_CTRL_NONE || myLastStick == stick) && myLastHat == JOY_CTRL_NONE && hdir != JoyHatDir::CENTER)
    {
      myLastStick = stick;
      myLastHat = hat;
      myLastHatDir = hdir;

      return true;
    }
    // Detect the first hat event that matches a previously set
    // stick and hat, but centers the hat
    else if(myLastStick == stick && hat == myLastHat && hdir == JoyHatDir::CENTER)
    {
      EventHandler& eh = instance().eventHandler();
      const Event::Type event =
          EventHandler::eventAtIndex(myActionSelected, myEventGroup);

      if(eh.addJoyHatMapping(event, myEventMode, stick, myLastButton, hat, myLastHatDir))
      {
        stopRemapping();
        return true;
      }
    }
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void EventMappingWidget::handleCommand(CommandSender* sender, GuiCmd::Code cmd,
                                       int data, int id)
{
  switch(cmd)
  {
    case Cmd::Filter:
      updateActions();
      break;

    case ListWidget::Cmd::SelectionChanged:
      if(const int sel = myActionsList->getSelected(); sel >= 0)
      {
        myActionSelected = sel;
        drawKeyMapping();
        enableButtons(true);
      }
      break;

    case ListWidget::Cmd::DoubleClicked:
      if(const int sel = myActionsList->getSelected(); sel >= 0)
      {
        myActionSelected = sel;
        startRemapping();
      }
      break;

    case Cmd::StartMap:
      startRemapping();
      break;

    case Cmd::StopMap:
      stopRemapping();
      break;

    case Cmd::Erase:
      eraseRemapping();
      break;

    case Cmd::Reset:
      resetRemapping();
      break;

    case Cmd::Combo:
      if(myComboDialog)
        myComboDialog->show(
          EventHandler::eventAtIndex(myActionSelected, myEventGroup),
          EventHandler::actionAtIndex(myActionSelected, myEventGroup));
      break;

    default:
      break;
  }
}
