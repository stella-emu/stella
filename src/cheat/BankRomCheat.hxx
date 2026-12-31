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

#ifndef BANK_ROM_CHEAT_HXX
#define BANK_ROM_CHEAT_HXX

#include <functional>

#include "Cheat.hxx"

/**
  A cheat that patches ROM bytes at a specific bankswitch address,
  decoded from an 8-digit cheatcode.

  @author  Stephen Anthony
*/
class BankRomCheat : public Cheat
{
  public:
    // Decodes an 8-digit bankswitch cheat
    BankRomCheat(OSystem& os, string_view name, string_view code);
    ~BankRomCheat() override = default;

    // Backs up the ROM bytes in the target bank, then patches 'value' into them
    bool enable() override;
    // Restores the original ROM bytes in the target bank
    bool disable() override;
    // Applies the patch if not already enabled
    void evaluate() override;

  protected:
    // For derived classes, which decode the code and set the bank themselves
    BankRomCheat(OSystem& os, string_view name, string_view code,
                 uInt16 addr, uInt8 val, uInt8 cnt);

    // Cartridge address ($F000-based) to patch
    uInt16 address{0};
    // Bank number the cheat targets
    int    bank{0};

  private:
    // Gets the address of a byte and the place for its original value
    using PatchFunc = std::function<void(uInt16, uInt8&)>;

    // Calls the given function for each byte, with the target bank mapped in
    void patchBank(const PatchFunc& patchByte);

    // Original ROM bytes at address, for disable()
    std::array<uInt8, 16> savedRom{};
    // Byte value to poke at address
    uInt8  value{0};
    // Number of consecutive bytes to patch
    uInt8  count{0};

  private:
    // Following constructors and assignment operators not supported
    BankRomCheat() = delete;
    BankRomCheat(const BankRomCheat&) = delete;
    BankRomCheat(BankRomCheat&&) = delete;
    BankRomCheat& operator=(const BankRomCheat&) = delete;
    BankRomCheat& operator=(BankRomCheat&&) = delete;
};

#endif  // BANK_ROM_CHEAT_HXX
