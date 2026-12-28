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

#ifndef CARTRIDGE_AR_HXX
#define CARTRIDGE_AR_HXX

class System;

#include "bspf.hxx"
#include "Cart.hxx"
#include "FSNode.hxx"
#ifdef DEBUGGER_SUPPORT
  #include "CartARWidget.hxx"
#endif

/**
  Cartridge class for the Arcadia (aka Starpath) Supercharger.
  Christopher Salomon provided most of the technical details used in
  creating this class.  A good description of the Supercharger is
  provided in the Cuttle Cart's manual.

  The Supercharger plugs into the cartridge port and loads game data
  from audio cassette tape via the right difficulty switch input.  Game
  data arrives as one or more 8448-byte "loads", each consisting of
  8192 bytes of page data followed by a 256-byte header.

  The hardware contains 6K of RAM (three 2K banks: 0, 1, 2) and 2K of
  ROM (bank 3, holding the SC BIOS).  These four 2K banks are mapped
  into the standard 4K cartridge space ($F000-$FFFF) as two independent
  2K windows:

    $F000-$F7FF  lower window  -> always a RAM bank (0, 1, or 2)
    $F800-$FFFF  upper window  -> a RAM bank or ROM (bank 3)

  The active banks for each window are selected by writing a 5-bit
  configuration byte to hotspot $1FF8.  Bits D4-D2 choose one of eight
  predefined bank-pair configurations; bit D1 enables RAM writes; bit D0
  controls ROM power.

  RAM writes use an unusual address-bus protocol rather than normal data
  writes.  A read or write to $F0xx (with write-enable set) loads the low
  byte of the address into a data-hold register and arms a pending write.
  Exactly 5 distinct bus accesses later, a read or write to the
  destination address commits the held byte to that RAM location.  More
  than 5 intervening accesses cancel the pending write.  The distinct-
  access count is tracked globally in M6502, since the Supercharger
  hardware watches the entire address bus, not just the cart window.

  Multi-load games store several 8448-byte loads end-to-end in the ROM
  image.  The BIOS reads a load number from zero-page address $80 and
  triggers a load via hotspot $1850 (when the ROM bank is mapped into
  the upper window).  The SC BIOS is emulated by a small stub of 6502
  code (ourDummyROMCode) patched at runtime to honour the 'fastscbios'
  setting and to seed the accumulator with a random value on exit, as
  the real BIOS does.

  @author  Bradford W. Mott, Stephen Anthony
*/
class CartridgeAR : public Cartridge
{
  friend class CartridgeARWidget;

  public:
    static constexpr size_t BANK_SIZE = 2_KB;
    static constexpr size_t RAM_SIZE  = 3 * BANK_SIZE;
    static constexpr size_t LOAD_SIZE = 8448;

    static constexpr uInt16 BANK_COUNT = 4;  // RAM banks 0-2, then the ROM
    static constexpr uInt16 ROM_BANK   = 3;

  public:
    /**
      Create a new cartridge using the specified image and size

      @param image     Span of the ROM image
      @param md5       The md5sum of the ROM image
      @param settings  A reference to the various settings (read-only)
    */
    CartridgeAR(ByteSpan image, string_view md5, const Settings& settings);

    /**
      Create a new cartridge for sound-load mode.  The caller supplies the
      real NTSC and PAL Supercharger BIOS ROMs (exactly 2K each) and
      pre-conditioned mono PCM samples decoded from a WAV or MP3 file.  The
      BIOS matching the console's display format is installed on each reset.
      The BIOS receives tape bits via the $1FF9 register, timed to the
      emulated CPU clock.

      @param ntscBios   Span of the 2K NTSC Supercharger BIOS ROM
      @param palBios    Span of the 2K PAL Supercharger BIOS ROM
      @param pcmData    Conditioned mono PCM samples (threshold 0.0)
      @param sampleRate Audio sample rate of pcmData (Hz)
      @param tapeStarts Sample offset in pcmData where each tape begins (the
                        first element is 0); its size is the number of tapes
      @param loadLog    Human-readable log of the tape(s) CartCreator located
                        and concatenated, shown verbatim by the debugger widget
      @param md5        The md5sum of the source audio file
      @param settings   A reference to the various settings (read-only)
    */
    CartridgeAR(ByteSpan ntscBios, ByteSpan palBios, vector<float> pcmData,
                uInt32 sampleRate, vector<size_t> tapeStarts, string loadLog,
                string_view md5, const Settings& settings);
    ~CartridgeAR() override = default;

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
      Install pages for the specified bank in the system.  The hardware only
      supports some pairs of banks, so the other segment may change as well.

