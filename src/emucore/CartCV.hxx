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

#ifndef CARTRIDGE_CV_HXX
#define CARTRIDGE_CV_HXX

class System;

#include "bspf.hxx"
#include "CartEnhanced.hxx"
#ifdef DEBUGGER_SUPPORT
  #include "CartCVWidget.hxx"
#endif

/**
  Cartridge class used for Commavid's extra-RAM games.

  The Commavid scheme pairs a 2K ROM (mapped at $F800-$FFFF) with 1K of
  static RAM (mapped at $F000-$F7FF).  The RAM occupies the lower half of
  the cartridge address space and uses a split read/write window: reads come
  from $F000-$F3FF while writes go to $F400-$F7FF (both access the same
  physical RAM, offset by $400).  There is no bankswitching; the layout is
  fixed.  Known titles using this scheme: Jawbreaker, Rescue Terra I.

  $F000-$F3FF  read port (RAM)
  $F400-$F7FF  write port (RAM)
  $F800-$FFFF  ROM

  @author  Eckhard Stolberg, Thomas Jentzsch
*/
class CartridgeCV : public CartridgeEnhanced
{
  friend class CartridgeCVWidget;

  public:
    /**
      Create a new cartridge using the specified image

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
      @param bsSize    The size specified by the bankswitching scheme
    */
    CartridgeCV(ByteSpan image, string_view md5,
                const Settings& settings, size_t bsSize = 4_KB);
    ~CartridgeCV() override = default;

  public:
  #ifdef DEBUGGER_SUPPORT
    /**
      Install cartridge in the specified system.  Invoked by the system
      when the cartridge is attached to it.

      @param system The system the device should install itself in
    */
    void install(System& system) override;
  #endif

    /**
      Reset cartridge to its power-on state
    */
    void reset() override;

    /**
      Get a descriptor for the device name (used in error checking).

      @return The name of the object
    */
    string name() const override { return "CartridgeCV"; }

    /**
      Get the size of a bank, which includes the RAM.
    */
    uInt16 bankSize(uInt16) const override { return U16(4_KB); }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
        const GUI::Font& nfont) override
    {
      return new CartridgeCVWidget(boss, lfont, nfont, *this);
    }
  #endif

  private:
    bool checkSwitchBank(uInt16, uInt8) override { return false; }

  protected:
    // Initial RAM data from the cart (doesn't always exist)
    ByteArray myInitialRAM;

  private:
    // RAM size
    static constexpr uInt32 RAM_SIZE = 0x400; // 1K

    // Write port for extra RAM is at high address
    static constexpr bool RAM_HIGH_WP = true;

  private:
    // Following constructors and assignment operators not supported
    CartridgeCV() = delete;
    CartridgeCV(const CartridgeCV&) = delete;
    CartridgeCV(CartridgeCV&&) = delete;
    CartridgeCV& operator=(const CartridgeCV&) = delete;
    CartridgeCV& operator=(CartridgeCV&&) = delete;
};

#endif  // CARTRIDGE_CV_HXX
