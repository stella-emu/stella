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

#ifndef CARTRIDGE_HXX
#define CARTRIDGE_HXX

class FSNode;
class CartDebugWidget;
class CartRamWidget;
class GuiObject;
class Settings;

#include <functional>
#include <map>
#include <optional>

#include "bspf.hxx"
#include "Device.hxx"
#ifdef DEBUGGER_SUPPORT
  namespace GUI {
    class Font;
  }  // namespace GUI
#endif

namespace Common
{
  struct RwAddress {
    RwAddress() : valid{false}, read{0}, write{0} { };
    RwAddress(bool v, uInt32 a) : valid{v}, read{a}, write{a} { }
    RwAddress(bool v, uInt32 r, uInt32 w) : valid{v}, read{r}, write{w} { }
    bool valid;
    uInt32 read;
    uInt32 write;
  };
} // namespace Common

/**
  A cartridge is a device which contains the machine code for a
  game and handles any bankswitching performed by the cartridge.
  A 'bank' is defined as a 4K block that is visible in the
  0x1000-0x2000 area (or its mirrors).

  @author  Bradford W. Mott
*/
class Cartridge : public Device
{
  public:
    using StartBankFromPropsFunc = std::function<int()>;
    using DisplayFormatFunc = std::function<string()>;

    /**
      Callback type for general cart messages
    */
    using messageCallback = std::function<void(const string&)>;

    // Maximum size of a ROM cart that Stella can support; only 3PO ROMs can be
    // larger than 1MB (see CartCreator::create())
    static constexpr size_t maxSize() { return 16384_KB; }

    /**
      Scope types for querying ROM image data
    */
    enum class ImageScope : Int8
    {
      NONE = -1,
      FULL = 0,
      PROGRAM,
      DISPLAY_DATA
    };

    /**
      What can be seen in a part of the cart's address space: the image,
      RAM, or something else (registers, or generated data)
    */
    enum class WindowSource : uInt8
    {
      PROGRAM,
      RAM,
      OTHER
    };

    /**
      A part of the address space where the cart currently shows a contiguous
      piece of one source.  The offset is relative to getImage(PROGRAM) or
      getRAM(), and unused for OTHER.  The two ports of cart RAM are separate
      windows with the same offset.
    */
    struct AddressWindow
    {
      uInt16 start{0};
      uInt16 size{0};
      WindowSource source{WindowSource::OTHER};
      uInt32 offset{0};
      bool read{true};
      bool write{true};

      // The source's offset for an address (or mirror) inside this window
      uInt32 offsetAt(uInt16 address) const {
        return offset + ((U32(address) - start) & 0x0FFFU);
      }
    };
    using AddressWindows = vector<AddressWindow>;

  public:
    /**
      Create a new cartridge

      @param settings  A reference to the various settings (read-only)
      @param md5       The md5sum of the cart image
    */
    Cartridge(const Settings& settings, string_view md5);
    ~Cartridge() override = default;

    /**
      Set/query some information about this cartridge.
    */
    void setAbout(string_view about, string_view type, string_view id);
    const string& about() const { return myAbout; }
    const string& detectedType() const { return myDetectedType; }
    const string& multiCartID() const  { return myMultiCartID;  }

    /**
      Save the internal (patched) ROM image.

      @param out  The output file to save the image
    */
    bool saveROM(const FSNode& out) const;

    void enableRandomHotspots(bool enable) { myRandomHotspots = enable; }

    /**
      Get the first bankswitching hotspot address in ROM space, or 0 if none.
      Successive banks are selected by accessing hotspot(), hotspot()+1, etc.
      Overridden by cart types that use address-based bankswitching.
    */
    virtual uInt16 hotspot() const { return 0; }

    /**
      Whether this cartridge type produces correct output from
      CartDebug::saveDisassembly().  Returns false by default; override and
      return true only for schemes whose save path has been verified correct.
    */
    virtual bool supportsSaveDisassembly() const { return false; }

    /**
      Whether running the first frames after reset reveals the ROM's display
      format.  Carts whose early frames show something else return false.
    */
    virtual bool canAutodetectFormat() const { return true; }

