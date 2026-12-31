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

#ifndef CARTRIDGE_TVBOY_HXX
#define CARTRIDGE_TVBOY_HXX

#include "bspf.hxx"
#include "CartEnhanced.hxx"
#include "System.hxx"
#ifdef DEBUGGER_SUPPORT
#include "CartTVBoyWidget.hxx"
#endif

/**
  Cartridge class used for the TV Boy, an Atari-compatible handheld multicart
  containing 128 built-in games.  Accessing any address in $F800-$F87F
  (i.e. $1800-$187F in cart space) selects the game whose number equals the
  low 7 bits of the address, and simultaneously locks further bankswitching
  until the next hardware reset.  The lock prevents a running game from
  accidentally switching away from its own bank.

  The Taiwanese '208 in 1' multicart uses the same menu code and scheme, but
  with more games.  ROMs larger than 512K therefore have 256 banks, selected
  by the low 8 bits of $F800-$F8FF.

  @author  Thomas Jentzsch
*/
class CartridgeTVBoy : public CartridgeEnhanced
{
  friend class CartridgeTVBoyWidget;

  public:
    /**
      Create a new cartridge using the specified image

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
      @param bsSize    The size specified by the bankswitching scheme
                       (where 0 means 512K or 1M, depending on the image)
    */
    CartridgeTVBoy(ByteSpan image, string_view md5,
                   const Settings& settings, size_t bsSize = 0);
    ~CartridgeTVBoy() override = default;

  public:
    /**
      Reset device to its power-on state
    */
    void reset() override;

    /**
      Install pages for the specified bank in the system.

      @param bank     The bank that should be installed in the system
      @param segment  The segment the bank should be using

      @return  true, if bank has changed
    */
    bool bank(uInt16 bank, uInt16 segment = 0) override;

    /**
      Save the current state of this cart to the given Serializer.

      @param out  The Serializer object to use
      @return  False on any errors, else true
    */
    bool save(Serializer& out) const override;

    /**
      Load the current state of this cart from the given Serializer.

      @param in  The Serializer object to use
      @return  False on any errors, else true
    */
    bool load(Serializer& in) override;

    /**
      Get a descriptor for the device name (used in error checking).

      @return The name of the object
    */
    string name() const override { return "CartridgeTVBoy"; }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
                                 const GUI::Font& nfont) override
    {
      return new CartridgeTVBoyWidget(boss, lfont, nfont, *this);
    }
  #endif

    uInt16 hotspot() const override { return 0x1800; }
    uInt16 lastHotspot() const override { return hotspot() + romBankCount() - 1; }
    bool supportsSaveDisassembly() const override { return true; }

  protected:
    /**
      Checks if startup bank randomization is enabled.  For this scheme,
      randomization is not supported, since it would lock a random game.
    */
    bool randomStartBank() const override { return false; }

  private:
    bool checkSwitchBank(uInt16 address, uInt8 value) override;

  private:
    // Indicates whether banking has been disabled due to a bankswitch
    bool myBankingDisabled{false};

  private:
    // Following constructors and assignment operators not supported
    CartridgeTVBoy() = delete;
    CartridgeTVBoy(const CartridgeTVBoy&) = delete;
    CartridgeTVBoy(CartridgeTVBoy&&) = delete;
    CartridgeTVBoy& operator=(const CartridgeTVBoy&) = delete;
    CartridgeTVBoy& operator=(CartridgeTVBoy&&) = delete;
};

#endif  // CARTRIDGE_TVBOY_HXX
