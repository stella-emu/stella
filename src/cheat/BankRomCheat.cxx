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

#include "Console.hxx"
#include "Cart.hxx"
#include "OSystem.hxx"
#include "System.hxx"
#include "BankRomCheat.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
BankRomCheat::BankRomCheat(OSystem& os, string_view name, string_view code)
  : Cheat(os, name, code)
{
  if(myCode.length() == 7)
    myCode = "0" + string{code};

  bank = BSPF::stoi<16>(myCode.substr(0, 2));
  address = 0xf000 + BSPF::stoi<16>(myCode.substr(2, 3));
  value = U8(BSPF::stoi<16>(myCode.substr(5, 2)));
  count = U8(BSPF::stoi<16>(myCode.substr(7, 1)) + 1);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
BankRomCheat::BankRomCheat(OSystem& os, string_view name, string_view code,
                           uInt16 addr, uInt8 val, uInt8 cnt)
  : Cheat(os, name, code),
    address{addr},
    value{val},
    count{cnt}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool BankRomCheat::enable()
{
  evaluate();
  return myEnabled;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool BankRomCheat::disable()
{
  if(myEnabled)
  {
    patchBank([this](uInt16 addr, uInt8& saved) {
      myOSystem.console().cartridge().patch(addr, saved);
    });
    myEnabled = false;
  }
  return myEnabled;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void BankRomCheat::evaluate()
{
  if(!myEnabled)
  {
    patchBank([this](uInt16 addr, uInt8& saved) {
      // Back up original data; we need this if the cheat is ever disabled
      saved = myOSystem.console().system().peekOob(addr);
      myOSystem.console().cartridge().patch(addr, value);
    });
    myEnabled = true;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void BankRomCheat::patchBank(const PatchFunc& patchByte)
{
  const System& system = myOSystem.console().system();
  Cartridge& cart = myOSystem.console().cartridge();
  const uInt16 segments = cart.segmentCount();
  const auto segmentAddress = [segments](uInt16 segment) {
    return U16(0xf000 + segment * (4_KB / segments));
  };

  std::vector<uInt16> oldBanks(segments);
  for(uInt16 s = 0; s < segments; ++s)
    oldBanks[s] = cart.getBank(segmentAddress(s));

  // Some carts can't use every bank in every segment; don't patch another one
  if(!cart.bank(bank, U16((address & 0x0fffU) / (4_KB / segments))) &&
     segments > 1 && std::cmp_not_equal(cart.getBank(address), bank))
    return;

  for(uInt8 i = 0; i < count; ++i)
  {
    const auto addr = U16(0xf000U | U32(address + i));

    // The write port of cart RAM can't be read, and hence not be restored
    if(system.getPageAccessType(addr) != System::PageAccessType::WRITE)
      patchByte(addr, savedRom[i]);
  }

  // Some carts always switch the same segment, so check all of them
  for(uInt16 s = 0; s < segments; ++s)
    if(cart.getBank(segmentAddress(s)) != oldBanks[s])
      cart.bank(oldBanks[s], s);
}