    /**
      Get the default startup bank for a cart.  This is the bank where
      the system will look at address 0xFFFC to determine where to
      start running code.

      @return  The startup bank
    */
    virtual uInt16 startBank() const { return myStartBank; }

    /**
      Set the function to use when we want to query the 'Cartridge.StartBank'
      ROM property.
    */
    void setStartBankFromPropsFunc(const StartBankFromPropsFunc& func) {
      myStartBankFromPropsFunc = func;
    }

    /**
      Set the function to use when we want to query the display format the
      console is running in (filename, signature and autodetection already
      applied, so never 'AUTO' once the console is fully created).
    */
    void setDisplayFormatFunc(const DisplayFormatFunc& func) {
      myDisplayFormatFunc = func;
    }

    /**
      Answer whether the bank has changed since the last time this
      method was called.  Each cart class is able to override this
      method to deal with its specific functionality.  In those cases,
      the derived class is still responsible for calling this base
      function.

      @return  Whether the bank was changed
    */
    virtual bool bankChanged();

    /**
      Query the internal RAM size of the cart.

      @return The internal RAM size
    */
    virtual uInt32 internalRamSize() const { return 0; }

    /**
      Read a byte from cart internal RAM.

      @return The value of the interal RAM byte
    */
    virtual uInt8 internalRamGetValue(uInt16 addr) const { return 0; }

    /**
      Answer whether this is a PlusROM cart.  Note that until the
      initialize method has been called, this will always return false.

      @return  Whether this is actually a PlusROM cart
    */
    virtual bool isPlusROM() const { return false; }

    /**
      Enable or disable PlusROM support.

      @param enable  Whether to enable the PlusROM support
    */
    virtual void enablePlusROM(bool enable) { }

    /**
      Set the callback for displaying messages
    */
    virtual void setMessageCallback(const messageCallback& callback)
    {
      myMsgCallback = callback;
    }

  #ifdef DEBUGGER_SUPPORT
    /**
      To be called at the start of each instruction.
      Clears information about all accesses to cart RAM.
    */
    void clearAllRAMAccesses() {
      myRamReadAccesses.clear();
      myRamWriteAccess = 0;
    }

    /**
      To be called at the end of each instruction.
      Answers whether an access in the last instruction cycle generated
      an illegal read RAM access.

      @return  Address of illegal access if one occurred, else 0
    */
    uInt16 getIllegalRAMReadAccess() const {
      return !myRamReadAccesses.empty() ? myRamReadAccesses[0] : 0;
    }

    /**
      To be called at the end of each instruction.
      Answers whether an access in the last instruction cycle generated
      an illegal RAM write access.

      @return  Address of illegal access if one occurred, else 0
    */
    uInt16 getIllegalRAMWriteAccess() const {
      return myRamWriteAccess;
    }

    /**
      Query the access counters

      @return  The access counters as comma separated string
    */
    string getAccessCounters() const override;

    /**
      Increase the given address's access counter.  Only called for
      addresses on pages the cart has claimed without counters; accesses
      to claimed TIA and RIOT pages are passed on to those devices.

      @param address The address to modify
      @param flag    One flag indicating the kind of access (e.g. CODE, DATA, WRITE)
    */
    void increaseAccessCounter(uInt16 address, AccessType flag = NONE) override;

    /**
      Get the start address of a bank, in the mirror it is mostly used in.
      Without a PC, this is where the bank is mapped or the only place where it
      can be; if there are several, the first possible one is used.

      @param bank  The bank to query
      @param PC    An address in the bank (optional)
      @return  The start address of the bank
    */
    uInt16 bankAddress(uInt16 bank, uInt16 PC = 0) const;

    /**
      Query the access flags recorded for a ROM bank, which doesn't have to
      be mapped.

      @param bank    The bank to query
      @param offset  The offset within the bank
      @return  The access flags, or NONE if there is no such address
    */
    Device::AccessType getBankAccessFlags(uInt16 bank, uInt16 offset) const;