      @param bank     The bank that should be installed in the system
      @param segment  The segment the bank should be using

      @return  true, if bank has changed; false if it is already installed, or
               can't be used in that segment (ROM in the lower one)
    */
    bool bank(uInt16 bank, uInt16 segment = 0) override;

    /**
      Get the current bank.

      @param address The address to use when querying the bank
    */
    uInt16 getBank(uInt16 address = 0) const override;

    /**
      Get the current bank for a bank segment.

      @param segment  The segment to get the bank for
    */
    uInt16 getSegmentBank(uInt16 segment = 0) const override;

    /**
      Query the number of banks supported by the cartridge.  The RAM banks
      are included, since that is where the code runs.
    */
    uInt16 romBankCount() const override { return BANK_COUNT; }

    /**
      Get the number of segments supported by the cartridge.
    */
    uInt16 segmentCount() const override { return 2; }

    /**
      Get the default startup bank; the BIOS always starts from ROM.
    */
    uInt16 startBank() const override { return ROM_BANK; }

    /**
      Get the size of a bank.

      @param bank  The bank to get the size for
      @return  The bank's size
    */
    uInt16 bankSize(uInt16 bank) const override { return U16(BANK_SIZE); }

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
      Access the internal ROM image for this cartridge.

      @return  A const span to the internal ROM image data
    */
    ByteSpan getImage(ImageScope scope = ImageScope::FULL) const override;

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
    string name() const override { return "CartridgeAR"; }

    /**
      A sound-load tape shows only the BIOS screen until the game is loaded,
      so its early frames say nothing about the game's format.
    */
    bool canAutodetectFormat() const override { return !myIsSoundLoad; }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get the address (without mirrors) of a byte which isn't mapped currently.

      @param source  Either PROGRAM or RAM
      @param offset  The offset within the source
      @return  The read/write addresses; not valid if there are none or several
    */
    Common::RwAddress unmappedAddress(WindowSource source, uInt32 offset) const override;

