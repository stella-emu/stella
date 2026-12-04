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

#include "MT24LC256.hxx"
#include "OSystem.hxx"
#include "Settings.hxx"
#include "Serializer.hxx"
#include "SpeakJetSerial.hxx"
#include "SpeakJetStream.hxx"
#include "System.hxx"
#include "AtariVox.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
AtariVox::AtariVox(Jack jack, const Event& event, const OSystem& osystem,
                   const System& system, const string& portname,
                   const FSNode& eepromfile, const onMessageCallback& callback)
  : Controller(jack, event, system, Controller::Type::AtariVox),
    myEEPROM{std::make_unique<MT24LC256>(eepromfile, system, callback)}
{
  // Talk to a real AtariVox only when it is chosen and the configured port opens
  string deadPort;

  if(!portname.empty() &&
     osystem.settings().getString("avoxmode") == "device")
  {
    auto serial = std::make_unique<SpeakJetSerial>(portname);

    if(serial->isOpen())
      myBackend = std::move(serial);
    else
      // Tried and failed, so say which port in about(); choosing emulation
      // outright is not a failure and gets no such note
      deadPort = portname;
  }

  if(myBackend == nullptr)
    myBackend = std::make_unique<SpeakJetStream>(osystem, system, deadPort);

  setPin(DigitalPin::One, true);
  setPin(DigitalPin::Two, true);
  setPin(DigitalPin::Three, true);
  setPin(DigitalPin::Four, true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
AtariVox::~AtariVox() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool AtariVox::read(DigitalPin pin)
{
  // The EEPROM needs each read at its actual time, not once a frame in
  // update(), so Controller::read() is overridden
  switch(pin)
  {
    // Pin 2: SpeakJet READY
    //        READY signal is sent directly to pin 2
    case DigitalPin::Two:
      return setPin(pin, myBackend->ready());

    // Pin 3: EEPROM SDA
    //        input data from the 24LC256 EEPROM using the I2C protocol
    case DigitalPin::Three:
      return setPin(pin, myEEPROM->readSDA());

    default:
      return Controller::read(pin);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::write(DigitalPin pin, bool value)
{
  // Change the pin state based on value
  switch(pin)
  {
    // Pin 1: SpeakJet DATA
    //        output serial data to the speakjet
    case DigitalPin::One:
      // Take the bit samples due at the old level before the pin changes
      clockDataIn(value);
      setPin(pin, value);
      break;

    // Pin 3: EEPROM SDA
    //        output data to the 24LC256 EEPROM using the I2C protocol
    case DigitalPin::Three:
      setPin(pin, value);
      myEEPROM->writeSDA(value);
      break;

    // Pin 4: EEPROM SCL
    //        output clock data to the 24LC256 EEPROM using the I2C protocol
    case DigitalPin::Four:
      setPin(pin, value);
      myEEPROM->writeSCL(value);
      break;

    default:
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::clockDataIn(bool value)
{
  const uInt64 cycle = mySystem.cycles();
  runReceiver(cycle);

  // Any falling edge starts a byte, however short the low; the SaveKey
  // routines' I2C writes pulse this pin low, and the chip sees those too
  if(myRxBit == 0 && !value && getPin(DigitalPin::One))
  {
    myRxBit = 1;
    myRxData = 0;
    myRxStartCycle = cycle;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::runReceiver(uInt64 cycle)
{
  // The cycle count goes back on a reset or a state load
  if(cycle < myRxStartCycle)
    myRxBit = 0;

  const bool level = getPin(DigitalPin::One);
  while(myRxBit != 0 &&
        myRxStartCycle + SAMPLE_CYCLES + U64(BIT_CYCLES) * myRxBit <= cycle)
  {
    if(myRxBit == 9)
    {
      myRxBit = 0;
      break;
    }
    myRxData |= U32(level) << (myRxBit - 1U);

    // The chip acts on a byte whatever its stop bit, so it goes out now;
    // speech sent during autodetection would be heard twice on a real AtariVox
    if(myRxBit == 8 && !mySystem.autodetectMode())
      myBackend->write(U8(myRxData));
    ++myRxBit;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::update()
{
  // A byte whose last bits needed no write is finished here
  runReceiver(mySystem.cycles());
  myBackend->update();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::reset()
{
  // Drop any partially received byte, so it can't be completed after the reset
  myRxBit = 0;
  myRxData = 0;
  myRxStartCycle = 0;
  // SpeakJetBackend::reset(), not unique_ptr::reset()
  (*myBackend).reset();
  myEEPROM->systemReset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::close()
{
  myEEPROM.reset();
  myBackend->close();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void AtariVox::eraseCurrent()
{
  myEEPROM->eraseCurrent();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool AtariVox::isPageUsed(uInt32 page) const
{
  return myEEPROM->isPageUsed(page);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string AtariVox::about(bool swappedPorts) const
{
  return Controller::about(swappedPorts) + myBackend->about();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool AtariVox::save(Serializer& out) const
{
  if(!(Controller::save(out) && myEEPROM->save(out))) return false;
  try
  {
    out.putByte(myRxBit);
    out.putShort(myRxData);
    out.putLong(myRxStartCycle);
  }
  catch(...)
  {
    cerr << "ERROR: AtariVox::save\n";
    return false;
  }
  return myBackend->save(out);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool AtariVox::load(Serializer& in)
{
  if(!(Controller::load(in) && myEEPROM->load(in))) return false;
  try
  {
    myRxBit = in.getByte();
    myRxData = in.getShort();
    myRxStartCycle = in.getLong();

    // 0 is idle, and 1 to 9 count the bits of a byte being received
    if(myRxBit > 9)
      return false;
  }
  catch(...)
  {
    cerr << "ERROR: AtariVox::load\n";
    return false;
  }
  return myBackend->load(in);
}