    /**
      Query how often a byte of a ROM bank was read (as code or data).  The
      bank doesn't have to be mapped.

      @param bank    The bank to query
      @param offset  The offset within the bank
      @return  The number of reads, or 0 if there is no such address
    */
    virtual Device::AccessCounter getBankAccessCounter(uInt16 bank, uInt16 offset) const;

    /**
      Get back the code read (program counter) access counters for a specific ROM scope

      @param scope  Determines which part of the ROM image is meant
      @return Pointer to the buffer holding the counters for each address of the ROM's scope
    */
    virtual Device::AccessCounter* getRomCodePeekCounter(ImageScope scope = ImageScope::FULL) const;

    /**
      Get back the data read access counters for a specific ROM scope

      @param scope  Determines which part of the ROM image is meant
      @return Pointer to the buffer holding the counters for each address of the ROM's scope
    */
    virtual Device::AccessCounter* getRomDataPeekCounter(ImageScope scope = ImageScope::FULL) const;

    /**
      Get back the data write access counters for a specific ROM scope (shouldn't be too many)

      @param scope  Determines which part of the ROM image is meant
      @return Pointer to the buffer holding the counters for each address of the ROM's scope
    */
    virtual Device::AccessCounter* getRomPokeCounter(ImageScope scope = ImageScope::FULL) const;

    /**
      Get the size of each access counter buffers for a specific ROM scope which will be retrieved by
      getRomCodePeekCounter(), getRomDataPeekCounter() and getRomPokeCounter()

      @param scope  Determines which part of the ROM image is meant
      @return Size in Device::AccessCounter values
    */
    virtual uInt32 getRomCounterSize(ImageScope scope = ImageScope::FULL) const;

    /**
      Get the offset position of the ROM access counters for a scope in relation to the data
      you get when calling getImage() for that scope

      @param scope  Determines which part of the ROM image is meant
      @return Offset in bytes
    */
    virtual uInt32 getRomCounterOffset(ImageScope scope = ImageScope::FULL) const;

    /**
      Returns the internal offset position where a specific ImageScope part start at
      within the full myImage range.

      @param  ImageScope identifier which part is meant (defaults to ImageScope::FULL)
      @return  The offset in bytes
    */
    uInt32 getRomScopeOffset(ImageScope scope = ImageScope::FULL) const;

    /**
      Get back the full access counters for cartridge RAM code reads
      (reads of the program counter)

      @return Pointer to the buffer holding the counters for each address of the RAM
    */
    virtual Device::AccessCounter* getRamCodePeekCounter() const;

    /**
      Get back the full access counters for cartridge RAM data reads

      @return Pointer to the buffer holding the counters for each address of the RAM
    */
    virtual Device::AccessCounter* getRamDataPeekCounter() const;

    /**
      Get back the full access counters for data writes on the cartridge RAM

      @return Pointer to the buffer holding the counters for each address of the RAM
    */
    virtual Device::AccessCounter* getRamPokeCounter() const;

    /**
      Get the size of each access counter buffers which will be retrieved by
      getRamCodePeekCounter(), getRamDataPeekCounter() and getRamPokeCounter()

      @return Size in Device::AccessCounter values
    */
    virtual uInt32 getRamCounterSize() const;

    /**
      Get the offset position of the cartridge RAM access counters within the getRAM()
      data range. This will probably always be 0.

      @return Offset in bytes
    */
    static constexpr uInt32 getRamCounterOffset() { return 0; }

    /**
      Get the address of a byte of the image or RAM, in the mirror used by the
      program.  A byte mapped more than once has its highest address.  If it
      isn't mapped, the address is only valid when there is just one possible.

      @param source  Either PROGRAM or RAM
      @param offset  The offset within the source
      @return  The read/write addresses and a flag if valid
    */
    Common::RwAddress addressOf(WindowSource source, uInt32 offset) const;

    /**
      Get the address (without mirrors) of a byte which isn't mapped currently.

      @param source  Either PROGRAM or RAM
      @param offset  The offset within the source
      @return  The read/write addresses; not valid if there are none or several
    */
    virtual Common::RwAddress unmappedAddress(WindowSource source, uInt32 offset) const;