    /**
      The pages of this cart have no counters, so the banks don't either.
    */
    Device::AccessCounter getBankAccessCounter(uInt16, uInt16) const override { return 0; }

    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.
    */
    CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
        const GUI::Font& nfont) override
    {
      return new CartridgeARWidget(boss, lfont, nfont, *this);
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
      Increase the given address's access counter.  Writes aren't counted here,
      since the cart ignores them; see handleHotspot() for how it stores data.

      @param address The address to modify
      @param flag    One flag indicating the kind of access (e.g. CODE, DATA, WRITE)
    */
    void increaseAccessCounter(uInt16 address, AccessType flag = NONE) override;
  #endif

  public:
    /**
      Load a WAV or MP3 file as conditioned mono PCM samples for sound-load mode.
      Called by CartCreator when building a sound-load CartridgeAR instance.

      @return  Pair of (samples, sampleRate), or ({}, 0) on failure
    */
    static std::pair<vector<float>, uInt32> loadPCM(const FSNode& file);

    /**
      Get the byte at the specified address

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
    // Handle a change to the bank configuration
    bool bankConfiguration(uInt8 configuration);

    // Load the specified load into SC RAM
    void loadIntoRAM(uInt8 load);

    // Sets up a "dummy" BIOS ROM in the ROM bank of the cartridge
    void initializeROM();

    // Process the write-pending state machine; returns true if a RAM write occurred
    bool handleHotspot(uInt16 addr);

    // Synthesise a valid 256-byte header for the given load block from the
    // current RAM/zero-page state, so a saved copy of the image can be reloaded
    void finalizeLoad(uInt32 block);

    // Called when the PCM stream is exhausted: finalises the active load and
    // frees the PCM buffer, leaving the BIOS active
    void finalizeSoundLoad();

    // Remove DC bias in-place
    static void conditionSignal(FloatMSpan samples);

    // Compute the byte index into myImage/myRomAccessBase for a cartridge
    // address, selecting the lower ($F000-$F7FF) or upper ($F800-$FFFF) 2K
    // window's currently-mapped bank offset
    size_t imageIndex(uInt16 address) const {
      return (address & 0x07FFU) + myImageOffset[(address & 0x0800U) ? 1 : 0];
    }

  private:
    // Indicates the offset within the image for the corresponding bank
    std::array<uInt32, 2> myImageOffset{};

    // The 6K of RAM and 2K of ROM contained in the Supercharger
    std::array<uInt8, 8_KB> myImage{};

    // The 256 byte header for the current 8448 byte load
    std::array<uInt8, 256> myHeader{};

    // All of the 8448 byte loads associated with the game
    ByteArray myLoadImages;

    // Indicates how many 8448 loads there are
    uInt8 myNumberOfLoadImages{0};

    // Sound-load mode only: sample offset within the PCM stream where each
    // tape's data begins (element 0 is always 0).  Used to advance the active
    // load block as each tape streams in, so getImage()/saveROM emit a standard
    // multi-load image (6K RAM + 2K blank BIOS + 256B header per tape).
    vector<size_t> myTapeStartSamples;

    // Sound-load mode only: the load block (tape) currently streaming into RAM
    uInt32 myCurrentLoadBlock{0};

    // Indicates if the RAM is write enabled
    bool myWriteEnabled{false};

    // Indicates if the ROM's power is on or off
    bool myPower{true};

    // Data hold register used for writing
    uInt8 myDataHoldRegister{0};

    // Indicates number of distinct accesses when data hold register was set
    uInt32 myNumberOfDistinctAccesses{0};

    // Indicates if a write is pending or not
    bool myWritePending{false};

    // The current 5-bit bank configuration (not a bank number)
    uInt16 myCurrentBank{0};

    // Sound-load mode: PCM samples streamed to the real BIOS via $1FF9
    vector<float> myPCMData;
    uInt32 myPCMSampleRate{0};
    // Precomputed ratio: sampleRate / cpuFreq; avoids repeated division in peek()
    double myPCMSamplesPerCycle{0.0};
    bool myIsSoundLoad{false};
    // Sound-load mode: real NTSC and PAL BIOS ROMs, one installed per reset
    std::array<std::array<uInt8, BANK_SIZE>, 2> myBIOS{};
    // Sound-load mode: tape(s) located/concatenated (CartCreator) plus
    // playback start/exhaustion events (peek()/finalizeSoundLoad()), appended
    // as they occur; shown verbatim by the debugger widget
    string myLoadLog;
    // CPU cycle when tape playback began (latched after play-delay expires)
    uInt64 myPCMStartCycle{0};
    bool myPCMStarted{false};
    // Reads of $1FF9 to absorb before starting PCM (lets BIOS show "REWIND/PRESS PLAY")
    uInt32 myPCMLoadDelay{0};

    // Fake SC-BIOS code to simulate the Supercharger load bars
    // This is not marked 'constexpr', since it's patched at runtime
    static std::array<uInt8, 294> ourDummyROMCode;

    // Default 256-byte header to use if one isn't included in the ROM
    // This data comes from z26
    static constexpr std::array<uInt8, 256> ourDefaultHeader = {
      0xac, 0xfa, 0x0f, 0x18, 0x62, 0x00, 0x24, 0x02,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0x00, 0x04, 0x08, 0x0c, 0x10, 0x14, 0x18, 0x1c,
      0x01, 0x05, 0x09, 0x0d, 0x11, 0x15, 0x19, 0x1d,
      0x02, 0x06, 0x0a, 0x0e, 0x12, 0x16, 0x1a, 0x1e,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
      0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00
    };

  private:
    // Following constructors and assignment operators not supported
    CartridgeAR() = delete;
    CartridgeAR(const CartridgeAR&) = delete;
    CartridgeAR(CartridgeAR&&) = delete;
    CartridgeAR& operator=(const CartridgeAR&) = delete;
    CartridgeAR& operator=(CartridgeAR&&) = delete;
};

#endif  // CARTRIDGE_AR_HXX
