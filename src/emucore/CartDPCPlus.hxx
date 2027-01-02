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

#ifndef CARTRIDGE_DPC_PLUS_HXX
#define CARTRIDGE_DPC_PLUS_HXX

class System;

#ifdef DEBUGGER_SUPPORT
  #include "CartDPCPlusWidget.hxx"
#endif

#include "bspf.hxx"
#include "CartARM.hxx"

/**
  Cartridge class used for DPC+, an enhanced version of the DPC scheme from
  Pitfall II.  DPC+ uses an ARM co-processor running on a Harmony-style
  cartridge alongside the 6502.  The first 3K of the 32K ROM image holds the
  ARM driver, whose work is done by this class.  The user's ARM code behind
  it runs in a Thumb emulator, starting at offset $0C08.  Six 4K program
  banks hold the 6502 code, and bank switching is triggered by access to
  $1FF6-$1FFB.

  The 8K Harmony RAM is arranged as: 3K reserved for the ARM driver, 4K
  Display Data (initialised from ROM at startup), and 1K frequency table.
  DPC register access is mapped to $1000-$107F ($1000-$103F read port,
  $1040-$107F write port).  Eight data fetchers, three music channels, a
  32-bit LFSR random number generator, and an optional Fast Fetch mode are
  provided.

  For complete details on the original DPC chip see David P. Crane's United
  States Patent Number 4,644,495.

  @authors  Darrell Spice Jr, Fred Quimby, Stephen Anthony, Bradford W. Mott
*/
class CartridgeDPCPlus : public CartridgeARM
{
  friend class CartridgeDPCPlusWidget;
  friend class CartridgeRamDPCPlusWidget;

  public:
    /**
      Create a new cartridge using the specified image

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
    */
    CartridgeDPCPlus(ByteSpan image, string_view md5, const Settings& settings);
    ~CartridgeDPCPlus() override = default;

  public:
    /**
      Reset device to its power-on state
    */
    void reset() override;

    /**
      Install cartridge in the specified system.  Invoked by the system
      when the cartridge is attached to it.

      @param system The system the device should install itself in
    */
    void install(System& system) override;

    /**
      Install pages for the specified bank in the system.

      @param bank     The bank that should be installed in the system
      @param segment  The segment the bank should be using

      @return  true, if bank has changed
    */
    bool bank(uInt16 bank, uInt16 segment = 0) override;

    /**
      Get the current bank.

      @param address The address to use when querying the bank
    */
    uInt16 getBank(uInt16 address = 0) const override;

    /**
      Query the number of banks supported by the cartridge.
    */
    uInt16 romBankCount() const override;

    bool supportsSaveDisassembly() const override { return true; }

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
    string name() const override { return "CartridgeDPC+"; }

    /**
      Query the internal RAM size of the cart.

      @return The internal RAM size
    */
    uInt32 internalRamSize() const override { return U32(myDPCRAM.size()); }

    /**
      Read a byte from cart internal RAM.

      @return The value of the interal RAM byte
    */
    uInt8 internalRamGetValue(uInt16 addr) const override;

    /**
      Answer whether this is a PlusROM cart.  Note that until the
      initialize method has been called, this will always return false.

      @return  Whether this is actually a PlusROM cart
    */
    bool isPlusROM() const override { return myPlusROM->isValid(); }