    /**
      Query whether a ROM bank with several possible addresses can be mapped
      into a segment.  See unmappedAddress() for banks with only one.

      @param bank     The bank to query
      @param segment  The segment to query
      @return  True, if the bank can be used in that segment
    */
    virtual bool canMapBank(uInt16 bank, uInt16 segment) const { return true; }

    /**
      Get cartridge RAM contents for direct external access

      @return  Mutable span over RAM array.
    */
    virtual ByteSpan getRAM() { return {}; }
  #endif

  public:
    //////////////////////////////////////////////////////////////////////
    // The following methods are cart-specific and will usually be
    // implemented in derived classes.  Carts which don't support
    // bankswitching (for any reason) do not have to provide an
    // implementation for bankswitch-related methods.
    //////////////////////////////////////////////////////////////////////

    /**
      Reset device to its power-on state
    */
    void reset() override;

    /**
      Set the specified bank.  This is used only when the bankswitching
      scheme defines banks in a standard format (ie, 0 for first bank,
      1 for second, etc).  Carts which will handle their own bankswitching
      completely or non-bankswitched carts can ignore this method.

      @param bank     The bank that should be installed in the system
      @param segment  The segment the bank should be using

      @return  true, if bank has changed
    */
    virtual bool bank(uInt16 bank, uInt16 segment = 0) { return false; }

    /**
      Get the current bank for the provided address. Carts which have only
      one bank (either real or virtual) always report that bank as zero.

      @param address  Query the bank used for this specific address
                      Derived classes are free to ignore this; it only
                      makes sense in some situations.
    */
    virtual uInt16 getBank(uInt16 address = 0) const { return 0; }

    /**
      Query the number of ROM 'banks' supported by the cartridge.  Note that
      this information is cart-specific, where each cart basically defines
      what a 'bank' is.

      For the normal Atari-manufactured carts, a standard bank is a 4K
      block that is directly accessible in the 4K address space.  In other
      cases where ROMs have 2K blocks in some preset area, the bankCount
      is the number of such blocks.  Finally, in some esoteric schemes,
      the number of ways that the addressing can change (multiple ROM and
      RAM segments at multiple access points) is so complicated that the
      cart will report having only one 'virtual' bank.
    */
    virtual uInt16 romBankCount() const { return 1; }

    /**
      Query the number of RAM 'banks' supported by the cartridge.  Note that
      this information is cart-specific, where each cart basically defines
      what a 'bank' is.
    */
    virtual uInt16 ramBankCount() const { return 0; }

    /**
      Query the number of banks getBank() can report.  The RAM banks are
      enumerated after the ROM ones.
    */
    virtual uInt16 bankCount() const { return romBankCount() + ramBankCount(); }

    /**
      Query whether the current PC allows code execution.

      @return  true, if code execution is allowed
    */
    virtual bool canExecute(uInt16 PC) const { return true; }

    /**
      Get the number of segments supported by the cartridge.
    */
    virtual uInt16 segmentCount() const { return 1; }

    /**
      Get the size of a bank.

      @param bank  The bank to get the size for
      @return  The bank's size
    */
    virtual uInt16 bankSize(uInt16 bank = 0) const;

    /**
      Patch the cartridge ROM.

      @param address  The ROM address to patch
      @param value    The value to place into the address
      @return    Success or failure of the patch operation
    */
    virtual bool patch(uInt16 address, uInt8 value) = 0;

    /**
      Access a specific scope of the internal ROM image for this cartridge
      (defaults to ImageScope::FULL for full ROM).  The full ROM must be what
      was in the ROM file (padded if necessary), so without areas which are
      only RAM.

      @param scope    Selects the image part (or FULL) to be returned
      @return  A const span of the internal ROM image data
    */
    virtual ByteSpan getImage(ImageScope scope = ImageScope::FULL) const;

    /**
      Set the ROM file the image was created from.  Only needed if the file and
      the image can have different sizes (e.g. multicarts, incomplete dumps).

      @param file    The complete ROM file
      @param offset  The position of the image in the file
    */
    void setFile(ByteSpan file, size_t offset = 0);

