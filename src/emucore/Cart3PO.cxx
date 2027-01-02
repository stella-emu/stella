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

#include "System.hxx"
#include "Cart3PO.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Cartridge3PO::Cartridge3PO(ByteSpan image, string_view md5,
                           const Settings& settings)
  : Cartridge3EPlus(image, md5, settings)
{
  // The optional header in the first 1K can ask for more RAM than 3E+ has
  static constexpr string_view key = "C3PONB";
  const auto area = image.first(std::min(image.size(), 1_KB));
  const auto header = std::ranges::search(area, key);

  if(!header.empty() && area.end() - header.begin() >= 16 &&
     header.begin()[12] == 'R' && header.begin()[13] == 'M')
  {
    const uInt32 banks = header.begin()[14] | (U32(header.begin()[15]) << 8U);

    myRamBankCount = U16(std::bit_ceil(std::clamp<uInt32>(banks, myRamBankCount,
                                                          MAX_RAM_BANKS)));
    myRamSize = SZT(myRamBankCount) * RAM_BANK_SIZE;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Cartridge3PO::reset()
{
  // Both are 0 at power-up, so 3E+ ROMs work too
  myOuter = myRamOuter = 0;

  Cartridge3EPlus::reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3PO::checkSwitchBank(uInt16 address, uInt8 value)
{
  switch(address)
  {
    // The outer banks only affect later writes to $3E and $3F
    case 0x002E:
      myRamOuter = value;
      return true;

    case 0x002F:
      myOuter = value;
      return true;

    // Banks past the end wrap around
    case 0x003E:
      bank(((U32(myRamOuter) << 6U) | (value & 0b111111U)) % ramBankCount() +
           romBankCount(), value >> 6U);
      return true;

    case 0x003F:
      bank(((U32(myOuter) << 6U) | (value & 0b111111U)) % romBankCount(), value >> 6U);
      return true;

    default:
      return false;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3PO::save(Serializer& out) const
{
  if(!Cartridge3EPlus::save(out))
    return false;

  try
  {
    out.putByte(myOuter);
    out.putByte(myRamOuter);
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Cartridge3PO::load(Serializer& in)
{
  if(!Cartridge3EPlus::load(in))
    return false;

  try
  {
    myOuter = in.getByte();
    myRamOuter = in.getByte();
  }
  catch(...)
  {
    cerr << "ERROR: " << name() << "::load\n";
    return false;
  }

  return true;
}
