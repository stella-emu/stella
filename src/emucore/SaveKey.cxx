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

#include "FSNode.hxx"
#include "Logger.hxx"
#include "MT24LC256.hxx"
#include "System.hxx"
#include "SaveKey.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SaveKey::SaveKey(Jack jack, const Event& event, const System& system,
                 const FSNode& eepromfile, const onMessageCallback& callback)
  : Controller(jack, event, system, Controller::Type::SaveKey),
    myEEPROM{std::make_unique<MT24LC256>(eepromfile, system, callback)}
{
  setPin(DigitalPin::One, true);
  setPin(DigitalPin::Two, true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SaveKey::~SaveKey() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SaveKey::read(DigitalPin pin)
{
  // We need to override the Controller::read() method, since the timing
  // of the actual read is important for the EEPROM (we can't just read
  // 60 times per second in the ::update() method)
  // Pin 3: EEPROM SDA
  //        input data from the 24LC256 EEPROM using the I2C protocol
  if(pin == DigitalPin::Three)
    return setPin(pin, myEEPROM->readSDA());

  return Controller::read(pin);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::write(DigitalPin pin, bool value)
{
  // Change the pin state based on value
  switch(pin)
  {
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
void SaveKey::reset()
{
  myEEPROM->systemReset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::close()
{
  myEEPROM.reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::eraseAll()
{
  myEEPROM->eraseAll();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SaveKey::eraseCurrent()
{
  myEEPROM->eraseCurrent();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SaveKey::isPageUsed(uInt32 page) const
{
  return myEEPROM->isPageUsed(page);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SaveKey::save(Serializer& out) const
{
  return Controller::save(out) && myEEPROM->save(out);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SaveKey::load(Serializer& in)
{
  return Controller::load(in) && myEEPROM->load(in);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FSNode SaveKey::eepromFile(const FSNode& nvramDir)
{
  FSNode file = nvramDir;
  file /= "savekey_eeprom.dat";
  FSNode oldFile = nvramDir;
  oldFile /= "atarivox_eeprom.dat";
  if(!oldFile.exists())
    return file;

  // Blank pages of the SaveKey file are filled from the old AtariVox file;
  // where both hold data, the SaveKey page is kept
  static constexpr size_t SIZE = MT24LC256::FLASH_SIZE;
  static constexpr size_t PAGE = MT24LC256::PAGE_SIZE;
  ByteArray data, oldData;
  try
  {
    if(oldFile.read(oldData) == SIZE)
    {
      if(!file.exists() || file.read(data) != SIZE)
        data.assign(SIZE, MT24LC256::INITIAL_VALUE);

      const auto isBlank = [](ByteSpan page) {
        return std::ranges::all_of(page, [](uInt8 b) {
          return b == MT24LC256::INITIAL_VALUE;
        });
      };
      const ByteMSpan merged{data};
      const ByteSpan old{oldData};
      for(size_t i = 0; i < SIZE; i += PAGE)
        if(isBlank(merged.subspan(i, PAGE)))
          std::ranges::copy(old.subspan(i, PAGE), merged.subspan(i, PAGE).begin());
      if(file.write(data) != SIZE)
        return file;
    }
  }
  catch(...)
  {
    Logger::error(std::format("ERROR merging {} into {}", oldFile.getPath(), file.getPath()));
    return file;
  }
  Logger::info(std::format("Merged {} into {}", oldFile.getPath(), file.getPath()));
  // Keep the old file, renamed so the merge only happens once
  oldFile.rename(oldFile.getPath() + ".old");

  return file;
}
