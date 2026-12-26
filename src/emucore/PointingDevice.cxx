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

#include <cmath>
#include <climits>

#include "Control.hxx"
#include "Event.hxx"
#include "System.hxx"

#include "PointingDevice.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PointingDevice::PointingDevice(Jack jack, const Event& event,
                               const System& system, Controller::Type type,
                               float sensitivity)
  : Controller(jack, event, system, type),
    mySensitivity{sensitivity}
{
  // The code in ::read() is set up to always return IOPortA values in
  // the lower 4 bits data value
  // As such, the jack type (left or right) isn't necessary here
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 PointingDevice::read()
{
  // The gray-code pins are sampled cycle-accurately on every SWCHA read, from an
  // evenly-spaced pulse train synthesized in update(), not from the Event schedule

  // Elapsed CPU cycles since the start of the current input window; this is
  // the controller's only notion of time, just as a real quadrature encoder
  // emits transitions purely as a function of elapsed time
  const int elapsed = I32(mySystem.cycles() - myWindowStartCycle);

  // Loop over all missed changes
  while(myCycleCountH < elapsed)
  {
    if(myTrackBallLeft) --myCountH;
    else                ++myCountH;

    // Define cycle of next change
    myCycleCountH += myTrackBallCyclesH;
  }

  // Loop over all missed changes
  while(myCycleCountV < elapsed)
  {
    if(myTrackBallDown) ++myCountV;
    else                --myCountV;

    // Define cycle of next change
    myCycleCountV += myTrackBallCyclesV;
  }

  myCountH &= 0b11U;
  myCountV &= 0b11U;

  const uInt8 portA = ioPortA(myCountH, myCountV, myTrackBallLeft, myTrackBallDown);

  setPin(DigitalPin::One,   portA & 0b0001U);
  setPin(DigitalPin::Two,   portA & 0b0010U);
  setPin(DigitalPin::Three, portA & 0b0100U);
  setPin(DigitalPin::Four,  portA & 0b1000U);

  return portA;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PointingDevice::update()
{
  // Snapshot the input-window boundary on the system (CPU) clock.  Done before
  // the mouse-enabled check so elapsed time in read() is always measured
  // against the current window, never a stale reference
  const uInt64 cycles = mySystem.cycles();
  const uInt64 cyclesLastWindow = cycles - myWindowStartCycle;
  myWindowStartCycle = cycles;

  // The fire button is driven by the joystick/keyboard fire event whether or
  // not the mouse emulates motion, so it works even when the mouse isn't mapped
  // to this controller; when the mouse is enabled, both mouse buttons also
  // trigger it.  Binding the pin (rather than a static setPin) lets the button
  // change within the input window like the other controllers
  std::array<Event::Type, MAX_PIN_EVENTS> fire{Event::LeftJoystickFire};
  auto n = 1UZ;
  if(myMouseEnabled)
  {
    fire[n++] = Event::MouseButtonLeftValue;
    fire[n++] = Event::MouseButtonRightValue;
  }
  updateFireButton(DigitalPin::Six, myFireDelay, {fire.data(), n});

  if(!myMouseEnabled)
    return;

  // Update horizontal direction
  updateDirection( myEvent.get(Event::MouseAxisXMove), cyclesLastWindow,
      myHCounterRemainder, myTrackBallLeft, myTrackBallCyclesH,
      myCycleCountH, myFirstOffsetH);

  // Update vertical direction
  updateDirection(-myEvent.get(Event::MouseAxisYMove), cyclesLastWindow,
      myVCounterRemainder, myTrackBallDown, myTrackBallCyclesV,
      myCycleCountV, myFirstOffsetV);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PointingDevice::save(Serializer& out) const
{
  out.putDouble(myHCounterRemainder);
  out.putDouble(myVCounterRemainder);
  out.putInt(myTrackBallCyclesH);
  out.putInt(myTrackBallCyclesV);
  out.putBool(myTrackBallLeft);
  out.putBool(myTrackBallDown);
  out.putByte(myCountH);
  out.putByte(myCountV);
  out.putInt(myCycleCountH);
  out.putInt(myCycleCountV);
  out.putLong(myWindowStartCycle);
  out.putInt(myFirstOffsetH);
  out.putInt(myFirstOffsetV);

  return Controller::save(out);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PointingDevice::load(Serializer& in)
{
  myHCounterRemainder = FLT(in.getDouble());
  myVCounterRemainder = FLT(in.getDouble());
  // read() steps by these, so they must stay positive
  myTrackBallCyclesH = std::max(I32(in.getInt()), 1);
  myTrackBallCyclesV = std::max(I32(in.getInt()), 1);
  myTrackBallLeft = in.getBool();
  myTrackBallDown = in.getBool();
  myCountH = in.getByte();
  myCountV = in.getByte();
  myCycleCountH = I32(in.getInt());
  myCycleCountV = I32(in.getInt());
  myWindowStartCycle = in.getLong();
  myFirstOffsetH = I32(in.getInt());
  myFirstOffsetV = I32(in.getInt());

  return Controller::load(in);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PointingDevice::setMouseControl(
    Controller::Type xtype, int xid, Controller::Type ytype, int yid)
{
  // Currently, the various trakball controllers take full control of the
  // mouse, and use both mouse buttons for the single fire button
  // As well, there's no separate setting for x and y axis, so any
  // combination of Controller and id is valid
  myMouseEnabled = (xtype == myType || ytype == myType) &&
                   (xid != -1 || yid != -1);
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PointingDevice::setSensitivity(int sensitivity)
{
  BSPF::clamp(sensitivity, MIN_SENSE, MAX_SENSE, (MIN_SENSE + MAX_SENSE) / 2);
  TB_SENSITIVITY = sensitivity / 10.F;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PointingDevice::updateDirection(int counter, uInt64 cyclesLastWindow,
    float& counterRemainder, bool& trackBallDir, int& trackBallCycles,
    int& cycleCount, int& firstOffset)
{
  // Apply sensitivity and calculate remainder
  const float fTrackBallCount = counter * mySensitivity * TB_SENSITIVITY + counterRemainder;
  int trackBallCount = I32(std::lround(fTrackBallCount));
  counterRemainder = fTrackBallCount - trackBallCount;

  if(trackBallCount)
  {
    trackBallDir = (trackBallCount > 0);
    trackBallCount = abs(trackBallCount);

    // Spread this window's movement evenly across the (estimated) length of an
    // input window, measured in CPU cycles instead of scanlines
    trackBallCycles = I32(cyclesLastWindow) / trackBallCount;

    // Set lower limit in case of (unrealistic) ultra fast mouse movements
    if(trackBallCycles == 0)
      trackBallCycles = 1;

    // Define cycle offset of first change
    cycleCount = U32(trackBallCycles * firstOffset) >> 12U;
  }
  else
  {
    // Prevent any change
    cycleCount = INT_MAX;

    // Define offset factor for first change, move randomly forward by up to 1/8th
    firstOffset = (((U32(firstOffset) << 3U) + mySystem.randGenerator().next() %
                  (1U << 12U)) >> 3U) & ((1U << 12U) - 1U);
  }
}