    /**
      Enable or disable PlusROM support.

      @param enable  Whether to enable the PlusROM support
    */
    void enablePlusROM(bool enable) override { myPlusROM->enable(enable); }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
        const GUI::Font& nfont) override
    {
      return new CartridgeDPCPlusWidget(boss, lfont, nfont, *this);
    }

    /**
      Get RAM contents for direct external access

      @return  Mutable span over RAM array.
    */
    ByteSpan getRAM() override { return myDPCRAM; }
  #endif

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

  protected:
    /**
      Checks if startup bank randomization is enabled.  For this scheme,
      randomization is not supported, since the ARM code is always in a
      pre-defined bank, and we *must* start from there.
    */
    bool randomStartBank() const override { return false; }

    /**
      Sets the initial state of the DPC pointers and RAM
    */
    void setInitialState() override;

  private:
    /**
      Clocks the random number generator to move it to its next state
    */
    void clockRandomNumberGenerator();

    /**
      Clocks the random number generator to move it to its prior state
    */
    void priorClockRandomNumberGenerator();

    /**
      Updates any data fetchers in music mode based on the number of
      CPU cycles which have passed since the last update.
    */
    void updateMusicModeDataFetchers();

    /**
      Call Special Functions
    */
    void callFunction(uInt8 value);

  private:
    static constexpr uInt16 LDA_OVERRIDE_INACTIVE = 0xFFFF;

    // The ROM image and size
    std::array<uInt8, 32_KB> myImage{};
    size_t mySize{0};

    // Subspan into myImage for the 24K program ROM (starts at 3K offset)
    ByteMSpan myProgramImage;

    // Subspan into the 4K display data in myDPCRAM
    ByteMSpan myDisplayImage;

    // The DPC 8k RAM image, used as:
    //   3K DPC+ driver
    //   4K Display Data
    //   1K Frequency Data
    std::array<uInt8, 8_KB> myDPCRAM{};

    // Subspan into the 1K frequency table in myDPCRAM
    ByteSpan myFrequencyImage;

    // The top registers for the data fetchers
    std::array<uInt8, 8> myTops{};

    // The bottom registers for the data fetchers
    std::array<uInt8, 8> myBottoms{};

    // The counter registers for the data fetchers
    std::array<uInt16, 8> myCounters{};

    // The counter registers for the fractional data fetchers
    std::array<uInt32, 8> myFractionalCounters{};

    // The fractional increments for the data fetchers
    std::array<uInt8, 8> myFractionalIncrements{};

    // The Fast Fetcher Enabled flag
    bool myFastFetch{false};

    // Address of #value if last byte peeked was A9 (LDA #)
    uInt16 myLDAimmediateOperandAddress{LDA_OVERRIDE_INACTIVE};

    // CPU cycle of that peek; the driver only accepts #value on the next cycle
    uInt64 myLDAarmCycle{0};

    // Parameter for special functions
    std::array<uInt8, 8> myParameter{};

    // Parameter pointer for special functions
    uInt8 myParameterPointer{0};

    // The music mode counters
    std::array<uInt32, 3> myMusicCounters{};

    // The music frequency
    std::array<uInt32, 3> myMusicFrequencies{};

    // The music waveforms
    std::array<uInt16, 3> myMusicWaveforms{};

    // The random number generator register
    uInt32 myRandomNumber{1};

    // System cycle count from when the last update to music data fetchers occurred
    uInt64 myAudioCycles{0};

    // System cycle count when the last Thumbulator::run() occurred
    uInt64 myARMCycles{0};

    // Fractional DPC music OSC clocks unused during the last update
    double myFractionalClocks{0.0};

    // Indicates the offset into the ROM image (aligns to current bank)
    uInt16 myBankOffset{0};

    // MD5 value of the 3K DPC+ driver. Used to determine which mask to use,
    // and shown in the Cartridge tab of the debugger
    string myDriverMD5;

    // Older DPC+ driver code had different behaviour wrt the mask used
    // to retrieve 'DFxFRACLOW' (fractional data pointer low byte)
    // ROMs built with an old DPC+ driver and using the newer mask can
    // result in 'jittering' in the playfield display
    // For current versions, this is 0x0F00FF; older versions need 0x0F0000
    uInt32 myFractionalLowMask{0x0F00FF};

  private:
    // Following constructors and assignment operators not supported
    CartridgeDPCPlus() = delete;
    CartridgeDPCPlus(const CartridgeDPCPlus&) = delete;
    CartridgeDPCPlus(CartridgeDPCPlus&&) = delete;
    CartridgeDPCPlus& operator=(const CartridgeDPCPlus&) = delete;
    CartridgeDPCPlus& operator=(CartridgeDPCPlus&&) = delete;
};

#endif  // CARTRIDGE_DPC_PLUS_HXX