    /**
      Get the complete ROM file, including all changes made to the image.
    */
    ByteArray getFile() const;

    /**
      Get the position of the image in the ROM file.
    */
    size_t getFileOffset() const { return myFileOffset; }

    /**
      Get what is currently mapped into the cart's address space.  Must not be
      called before the cart is installed.  Single hotspots which return other
      data are ignored.

      @return  The windows, sorted by address, without gaps or overlaps
    */
    virtual AddressWindows addressWindows() const;

    /**
      Find the window an address belongs to.

      @param address  The address (or a mirror) to query
      @return  The window, or nullopt if the address is outside of the cart
    */
    std::optional<AddressWindow> findWindow(uInt16 address) const;

    /**
      Get a descriptor for the cart name.

      @return The name of the cart
    */
    virtual string name() const = 0;

    /**
      Informs the cartridge about the name of the nvram file it will
      use; not all carts support this.

      @param path  The full path of the nvram file
    */
    virtual void setNVRamFile(string_view path) { }

    /**
      Thumbulator only supports 16-bit ARM code.  Some Harmony/Melody drivers,
      such as BUS and CDF, feature 32-bit ARM code subroutines.  This is used
      to pass values back to the cartridge class to emulate those subroutines.
    */
    virtual uInt32 thumbCallback(uInt8 function, uInt32 value1, uInt32 value2) { return 0; }

    virtual uInt8 overdrivePeek(uInt16 address, uInt8 value) { return value; }

    virtual uInt8 overdrivePoke(uInt16 address, uInt8 value) { return value; }

    virtual bool doesBusStuffing() { return false; }

  #ifdef DEBUGGER_SUPPORT
    /**
      Get optional debugger widget responsible for displaying info about the cart.
      This can be used when the debugWidget runs out of space.
    */
    virtual CartDebugWidget* infoWidget(GuiObject* boss, const GUI::Font& lfont,
                                        const GUI::Font& nfont)
    {
      return nullptr;
    }

    /**
      Get debugger widget responsible for accessing the inner workings
      of the cart.  This must be overridden and implemented by each specific
      cart type, since the bankswitching/inner workings of each cart type can
      be very different from each other.
    */
    virtual CartDebugWidget* debugWidget(GuiObject* boss, const GUI::Font& lfont,
                                         const GUI::Font& nfont) = 0;
  #endif

  protected:
    /**
      Get a random value to use when a read from the write port happens.
      Sometimes a RWP means that RAM should be overwritten, sometimes not.

      Internally, this method also keeps track of illegal accesses.

      @param dest     The location to place the value, when an overwrite should happen
      @param address  The address of the illegal read
      @return  The value read, whether it is overwritten or not
    */
    uInt8 peekRAM(uInt8& dest, uInt16 address);

    /**
      Use the given value when writing to RAM.

      Internally, this method also keeps track of legal accesses, and removes
      them from the illegal list.

      @param dest     The final location (including address) to place the value
      @param address  The address of the legal write
      @param value    The value to write to the given address
    */
    void pokeRAM(uInt8& dest, uInt16 address, uInt8 value);

    /**
      Create an array that holds code-access information for every byte
      of the ROM (indicated by 'size').  Note that this is only used by
      the debugger, and is unavailable otherwise.

      @param size  The size of the code-access array to create
    */
    void createRomAccessArrays(size_t size);

    /**
      Fill the given RAM array with (possibly random) data.

      @param arr  Span of the RAM array
      @param val  If provided, the value to store in the RAM array
    */
    void initializeRAM(ByteMSpan arr, uInt8 val = 0) const;

    /**
      Set the start bank to be used when the cart is reset.  This method
      will take both randomization and properties settings into account.
      See the actual method for more information on the logic used.

      NOTE: If this method is used, it *must* be called from the cart reset()
            method, *not* from the c'tor.

      @param defaultBank  The default bank to use during reset, if
                          randomization or properties aren't being used

      @return  The bank number that was determined
    */
    uInt16 initializeStartBank(uInt16 defaultBank);

    /**
      Checks if initial RAM randomization is enabled.

      @return  Whether the initial RAM should be randomized
    */
    bool randomInitialRAM() const;

