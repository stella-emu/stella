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

#include <cassert>

#include "System.hxx"
#include "Control.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Controller::Controller(Jack jack, const Event& event, const System& system,
                       Type type)
  : myJack{jack},
    myEvent{event},
    mySystem{system},
    myType{type}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 Controller::read()
{
  return (U32(read(DigitalPin::One))   << 0U) |
         (U32(read(DigitalPin::Two))   << 1U) |
         (U32(read(DigitalPin::Three)) << 2U) |
         (U32(read(DigitalPin::Four))  << 3U);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Controller::read(DigitalPin pin)
{
  const auto& events = myDigitalPinEvent[std::to_underlying(pin)];

  // An event-bound pin reflects the input's value at the current position
  // within the input window, so it can change mid-window just as the user's
  // input did.  A pin may be bound to several events (e.g. a fire button the
  // mouse buttons also trigger); it reads as pressed (active low) when any is
  // active.  When nothing transitioned this window the value is constant and
  // equals the cached pin state.
  if(events[0] != Event::NoType && myEvent.hasTransitions())
  {
    const uInt64 pos = currentInputPos();
    // Active low: read as pressed (false) when any bound event is active.
    return std::ranges::none_of(events, [&](const Event::Type event) {
      return event != Event::NoType && myEvent.get(event, pos) != 0;
    });
  }

  return getPin(pin);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt64 Controller::currentInputPos() const
{
  return myEvent.windowPosition(mySystem.cycles());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
AnalogReadout::Connection Controller::read(AnalogPin pin)
{
  return getPin(pin);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Controller::save(Serializer& out) const
{
  try
  {
    // Output the digital pins
    out.putBool(getPin(DigitalPin::One));
    out.putBool(getPin(DigitalPin::Two));
    out.putBool(getPin(DigitalPin::Three));
    out.putBool(getPin(DigitalPin::Four));
    out.putBool(getPin(DigitalPin::Six));

    // Output the analog pins
    getPin(AnalogPin::Five).save(out);
    getPin(AnalogPin::Nine).save(out);

    // Output the auto fire counters
    out.putInt(myFireDelay);
    out.putInt(myFireDelayP1);
  }
  catch(...)
  {
    cerr << "ERROR: Controller::save() exception\n";
    return false;
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Controller::load(Serializer& in)
{
  try
  {
    // Input the digital pins
    setPin(DigitalPin::One,   in.getBool());
    setPin(DigitalPin::Two,   in.getBool());
    setPin(DigitalPin::Three, in.getBool());
    setPin(DigitalPin::Four,  in.getBool());
    setPin(DigitalPin::Six,   in.getBool());

    // Input the analog pins
    AnalogReadout::Connection conn;
    conn.load(in);
    setPin(AnalogPin::Five, conn);
    conn.load(in);
    setPin(AnalogPin::Nine, conn);

    // Input the auto fire counters
    myFireDelay = I32(in.getInt());
    myFireDelayP1 = I32(in.getInt());
  }
  catch(...)
  {
    cerr << "ERROR: Controller::load() exception\n";
    return false;
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Controller::saveSection(Serializer& out, const Controller& controller)
{
  out.putByte(std::to_underlying(controller.type()));

  // The size goes in front of the state, once the state has been written
  const size_t sizePos = out.position();
  out.putInt(0);
  if(!controller.save(out))
    return false;

  const size_t end = out.position();
  out.setPosition(sizePos);
  out.putInt(static_cast<uInt32>(end - sizePos - sizeof(uInt32)));
  out.setPosition(end);

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Controller::loadSection(Serializer& in, Controller& controller, bool& skipped)
{
  const auto type = Type{in.getByte()};
  const size_t size = in.getInt();
  const size_t start = in.position();
  if(start + size > in.size())
    return false;

  if(type != controller.type())
  {
    in.setPosition(start + size);
    skipped = true;
    return true;
  }

  return controller.load(in) && in.position() == start + size;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string_view Controller::getName(const Type type)
{
  assert(static_cast<std::size_t>(type) < CONTROLLER_INFO.size());
  return CONTROLLER_INFO[std::to_underlying(type)].name;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string_view Controller::getPropName(const Type type)
{
  assert(static_cast<std::size_t>(type) < CONTROLLER_INFO.size());
  return CONTROLLER_INFO[std::to_underlying(type)].propName;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Controller::Type Controller::getType(string_view propName)
{
  // NOLINTNEXTLINE(readability-qualified-auto)
  const auto it = std::ranges::find_if(CONTROLLER_INFO,
      [&](const auto& info) { return BSPF::equalsIgnoreCase(propName, info.propName); });
  if(it != CONTROLLER_INFO.end())
    return Type{U8(std::distance(CONTROLLER_INFO.begin(), it))};

  // special case
  if(BSPF::equalsIgnoreCase(propName, "KEYPAD"))
    return Type::Keyboard;

  return Type::Unknown;
}

