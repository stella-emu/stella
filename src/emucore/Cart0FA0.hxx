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

#ifndef CARTRIDGE_0FA0_HXX
#define CARTRIDGE_0FA0_HXX

#include "bspf.hxx"
#include "CartEnhanced.hxx"
#include "System.hxx"
#ifdef DEBUGGER_SUPPORT
#include "Cart0FA0Widget.hxx"
#endif

/**
  Cartridge class used for some Brazilian 8K bankswitched games.  There are
  two 4K banks whose selection is detected via a bitmask rather than exact
  addresses: any address satisfying (address & $16E0) == $06A0 triggers bank 0,
  and (address & $16E0) == $06C0 triggers bank 1.  Known concrete hotspots are
  $0FA0/$0FC0 and their mirrors $EFA0/$EFC0 (all below $1000, since A12 is 0),
  but the mask allows several other aliases.  This permissive matching
  was presumably required to accommodate address-bus variations across different
  Brazilian clone hardware.

  @author  Thomas Jentzsch
*/
class Cartridge0FA0 : public CartridgeEnhanced
{
  friend class Cartridge0FA0Widget;

  public:
    /**
      Create a new cartridge using the specified image

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
    */
    Cartridge0FA0(ByteSpan image, string_view md5, const Settings& settings);
    ~Cartridge0FA0() override = default;

  public:
    /**
      Install cartridge in the specified system.  Invoked by the system
      when the cartridge is attached to it.

      @param system The system the device should install itself in
    */
    void install(System& system) override;

    /**
      Get a descriptor for the device name (used in error checking).

      @return The name of the object
    */
    string name() const override {
      return "Cartridge0FA0";
    }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
      const GUI::Font& nfont) override
    {
      return new Cartridge0FA0Widget(boss, lfont, nfont, *this);
    }
  #endif

  public:
    /**
      Get the byte at the specified address.

      @return The byte at the specified address
    */
    uInt8 peek(uInt16 address) override;
    uInt8 peekOob(uInt16 address) override;

    /**
      Change the byte at the specified address to the given value

      @param address The address where the value should be stored
      @param value The value to be stored at the address
      @return  True if the poke changed the device address space, else false
    */
    bool poke(uInt16 address, uInt8 value) override;
    bool pokeOob(uInt16 address, uInt8 value) override;

    uInt16 hotspot() const override { return 0x06a0; }
    bool supportsSaveDisassembly() const override { return true; }

  protected:
    /**
      Checks if startup bank randomization is enabled.  For this scheme,
      randomization is not supported (see above).
    */
    bool randomStartBank() const override { return false; }

  private:
    bool checkSwitchBank(uInt16 address, uInt8) override;
    uInt16 getStartBank() const override { return 1; }

  private:
    // Previous Device's page access
    System::PageAccess myHotSpotPageAccess;

  private:
    // Following constructors and assignment operators not supported
    Cartridge0FA0() = delete;
    Cartridge0FA0(const Cartridge0FA0&) = delete;
    Cartridge0FA0(Cartridge0FA0&&) = delete;
    Cartridge0FA0& operator=(const Cartridge0FA0&) = delete;
    Cartridge0FA0& operator=(Cartridge0FA0&&) = delete;
};

#endif  // CARTRIDGE_0FA0_HXX
