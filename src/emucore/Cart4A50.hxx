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

#ifndef CARTRIDGE_4A50_HXX
#define CARTRIDGE_4A50_HXX

class System;

#include "bspf.hxx"
#include "Cart.hxx"
#ifdef DEBUGGER_SUPPORT
  #include "Cart4A50Widget.hxx"
#endif

/**
  Bankswitching method as defined/created by John Payson (aka Supercat),
  documented at https://stella-emu.github.io/4A50.html.

  In this bankswitching scheme the 2600's 4K cartridge address space
  is broken into four segments.  The first 2K segment accesses any 2K
  region of RAM, or of the first 32K of ROM.  The second 1.5K segment
  accesses the first 1.5K of any 2K region of RAM, or of the last 32K
  of ROM.  The 3rd 256 byte segment points to any 256 byte page of
  RAM or ROM.  The last 256 byte segment always points to the last 256
  bytes of ROM.

  Because of the complexity of this scheme, the cart reports having
  only one actual bank, in which pieces of it can be swapped out in
  many different ways.  It contains so many hotspots and possibilities
  for the ROM address space to change that we just consider the bank to
  have changed on every poke operation (for any RAM) or an actual bankswitch.

  NOTE: This scheme hasn't been fully implemented, and may never be (there
        is only one test ROM, and it hasn't been extended any further).
        In particular, the following functionality is missing:
          - hires helper functions
          - 1E00 page wrap

  @author  Eckhard Stolberg & Stephen Anthony
*/
class Cartridge4A50 : public Cartridge
{
  friend class Cartridge4A50Widget;

  public:
    /**
      Create a new cartridge using the specified image

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
    */
    Cartridge4A50(ByteSpan image, string_view md5, const Settings& settings);
    ~Cartridge4A50() override = default;

  public:
    /**
      Reset cartridge to its power-on state
    */
    void reset() override;

    /**
      Install cartridge in the specified system.  Invoked by the system
      when the cartridge is attached to it.

      @param system The system the device should install itself in
    */
    void install(System& system) override;

    /**
      Get what is currently mapped into the cart's address space.

      @return  The windows, sorted by address, without gaps or overlaps
    */
    AddressWindows addressWindows() const override;

    /**
      Patch the cartridge ROM.

      @param address  The ROM address to patch
      @param value    The value to place into the address
      @return    Success or failure of the patch operation
    */
    bool patch(uInt16 address, uInt8 value) override;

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
    string name() const override { return "Cartridge4A50"; }

    /**
      Query the internal RAM size of the cart.

      @return The internal RAM size
    */
    uInt32 internalRamSize() const override { return U32(32_KB); }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get the address (without mirrors) of a byte which isn't mapped currently.

      @param source  Either PROGRAM or RAM
      @param offset  The offset within the source
      @return  The read/write addresses; not valid if there are none or several
    */
    Common::RwAddress unmappedAddress(WindowSource source, uInt32 offset) const override;

    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
        const GUI::Font& nfont) override
    {
      return new Cartridge4A50Widget(boss, lfont, nfont, *this);
    }

    /**
      Query the given address type for the associated access flags.

      @param address  The address to query
    */
    Device::AccessType getAccessFlags(uInt16 address) const override;
    /**
      Change the given address to use the given access flags.

      @param address  The address to modify
      @param flags    A bitfield of AccessType directives for the given address
    */
    void setAccessFlags(uInt16 address, Device::AccessType flags) override;

    /**
      Increase the given address's access counter.

      @param address The address to modify
      @param flag    One flag indicating the kind of access (e.g. CODE, DATA, WRITE)
    */
    void increaseAccessCounter(uInt16 address, AccessType flag = NONE) override;

    /**
      Get cartridge RAM contents for direct external access

      @return  Mutable span over RAM array.
    */
    ByteSpan getRAM() override { return myRAM; }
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

  private:
    /**
      Check all possible hotspots
    */
    void checkBankSwitch(uInt16 address, uInt8 value);

    /**
      Access the cart's own address space, without checking the hotspots.
      Returns the ROM/RAM contents, or whether RAM was written.
    */
    uInt8 readCart(uInt16 address) const;
    bool writeCart(uInt16 address, uInt8 value);

    // Smaller images are duplicated to fill 128K
    uInt32 imageSize() const {
      return U32(std::clamp(std::bit_floor(mySize), 32_KB, 128_KB));
    }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get the index of the access flags and counters for an address in ROM space
    */
    uInt32 accessIndex(uInt16 address) const;
  #endif

    /**
      Methods to perform all the ways that banks can be switched
    */
    void bankROMLower(uInt16 value) {
      myIsRomLow = true;
      mySliceLow = value << 11U;
      myBankChanged = true;
    }

    void bankRAMLower(uInt16 value) {
      myIsRomLow = false;
      mySliceLow = value << 11U;
      myBankChanged = true;
    }

    void bankROMMiddle(uInt16 value) {
      myIsRomMiddle = true;
      mySliceMiddle = value << 11U;
      myBankChanged = true;
    }

    void bankRAMMiddle(uInt16 value) {
      myIsRomMiddle = false;
      mySliceMiddle = value << 11U;
      myBankChanged = true;
    }

    void bankROMHigh(uInt16 value) {
      myIsRomHigh = true;
      mySliceHigh = value << 8U;
      myBankChanged = true;
    }

    void bankRAMHigh(uInt16 value) {
      myIsRomHigh = false;
      mySliceHigh = value << 8U;
      myBankChanged = true;
    }

  private:
    // The 128K ROM image of the cartridge
    std::array<uInt8, 128_KB> myImage{};

    // The 32K of RAM on the cartridge
    std::array<uInt8, 32_KB> myRAM{};

    // (Actual) Size of the ROM image
    size_t mySize{0};

    // Indicates the slice mapped into each of the three segments
    uInt16 mySliceLow{0};     // index pointer for $1000-$17ff slice
    uInt16 mySliceMiddle{0};  // index pointer for $1800-$1dff slice
    uInt16 mySliceHigh{0};    // index pointer for $1e00-$1eff slice

    // Indicates whether the given slice is mapped to ROM (true) or RAM (false):
    // $1000-$17ff, $1800-$1dff and $1e00-$1eff
    bool myIsRomLow{true};
    bool myIsRomMiddle{true};
    bool myIsRomHigh{true};

    // The previous address and data values (from peek and poke)
    uInt16 myLastAddress{0};
    uInt8 myLastData{0};

  private:
    // Following constructors and assignment operators not supported
    Cartridge4A50() = delete;
    Cartridge4A50(const Cartridge4A50&) = delete;
    Cartridge4A50(Cartridge4A50&&) = delete;
    Cartridge4A50& operator=(const Cartridge4A50&) = delete;
    Cartridge4A50& operator=(Cartridge4A50&&) = delete;
};

#endif  // CARTRIDGE_4A50_HXX
