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

#ifndef CARTRIDGE_3PO_HXX
#define CARTRIDGE_3PO_HXX

class System;

#include "bspf.hxx"
#include "Cart3EPlus.hxx"

#ifdef DEBUGGER_SUPPORT
  #include "Cart3POWidget.hxx"
#endif

/**
  3PO ("3E Plus, Outer bank") is 3E+ with two additional write-only registers,
  which hold the upper 8 bits of the bank numbers.  This increases the maximum
  ROM size from 64K to 16MB, and the maximum RAM size from 32K to 8MB.

  $2F: ROM outer bank
  $2E: RAM outer bank
  $3F: switch ROM bank 'ROM outer bank * 64 + D5-D0' into segment D7-D6
  $3E: switch RAM bank 'RAM outer bank * 64 + D5-D0' into segment D7-D6

  Writing to $2E or $2F doesn't switch any bank, and the values are kept for
  all following writes to $3E and $3F.  Both are 0 at power-up, so 3E+ ROMs run
  unchanged.  Banks past the end of the ROM or RAM wrap around.

  For autodetection, the image must contain the string "C3PO".  The first 1K
  can also contain a header of 12 or 16 bytes:

  Bytes  0-3   "C3PO"
  Bytes  4-5   "NB"
  Bytes  6-11  ROM size and build ID, only used by cart loaders
  Bytes 12-13  "RM", if the ROM needs more than 32K RAM
  Bytes 14-15  number of 512 byte RAM banks (low byte first), rounded up to a
               power of two between 64 (32K) and 16384 (8MB)

  See: https://github.com/stella-emu/stella/pull/1201

  @author  Newbroo Games
*/
class Cartridge3PO : public Cartridge3EPlus
{
  public:
    /**
      Create a new cartridge using the specified image

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
    */
    Cartridge3PO(ByteSpan image, string_view md5, const Settings& settings);
    ~Cartridge3PO() override = default;

  public:
    /** Reset device to its power-on state */
    void reset() override;

    bool save(Serializer& out) const override;
    bool load(Serializer& in) override;

    /**
      Get a descriptor for the device name (used in error checking).

      @return The name of the object
    */
    string name() const override { return "Cartridge3PO"; }

    /**
      Get the current ROM and RAM outer banks.
    */
    uInt8 outer() const { return myOuter; }
    uInt8 ramOuter() const { return myRamOuter; }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
        const GUI::Font& nfont) override
    {
      return new Cartridge3POWidget(boss, lfont, nfont, *this);
    }
  #endif

  private:
    bool checkSwitchBank(uInt16 address, uInt8 value) override;

  private:
    // The upper bits of the ROM and RAM bank numbers
    uInt8 myOuter{0}, myRamOuter{0};

    static constexpr uInt32 MAX_RAM_BANKS = 16384;
    static constexpr size_t RAM_BANK_SIZE = 512;

  private:
    // Following constructors and assignment operators not supported
    Cartridge3PO() = delete;
    Cartridge3PO(const Cartridge3PO&) = delete;
    Cartridge3PO(Cartridge3PO&&) = delete;
    Cartridge3PO& operator=(const Cartridge3PO&) = delete;
    Cartridge3PO& operator=(Cartridge3PO&&) = delete;
};

#endif  // CARTRIDGE_3PO_HXX
