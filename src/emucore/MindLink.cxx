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

#include "Event.hxx"
#include "MindLink.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
MindLink::MindLink(Jack jack, const Event& event, const System& system)
  : Controller(jack, event, system, Controller::Type::MindLink),
    myLeftEvent{jack == Jack::Left ? Event::LeftJoystickLeft : Event::RightJoystickLeft},
    myRightEvent{jack == Jack::Left ? Event::LeftJoystickRight : Event::RightJoystickRight},
    myFireEvent{jack == Jack::Left ? Event::LeftJoystickFire : Event::RightJoystickFire}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void MindLink::update()
{
  setPin(DigitalPin::One, true);
  setPin(DigitalPin::Two, true);
  setPin(DigitalPin::Three, true);
  setPin(DigitalPin::Four, true);

  // Recover the position from the last value sent; a trigger resets it
  const bool lastWasP1 = myMindlinkPos >= P1_BASE;
  int pos = myMindlinkPos == P1_TRIGGER ? 0
    : I32(myMindlinkPos) - I32(lastWasP1 ? P1_BASE : P2_BASE);

  // Trigger for start, calibration and reverse (NOT existing in original hardware!)
  bool trigger = myEvent.get(myFireEvent) != 0;

  if(myEvent.get(myLeftEvent))
    pos -= DIGITAL_STEP;
  if(myEvent.get(myRightEvent))
    pos += DIGITAL_STEP;

  if(myMouseEnabled)
  {
    pos += myEvent.get(Event::MouseAxisXMove) * MOUSE_SENSITIVITY;
    trigger |= myEvent.get(Event::MouseButtonLeftValue) ||
               myEvent.get(Event::MouseButtonRightValue);
  }
  pos = BSPF::clamp(pos, 0, MAX_POS);

  // Games ignore the range of the inactive player, so alternate between both
  if(lastWasP1)
    myMindlinkPos = trigger ? P2_TRIGGER : P2_BASE + U32(pos);
  else
    myMindlinkPos = trigger ? P1_TRIGGER : P1_BASE + U32(pos);

//#ifdef DEBUG_BUILD
//  cerr << std::hex << myMindlinkPos << '\n';
//#endif

  myMindlinkShift = 1; // start transfer with least significant bit
  nextMindlinkBit();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void MindLink::nextMindlinkBit()
{
  if(getPin(DigitalPin::One))
  {
    setPin(DigitalPin::Three, false);
    setPin(DigitalPin::Four, false);
    if(myMindlinkPos & myMindlinkShift)
      setPin(DigitalPin::Four, true);
    myMindlinkShift <<= 1U; // next bit
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool MindLink::save(Serializer& out) const
{
  out.putInt(myMindlinkPos);
  out.putInt(myMindlinkShift);

  return Controller::save(out);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool MindLink::load(Serializer& in)
{
  myMindlinkPos = in.getInt();
  myMindlinkShift = in.getInt();

  return Controller::load(in);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool MindLink::setMouseControl(
    Controller::Type xtype, int xid, Controller::Type ytype, int yid)
{
  // Currently, the mindlink takes full control of the mouse, but only ever
  // uses the x-axis, and both mouse buttons for the single mindlink button
  // As well, there's no separate setting for x and y axis, so any
  // combination of Controller and id is valid
  myMouseEnabled = (xtype == myType || ytype == myType) &&
                   (xid != -1 || yid != -1);
  return true;
}

