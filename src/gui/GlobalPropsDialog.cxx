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

#include "bspf.hxx"
#include "Bankswitch.hxx"
#include "ControllerDetector.hxx"
#include "Dialog.hxx"
#include "OSystem.hxx"
#include "FrameBuffer.hxx"
#include "Launcher.hxx"
#include "PopUpWidget.hxx"
#include "Props.hxx"
#include "PropsSet.hxx"
#include "Settings.hxx"
#include "Widget.hxx"
#include "Font.hxx"
#include "Layout.hxx"
#include "LauncherDialog.hxx"
#include "GlobalPropsDialog.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
GlobalPropsDialog::GlobalPropsDialog(GuiObject* boss, const GUI::Font& font)
  : Dialog(boss->instance(), boss->parent(), font, "Power-on options"),
    CommandSender(boss)
{
  WidgetArray wid;
  VariantList items;
  const GUI::Font& infofont = instance().frameBuffer().infoFont();

  // NOLINTBEGIN(cppcoreguidelines-prefer-member-initializer)
  // Bankswitch type
  myBSLbl = new LabelWidget(this, font, "Bankswitch type");
  for(const auto& [name, desc] : Bankswitch::BSList)
    VarList::push_back(items, desc, name);
  myBSType = new PopUpWidget(this, font, items);
  wid.push_back(myBSType);

  // TV type
  myTVLbl = new LabelWidget(this, font, "TV type");
  items.clear();
  VarList::push_back(items, "Default", "DEFAULT");
  VarList::push_back(items, "Color", "COLOR");
  VarList::push_back(items, "B/W", "BW");
  myTVType = new PopUpWidget(this, font, items);
  wid.push_back(myTVType);

  // Settings of the two ports, side by side
  myLeftLbl  = new LabelWidget(this, font, "Left");
  myRightLbl = new LabelWidget(this, font, "Right");

  // Difficulties
  myDiffLbl = new LabelWidget(this, font, "Difficulty");
  items.clear();
  VarList::push_back(items, "Default", "DEFAULT");
  VarList::push_back(items, "A (Expert)", "A");
  VarList::push_back(items, "B (Novice)", "B");
  for(auto& port: myPorts)
  {
    port.difficulty = new PopUpWidget(this, font, items);
    wid.push_back(port.difficulty);
  }

  // Controllers
  myControllerLbl = new LabelWidget(this, font, "Controller");
  items.clear();
  VarList::push_back(items, "Default", "DEFAULT");
  VarList::push_back(items, "Auto-detect", "AUTO");
  using enum Controller::Type;
  for(const auto type: {Joystick, Paddles, PaddlesIAxis, PaddlesIAxDr, BoosterGrip,
      Driving, Keyboard, AmigaMouse, AtariMouse, TrakBall, AtariVox, SaveKey,
      Genesis, Joy2BPlus, KidVid, Lightgun, MindLink, QuadTari})
    VarList::push_back(items, Controller::getName(type), Controller::getPropName(type));
  for(auto& port: myPorts)
  {
    port.controller = new PopUpWidget(this, font, items, Cmd::ControllerChanged);
    wid.push_back(port.controller);
  }

  // Start console with buttons held down
  myHeldLbl = new LabelWidget(this, font, "Start with the following held down");
  myReleasedLbl = new LabelWidget(this, infofont,
                                  "(automatically released shortly after start)");

  // Start with controller directions/buttons held down
  createHoldWidgets(font, wid);

  // Start in debugger mode
  myDebug = new CheckboxWidget(this, font, "Start in Debugger mode");
#ifndef DEBUGGER_SUPPORT
  myDebug->setEnabled(false);
#endif
  wid.push_back(myDebug);

  // Add message concerning usage
  myInfo1 = new LabelWidget(this, infofont,
    "(*) These options are not saved, but apply to all");
  myInfo2 = new LabelWidget(this, infofont,
    "    further ROMs until selecting 'Defaults'.");

  // Add Defaults, OK and Cancel buttons
  addDefaultsOKCancelBGroup(wid, font, "Load ROM", "Cancel");

  addToFocusList(wid);

  setHelpAnchor("PowerOn");
  // NOLINTEND(cppcoreguidelines-prefer-member-initializer)
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
GlobalPropsDialog::HoldItems GlobalPropsDialog::holdItems(Controller::Type type,
                                                          Controller::Jack jack)
{
  switch(type)
  {
    using enum Controller::Type;
    case Joystick:
    case QuadTari:
      return { .upDown = true, .leftRight = true, .buttons = {"Fire"} };
    case BoosterGrip:
      return { .upDown = true, .leftRight = true,
               .buttons = {"Fire", "Booster", "Trigger"} };
    case Genesis:
      return { .upDown = true, .leftRight = true, .buttons = {"B", "C"} };
    case Joy2BPlus:
      return { .upDown = true, .leftRight = true, .buttons = {"B", "C", "3"} };
    case Driving:
      return { .leftRight = true, .buttons = {"Fire"} };
    case Paddles:
    case PaddlesIAxis:
    case PaddlesIAxDr:
      return { .buttons = {"Fire A", "Fire B"} };
    case Keyboard:
      return { .keypad = true };
    case AmigaMouse:
    case AtariMouse:
    case TrakBall:
    case Lightgun:
      // These always use the fire button of the left port
      if(jack == Controller::Jack::Left)
        return { .buttons = {"Fire"} };
      return {};
    default:
      return {};
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::createHoldWidgets(const GUI::Font& font, WidgetArray& wid)
{
  const auto check = [&](string_view label) {
    return new CheckboxWidget(this, font, label);
  };

  for(auto& port: myPorts)
  {
    port.holdLbl = new LabelWidget(this, font);
    port.holdLbl->setAutoResize(true);

    std::ranges::generate(port.dirs, [&] { return check(""); });
    std::ranges::generate(port.buttons, [&] { return check(""); });
    std::ranges::generate(port.keys, [&] { return check(""); });

    for(const int dir: {kUp, kLeft, kRight, kDown})
      wid.push_back(port.dirs[dir]);
    for(auto* button: port.buttons)
      wid.push_back(button);
    for(auto* key: port.keys)
      wid.push_back(key);
  }

  // Console Select/Reset
  myConsoleLbl = new LabelWidget(this, font, "Console");
  myHoldSelect = check(GUI::SELECT);
  myHoldReset  = check("Reset");
  wid.push_back(myHoldSelect);
  wid.push_back(myHoldReset);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::detectControllers()
{
  const FSNode node(instance().launcher().selectedRom());
  string md5 = instance().launcher().selectedRomMD5();
  Properties props;
  instance().propSet().getMD5(md5, props);

  ByteArray image;
  try
  {
    if(node.exists() && !node.isDirectory())
      image = instance().openROM(node, md5);
  }
  catch(const std::runtime_error&)
  {
    // Nothing to detect; a joystick is assumed below
    image.clear();
  }

  const bool swapPorts = props.get(PropType::Console_SwapPorts) == "YES";
  const auto detect = [&](Port& port, PropType prop, Controller::Jack jack) {
    port.detectedType = image.empty() ? Controller::Type::Joystick
      : ControllerDetector::detectType(image, Controller::Type::Unknown, jack,
                                       instance().settings());
    port.romType = Controller::getType(props.get(prop));
    if(port.romType == Controller::Type::Unknown)
      port.romType = port.detectedType;
  };
  using enum Controller::Jack;
  detect(myPorts[0], PropType::Controller_Left, !swapPorts ? Left : Right);
  detect(myPorts[1], PropType::Controller_Right, !swapPorts ? Right : Left);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Controller::Type GlobalPropsDialog::controllerType(const Port& port)
{
  const string& tag = port.controller->getSelectedTag().toString();
  if(tag == "DEFAULT")
    return port.romType;

  const Controller::Type type = Controller::getType(tag);
  return type != Controller::Type::Unknown ? type : port.detectedType;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::updateHoldWidgets()
{
  const auto show = [](CheckboxWidget* box, bool visible) {
    box->setVisible(visible);
    box->setEnabled(visible);
  };

  for(const auto jack: {Controller::Jack::Left, Controller::Jack::Right})
  {
    const Port& port = myPorts[std::to_underlying(jack)];
    const Controller::Type type = controllerType(port);
    const HoldItems items = holdItems(type, jack);

    port.holdLbl->setLabel(std::format("{} {}",
      jack == Controller::Jack::Left ? "Left" : "Right", Controller::getName(type)));

    show(port.dirs[kUp], items.upDown);
    show(port.dirs[kDown], items.upDown);
    show(port.dirs[kLeft], items.leftRight);
    show(port.dirs[kRight], items.leftRight);
    for(size_t i = 0; i < port.buttons.size(); ++i)
    {
      port.buttons[i]->setLabel(items.buttons[i]);
      // Fit the checkbox to its new label
      port.buttons[i]->refreshFont();
      show(port.buttons[i], !items.buttons[i].empty());
    }
    for(auto* key: port.keys)
      show(key, items.keypad);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::loadHoldState(const Port& port, string_view codes)
{
  const auto load = [&](const auto& boxes, string_view boxCodes) {
    for(size_t i = 0; i < boxes.size(); ++i)
      boxes[i]->setState(BSPF::containsIgnoreCase(codes, boxCodes.substr(i, 1)));
  };
  load(port.dirs, DIR_CODES);
  load(port.buttons, BUTTON_CODES);
  load(port.keys, KEY_CODES);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string GlobalPropsDialog::holdState(Controller::Jack jack) const
{
  const Port& port = myPorts[std::to_underlying(jack)];
  string codes;

  // Leave out what the current controller doesn't have
  const auto save = [&](const auto& boxes, string_view boxCodes) {
    for(size_t i = 0; i < boxes.size(); ++i)
      if(boxes[i]->isVisible() && boxes[i]->getState())
        codes += boxCodes[i];
  };
  save(port.dirs, DIR_CODES);
  save(port.buttons, BUTTON_CODES);
  save(port.keys, KEY_CODES);

  return codes;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<GUI::Layout> GlobalPropsDialog::portLayout(const Port& port,
                                                      const HoldItems& items) const
{
  using GUI::BoxLayout;
  using GUI::GridLayout;
  using GUI::centeredItem;
  using GUI::anchoredItem;
  using Dir = BoxLayout::Dir;

  const int VGAP = Dialog::vGap();

  // The directions form a cross and the keys a keypad; every box is one
  // standard gap from its neighbours, so both follow the font
  const int rows = items.keypad ? 4 : items.upDown ? 3 : items.leftRight ? 1 : 0;
  auto grid = std::make_unique<GridLayout>(3, rows, VGAP, VGAP);
  for(int col = 0; col < 3; ++col)
    grid->columnAuto(col);
  for(int row = 0; row < rows; ++row)
    grid->rowAuto(row);

  if(items.keypad)
    for(int i = 0; i < I32(port.keys.size()); ++i)
      grid->place(i % 3, i / 3, anchoredItem(port.keys[i]));
  if(items.leftRight)
  {
    grid->place(0, rows / 2, anchoredItem(port.dirs[kLeft]));
    grid->place(2, rows / 2, anchoredItem(port.dirs[kRight]));
  }
  if(items.upDown)
  {
    grid->place(1, 0, anchoredItem(port.dirs[kUp]));
    grid->place(1, 2, anchoredItem(port.dirs[kDown]));
  }

  // The buttons are beside the cross, one per row
  auto buttons = std::make_unique<BoxLayout>(Dir::Vertical, VGAP);
  for(size_t i = 0; i < port.buttons.size(); ++i)
    if(!items.buttons[i].empty())
      buttons->addAuto(anchoredItem(port.buttons[i]));
  const bool hasButtons = !items.buttons[0].empty();

  // Center all of it in the column, below its heading
  auto content = std::make_unique<BoxLayout>(Dir::Horizontal);
  content->addStretchSpace();
  if(rows > 0)
    content->addAuto(std::move(grid));
  if(rows > 0 && hasButtons)
    content->addSpace(Dialog::fontWidth() * 2);
  if(hasButtons)
    content->addAuto(std::move(buttons));
  content->addStretchSpace();

  auto column = std::make_unique<BoxLayout>(Dir::Vertical, VGAP);
  column->addAuto(centeredItem(port.holdLbl));
  column->addAuto(std::move(content));

  return column;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<GUI::Layout> GlobalPropsDialog::consoleLayout()
{
  using GUI::BoxLayout;
  using GUI::centeredItem;
  using GUI::anchoredItem;
  using Dir = BoxLayout::Dir;

  const int VGAP = Dialog::vGap();

  auto stack = std::make_unique<BoxLayout>(Dir::Vertical, VGAP);
  stack->addAuto(anchoredItem(myHoldSelect));
  stack->addAuto(anchoredItem(myHoldReset));

  // Centered in the column, like the controllers beside it
  auto stackRow = std::make_unique<BoxLayout>(Dir::Horizontal);
  stackRow->addStretchSpace();
  stackRow->addAuto(std::move(stack));
  stackRow->addStretchSpace();

  auto column = std::make_unique<BoxLayout>(Dir::Vertical, VGAP);
  column->addAuto(centeredItem(myConsoleLbl));
  column->addAuto(std::move(stackRow));

  return column;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<GUI::Layout> GlobalPropsDialog::holdLayout()
{
  using GUI::BoxLayout;
  using Dir = BoxLayout::Dir;

  // Each group is as wide as its content, and the rest of the width goes around them
  auto row = std::make_unique<BoxLayout>(Dir::Horizontal);
  row->addStretchSpace();
  for(const auto jack: {Controller::Jack::Left, Controller::Jack::Right})
  {
    const Port& port = myPorts[std::to_underlying(jack)];
    row->addAuto(portLayout(port, holdItems(controllerType(port), jack)));
    row->addStretchSpace(2);
  }
  row->addAuto(consoleLayout());
  row->addStretchSpace();

  return row;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::layout()
{
  using GUI::BoxLayout;
  using GUI::GridLayout;
  using GUI::anchoredItem;
  using GUI::labeledRow;
  using Dir = BoxLayout::Dir;

  const int buttonHeight = Dialog::buttonHeight(),
            VBORDER      = Dialog::vBorder(),
            HBORDER      = Dialog::hBorder(),
            VGAP         = Dialog::vGap();

  // All pop-ups share one label column, and all but one also share one value-box
  // width, so their boxes line up (the bankswitch list has far longer entries
  // and fills its row)
  GUI::alignLabels({{myBSLbl}, {myTVLbl}, {myDiffLbl}, {myControllerLbl}});
  GUI::alignPopUps({myTVType, myPorts[0].difficulty, myPorts[1].difficulty,
                    myPorts[0].controller, myPorts[1].controller});

  // The settings of the two ports, side by side
  enum Col: uInt8 { LABEL, LEFT, GAP, RIGHT, COLS };
  enum Row: uInt8 { HEADING, DIFFICULTY, CONTROLLER, ROWS };

  auto ports = std::make_unique<GridLayout>(COLS, ROWS, 0, VGAP);
  ports->columnAuto(LABEL).columnAuto(LEFT)
        .columnFixed(GAP, Dialog::fontWidth()).columnAuto(RIGHT);
  for(int r = 0; r < ROWS; ++r)
    ports->rowAuto(r);
  ports->place(LEFT,  HEADING, anchoredItem(myLeftLbl));
  ports->place(RIGHT, HEADING, anchoredItem(myRightLbl));
  ports->place(LABEL, DIFFICULTY, anchoredItem(myDiffLbl));
  ports->place(LEFT,  DIFFICULTY, anchoredItem(myPorts[0].difficulty));
  ports->place(RIGHT, DIFFICULTY, anchoredItem(myPorts[1].difficulty));
  ports->place(LABEL, CONTROLLER, anchoredItem(myControllerLbl));
  ports->place(LEFT,  CONTROLLER, anchoredItem(myPorts[0].controller));
  ports->place(RIGHT, CONTROLLER, anchoredItem(myPorts[1].controller));

  // Leave room for the tallest controller, so the dialog never changes its size
  const int holdHeight = I32(portLayout(myPorts[0],
    holdItems(Controller::Type::Keyboard, Controller::Jack::Left))->naturalSize().h);

  auto root = std::make_unique<BoxLayout>(Dir::Vertical, 0, HBORDER, VBORDER);
  root->addAuto(labeledRow(myBSLbl, myBSType, 0, 0, true));
  root->addSpace(VGAP);
  root->addAuto(labeledRow(myTVLbl, myTVType));
  root->addSpace(VGAP * 2);
  root->addAuto(std::move(ports));
  root->addSpace(VGAP * 2);
  root->addAuto(anchoredItem(myHeldLbl));
  root->addAuto(anchoredItem(myReleasedLbl));
  root->addSpace(VGAP);
  root->addFixed(holdLayout(), holdHeight);
  root->addSpace(VGAP * 2);
  root->addAuto(anchoredItem(myDebug));
  root->addSpace(VGAP * 2);
  root->addAuto(anchoredItem(myInfo1));
  root->addAuto(anchoredItem(myInfo2));

  // The dialog is as large as its content asks to be, and at least wide enough
  // for the button row below it (which the content knows nothing about)
  const Common::Size natural = root->naturalSize();

  _w = std::max(I32(natural.w), Dialog::buttonGroupWidth());
  _h = _th + I32(natural.h) + buttonHeight + VBORDER;

  root->doLayout(0, _th, _w, _h - _th);

  // Standard button group (Defaults / Load ROM / Cancel) along the bottom edge
  layoutButtonGroup();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::loadConfig()
{
  const Settings& settings = instance().settings();

  myBSType->setSelected(settings.getString("bs"), "AUTO");
  myTVType->setSelected(settings.getString("tv"), "DEFAULT");
  myPorts[0].difficulty->setSelected(settings.getString("ld"), "DEFAULT");
  myPorts[1].difficulty->setSelected(settings.getString("rd"), "DEFAULT");

  // 'bc' sets both controllers, and overrides the individual ones
  const string& bc = settings.getString("bc");
  const auto loadController = [&](const Port& port, string_view key) {
    const string& name = bc.empty() ? settings.getString(key) : bc;
    port.controller->setSelected(name.empty() ? "DEFAULT"
      : Controller::getPropName(Controller::getType(name)), "DEFAULT");
  };
  loadController(myPorts[0], "lc");
  loadController(myPorts[1], "rc");

  loadHoldState(myPorts[0], settings.getString("holdjoy0"));
  loadHoldState(myPorts[1], settings.getString("holdjoy1"));

  myHoldSelect->setState(settings.getBool("holdselect"));
  myHoldReset->setState(settings.getBool("holdreset"));
  myDebug->setState(settings.getBool("debug"));

  detectControllers();
  updateHoldWidgets();
  layout();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::saveConfig()
{
  Settings& settings = instance().settings();

  // The default means the option isn't set at all
  const auto save = [&](string_view key, const PopUpWidget* popup,
                        string_view defaultTag) {
    const string& tag = popup->getSelectedTag().toString();
    settings.setValue(key, tag == defaultTag ? "" : tag);
  };
  save("bs", myBSType, "AUTO");
  save("tv", myTVType, "DEFAULT");
  save("ld", myPorts[0].difficulty, "DEFAULT");
  save("rd", myPorts[1].difficulty, "DEFAULT");
  save("lc", myPorts[0].controller, "DEFAULT");
  save("rc", myPorts[1].controller, "DEFAULT");
  settings.setValue("bc", "");

  settings.setValue("holdjoy0", holdState(Controller::Jack::Left));
  settings.setValue("holdjoy1", holdState(Controller::Jack::Right));

  settings.setValue("holdselect", myHoldSelect->getState());
  settings.setValue("holdreset", myHoldReset->getState());

  settings.setValue("debug", myDebug->getState());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::setDefaults()
{
  myBSType->setSelected("AUTO");
  myTVType->setSelected("DEFAULT");

  for(const auto& port: myPorts)
  {
    port.difficulty->setSelected("DEFAULT");
    port.controller->setSelected("DEFAULT");
    loadHoldState(port, "");
  }

  myHoldSelect->setState(false);
  myHoldReset->setState(false);

  myDebug->setState(false);

  updateHoldWidgets();
  relayout();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void GlobalPropsDialog::handleCommand(CommandSender* sender, GuiCmd::Code cmd,
                                      int data, int id)
{
  switch(cmd)
  {
    case GuiObject::Cmd::OK:
      saveConfig();
      close();
      // Inform parent to load the ROM
      sendCommand(LauncherDialog::Cmd::LoadROM, 0, 0);
      break;

    case GuiObject::Cmd::Defaults:
      setDefaults();
      saveConfig();
      break;

    case Cmd::ControllerChanged:
      updateHoldWidgets();
      relayout();
      break;

    default:
      Dialog::handleCommand(sender, cmd, data, 0);
      break;
  }
}