    /**
      Checks if startup bank randomization is enabled.

      @return  Whether the startup bank(s) should be randomized
    */
    virtual bool randomStartBank() const;

  protected:
    // Settings class for the application
    const Settings& mySettings;

    // Look up table for separate image scopes (if any)
    std::map<ImageScope, ByteSpan> myImageScopes;

    // The position of the image in the ROM file, for types which skip a header
    size_t myFileOffset{0};

    // Indicates if the bank has changed somehow (a bankswitch has occurred)
    bool myBankChanged{true};

    // The array containing information about every byte of ROM indicating
    // whether it is used as code, data, graphics etc.
    std::unique_ptr<Device::AccessType[]> myRomAccessBase;

    // The arrays containing information about every byte of ROM indicating
    // how often it is accessed.
    std::unique_ptr<Device::AccessCounter[]> myRomCodePeekCounter;
    std::unique_ptr<Device::AccessCounter[]> myRomDataPeekCounter;
    std::unique_ptr<Device::AccessCounter[]> myRomPokeCounter;

    // Contains address of illegal RAM write access or 0
    uInt16 myRamWriteAccess{0};

    // Total size of ROM access area (might include RAM too)
    uInt32 myAccessSize{0};

  #ifdef DEBUGGER_SUPPORT
    // Sizes of access counter data sets for specific ImageScopes
    std::map<ImageScope, uInt32> myRomAccessSizes;
    // Offsets for access counter data sets for specific ImageScopes,
    // relative to the start of the corresponding ROM image part
    // retrieved by getImage(scope)
    std::map<ImageScope, uInt32> myRomAccessOffsets;
    // Internal offsets to use for handing out ROM image parts by
    // getImage(scope) relative to the full myImage (getImage(FULL))
    std::map<ImageScope, uInt32> myRomOffsets;

    // Size of RAM access counters delivered by getRam***Counter()
    uInt32 myRamAccessSize{0};
    // Offset of RAM access counters delivered by getRam***Counter()
    uInt32 myRamPeekAccessOffset{0};
    uInt32 myRamPokeAccessOffset{0};
  #endif

    // Callback to output messages
    messageCallback myMsgCallback{nullptr};

    // Semi-random values to use when a read from write port occurs
    std::array<uInt8, 256> myRWPRandomValues{};

    // If myRandomHotspots is true, peeks to hotspots return semi-random values.
    bool myRandomHotspots{false};

    // Used when we want the display format the console is running in
    DisplayFormatFunc myDisplayFormatFunc{[] { return string{"NTSC"}; }};

  private:
  #ifdef DEBUGGER_SUPPORT
    /**
      Get the mirror a bank is mostly used in.

      @param bank  The bank to query, RAM banks included
      @param PC    An address in the bank, which counts as one access (optional)
      @return  The highest 3 address bits
    */
    uInt16 bankMirror(uInt16 bank, uInt16 PC = 0) const;
  #endif

  private:
    // The startup bank to use (where to look for the reset vector address)
    uInt16 myStartBank{0};

    // Contains various info about this cartridge
    // This needs to be stored separately from child classes, since
    // sometimes the information in both do not match
    // (ie, detected type could be '2in1' while name of cart is '4K')
    string myAbout, myDetectedType, myMultiCartID;

    // The ROM file, followed by the padding of the image; empty if the image
    // is the whole file
    ByteArray myFile;
    size_t myFileSize{0};

    // Used when we want the 'Cartridge.StartBank' ROM property
    StartBankFromPropsFunc myStartBankFromPropsFunc;

    // Used to answer whether an access in the last instruction cycle
    // generated an illegal read RAM access. Contains address of illegal
    // access.
    ShortArray myRamReadAccesses;

    // Following constructors and assignment operators not supported
    Cartridge() = delete;
    Cartridge(const Cartridge&) = delete;
    Cartridge(Cartridge&&) = delete;
    Cartridge& operator=(const Cartridge&) = delete;
    Cartridge& operator=(Cartridge&&) = delete;
};

#endif  // CARTRIDGE_HXX
