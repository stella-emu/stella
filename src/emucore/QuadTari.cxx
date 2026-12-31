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
#include "EventHandler.hxx"
#include "Console.hxx"
#include "System.hxx"
#include "TIA.hxx"
#include "FrameBuffer.hxx"
#include "ControllerDetector.hxx"
#include "Cart.hxx"
#include "AtariVox.hxx"
#include "Driving.hxx"
#include "Joystick.hxx"
#include "Paddles.hxx"
#include "SaveKey.hxx"
#include "QuadTari.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
QuadTari::QuadTari(Jack jack, const OSystem& osystem, const System& system,
                   const Properties& properties, Cartridge& cart)
  : Controller(jack, osystem.eventHandler().event(), system,
               Controller::Type::QuadTari),
    myOSystem{osystem},
    myProperties{properties}
{
  string first, second;

  if(jack == Controller::Jack::Left)
  {
    first = properties.get(PropType::Controller_Left1);
    second = properties.get(PropType::Controller_Left2);
  }
  else
  {
    first = properties.get(PropType::Controller_Right1);
    second = properties.get(PropType::Controller_Right2);
  }
  Controller::Type firstType = Controller::getType(first),
                   secondType = Controller::getType(second);

  // Autodetect QuadTari controllers:
  // This will detect the same controller for 1st and 2nd controller
  const ByteSpan image = cart.getImage();
  if(!image.empty() &&
     (firstType == Controller::Type::Unknown || secondType == Controller::Type::Unknown))
  {
    const Controller::Type autodetected =
      ControllerDetector::detectType(image, Controller::Type::Unknown,
                                     jack, myOSystem.settings(), true);

    if(firstType == Controller::Type::Unknown)  firstType = autodetected;
    if(secondType == Controller::Type::Unknown) secondType = autodetected;
  }

  myFirstController = addController(firstType, false);
  mySecondController = addController(secondType, true);

  // QuadTari auto detection setting
  setPin(AnalogPin::Nine, AnalogReadout::connectToVcc());
  setPin(AnalogPin::Five, AnalogReadout::connectToGround());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<Controller> QuadTari::addController(Controller::Type type, bool second)
{
  const Controller::onMessageCallback callback = [&os = myOSystem]
    (string_view msg) {
      const bool devSettings = os.settings().getBool("dev.settings");
      if(os.settings().getBool(devSettings ? "dev.extaccess" : "plr.extaccess"))
        os.frameBuffer().showTextMessage(msg);
    };

  switch(type)
  {
    case Controller::Type::Paddles:
    {
      // Check if we should swap the paddles plugged into a jack
      const bool swapPaddles = myProperties.get(PropType::Controller_SwapPaddles) == "YES";

      return std::make_unique<Paddles>(myJack, myEvent, mySystem, swapPaddles,
                                  false, false, second);
    }
    case Controller::Type::Driving:
      return std::make_unique<Driving>(myJack, myEvent, mySystem, second);

    case Controller::Type::AtariVox:
    {
      return std::make_unique<AtariVox>(myJack, myEvent, myOSystem, mySystem,
                                   myOSystem.settings().getString("avoxport"),
                                   SaveKey::eepromFile(myOSystem.nvramDir()),
                                   callback); // no alternative mapping here
    }
    case Controller::Type::SaveKey:
    {
      return std::make_unique<SaveKey>(myJack, myEvent, mySystem,
                                  SaveKey::eepromFile(myOSystem.nvramDir()),
                                  callback); // no alternative mapping here
    }
    default:
      // fall back to good old Joystick
      return std::make_unique<Joystick>(myJack, myEvent, mySystem, second);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool QuadTari::isFirst() const
{
  constexpr int MIN_CYCLES = 76; // minimal cycles required for stable input switch (just to be safe)

  if(mySystem.tia().dumpPortsCycles() < MIN_CYCLES)
    // Pseudo-random controller if read too soon after dump ports changed; based
    // on the cycle, so that reads of the debugger don't disturb the emulation
    return (U32(mySystem.cycles()) * 2654435761U) >> 31U;
  else
    // If bit 7 of VBlank is not set, read first, else second controller
    return !(mySystem.tia().registerValue(VBLANK) & 0x80U);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool QuadTari::read(DigitalPin pin)
{
  // We need to override the Controller::read() method, since the QuadTari
  // can switch the controller multiple times per frame
  // (we can't just read 60 times per second in the ::update() method)

  if(isFirst())
    return myFirstController->read(pin);
  else
    return mySecondController->read(pin);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void QuadTari::write(DigitalPin pin, bool value)
{
  if(isFirst())
    myFirstController->write(pin, value);
  else
    mySecondController->write(pin, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void QuadTari::update()
{
  myFirstController->update();
  mySecondController->update();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void QuadTari::reset()
{
  myFirstController->reset();
  mySecondController->reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void QuadTari::close()
{
  myFirstController->close();
  mySecondController->close();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool QuadTari::save(Serializer& out) const
{
  try
  {
    return Controller::save(out) &&
           Controller::saveSection(out, *myFirstController) &&
           Controller::saveSection(out, *mySecondController);
  }
  catch(...)
  {
    cerr << "ERROR: QuadTari::save\n";
    return false;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool QuadTari::load(Serializer& in)
{
  try
  {
    bool skipped = false;
    return Controller::load(in) &&
           Controller::loadSection(in, *myFirstController, skipped) &&
           Controller::loadSection(in, *mySecondController, skipped);
  }
  catch(...)
  {
    cerr << "ERROR: QuadTari::load\n";
    return false;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string QuadTari::name() const
{
  return std::format("QT({}/{})", myFirstController->name(),
                     mySecondController->name());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool QuadTari::usesMouse() const
{
  // For now, use mouse for first controller only
  return myFirstController->usesMouse();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool QuadTari::setMouseControl(
    Controller::Type xtype, int xid, Controller::Type ytype, int yid)
{
  // Use mouse for first controller only
  if(xtype == Controller::Type::QuadTari && ytype == Controller::Type::QuadTari)
    return myFirstController->setMouseControl(myFirstController->type(), xid,
                                              myFirstController->type(), yid);
  else
    // required for creating the MouseControl mode list
    return myFirstController->setMouseControl(xtype, xid, ytype, yid);
}
