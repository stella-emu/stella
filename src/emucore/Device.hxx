//============================================================================
//
// MM     MM  6666  555555  0000   2222
// MMMM MMMM 66  66 55     00  00 22  22
// MM MMM MM 66     55     00  00     22
// MM  M  MM 66666  55555  00  00  22222  --  "A 6502 Microprocessor Emulator"
// MM     MM 66  66     55 00  00 22
// MM     MM 66  66 55  55 00  00 22
// MM     MM  6666   5555   0000  222222
//
// Copyright (c) 1995-2027 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#ifndef DEVICE_HXX
#define DEVICE_HXX

class System;

#include "bspf.hxx"
#include "BitmaskEnum.hxx"
#include "ConsoleTiming.hxx"
#include "Serializable.hxx"

/**
  Abstract base class for devices which can be attached to a 6502
  based system.

  @author  Bradford W. Mott
*/
class Device : public Serializable
{
  public:
    enum class AccessType: uInt16 {
      NONE        = 0,
      REFERENCED  = Bitmask::bit<AccessType>(0), /* 0x01, code somewhere in the program references it,
                               i.e. LDA $F372 referenced $F372 */
      VALID_ENTRY = Bitmask::bit<AccessType>(1), /* 0x02, addresses that can have a label placed in front of it.
                               A good counterexample would be "FF00: LDA $FE00"; $FF01
                               would be in the middle of a multi-byte instruction, and
                               therefore cannot be labelled. */

      // The following correspond to specific types that can be set within the
      // debugger, or specified in a Distella cfg file, and are listed in order
      // of increasing hierarchy
      //
      ROW   = Bitmask::bit<AccessType>(2),  // 0x004, all other addresses
      DATA  = Bitmask::bit<AccessType>(3),  // 0x008, addresses loaded into registers other than GRPx / PFx / COLUxx, AUDxx
      AUD   = Bitmask::bit<AccessType>(4),  // 0x010, addresses loaded into audio registers
      BCOL  = Bitmask::bit<AccessType>(5),  // 0x020, addresses loaded into COLUBK register
      PCOL  = Bitmask::bit<AccessType>(6),  // 0x040, addresses loaded into COLUPF register
      COL   = Bitmask::bit<AccessType>(7),  // 0x080, addresses loaded into COLUPx registers
      PGFX  = Bitmask::bit<AccessType>(8),  // 0x100, addresses loaded into PFx registers
      GFX   = Bitmask::bit<AccessType>(9),  // 0x200, addresses loaded into GRPx registers
      TCODE = Bitmask::bit<AccessType>(10), // 0x400, (tentative) disassemble-able code segments
      CODE  = Bitmask::bit<AccessType>(11), // 0x800, disassemble-able code segments
      // special bits for address
      HADDR = 0xe000U, // highest 3 address bits
      // special type for poke()
      WRITE = TCODE    // 0x200, address written to
    };
    // Exposes NONE, CODE, DATA, etc. as Device::NONE, Device::CODE, etc.
    using enum AccessType;

    // Reinterpret an address's top 3 bits (see HADDR above) as access flags;
    // peek()/poke() OR this into the recorded flags so the debugger can later
    // tell which mirror of a mirrored address was actually hit. Defined below,
    // after is_enum_v<AccessType> is specialized.
    [[nodiscard]] static constexpr AccessType addrBits(uInt16 addr) noexcept;

    // Add the flags of an access to the recorded ones.  The address bits are
    // replaced, since combining those of two mirrors would give a third one.
    static constexpr void recordAccess(AccessType& recorded, AccessType flags,
                                       uInt16 addr) noexcept;

    // Extract the HADDR field (top 3 address bits, see HADDR above) back out
    // as a small 0-7 index, e.g. for bucketing accesses by address mirror.
    [[nodiscard]] static constexpr uInt16 haddrIndex(AccessType flags) noexcept;

    using AccessCounter = uInt32;

  public:
    Device() = default;
    ~Device() override = default;

  public:
    /**
      Reset device to its power-on state.

      *DO NOT* call this method until the device has been attached to
      the System.  In fact, it should never be necessary to call this
      method directly at all.
    */
    virtual void reset() = 0;

    /**
      Notification method invoked by the system when the console type
      has changed.  It may be necessary to override this method for
      devices that want to know about console changes.

      @param timing  Enum representing the new console type
    */
    virtual void consoleChanged(ConsoleTiming timing) { }

    /**
      Install device in the specified system.  Invoked by the system
      when the device is attached to it.

      @param system The system the device should install itself in
    */
    virtual void install(System& system) = 0;

    /**
      Save the current state of this device to the given Serializer.

      @param out  The Serializer object to use
      @return  False on any errors, else true
    */
    bool save(Serializer& out) const override = 0;

    /**
      Load the current state of this device from the given Serializer.

      @param in  The Serializer object to use
      @return  False on any errors, else true
    */
    bool load(Serializer& in) override = 0;

  public:
    /**
      Get the byte at the specified address

      @return The byte at the specified address
    */
    virtual uInt8 peek(uInt16 address) = 0;

    /**
      Get the byte at the specified address without disturbing the emulation
      (e.g. for the debugger).  Devices whose peek() has side-effects must
      override this.

      @return The byte at the specified address
    */
    virtual uInt8 peekOob(uInt16 address) { return peek(address); }

    /**
      Change the byte at the specified address to the given value

      @param address The address where the value should be stored
      @param value The value to be stored at the address

      @return  True if the poke changed the device address space, else false
    */
    virtual bool poke(uInt16 address, uInt8 value) { return false; }

    /**
      Change the byte at the specified address on behalf of the user (e.g. from
      the debugger).  The write itself takes effect; anything the emulated
      program would trigger just by using the address (hotspots) should not.

      @param address The address where the value should be stored
      @param value The value to be stored at the address

      @return  True if the poke changed the device address space, else false
    */
    virtual bool pokeOob(uInt16 address, uInt8 value) { return poke(address, value); }

  #ifdef DEBUGGER_SUPPORT
    /**
      Query the given address for its access flags

      @param address The address to modify
    */
    virtual AccessType getAccessFlags(uInt16 address) const { return AccessType::NONE; }

    /**
      Change the given address type to use the given access flags

      @param address The address to modify
      @param flags   A bitfield of AccessType directives for the given address
    */
    virtual void setAccessFlags(uInt16 address, AccessType flags) { }

    /**
      Increase the given address's access counter

      @param address The address to modify
      @param flag    One flag indicating the kind of access (e.g. CODE, DATA, WRITE)
    */
    virtual void increaseAccessCounter(uInt16 address, AccessType flag = NONE) { }

    /**
      Query the access counters

      @return  The access counters as comma separated string
    */
    virtual string getAccessCounters() const { return ""; }
  #endif

  protected:
    /// Pointer to the system the device is installed in or the null pointer
    System* mySystem{nullptr};

  private:
    // Following constructors and assignment operators not supported
    Device(const Device&) = delete;
    Device(Device&&) = delete;
    Device& operator=(const Device&) = delete;
    Device& operator=(Device&&) = delete;
};

template<> inline constexpr bool Bitmask::is_enum_v<Device::AccessType> = true;

FORCE_INLINE constexpr Device::AccessType Device::addrBits(uInt16 addr) noexcept {
  return Bitmask::from_underlying<AccessType>(addr & Bitmask::to_underlying(HADDR));
}

FORCE_INLINE constexpr void Device::recordAccess(AccessType& recorded,
    AccessType flags, uInt16 addr) noexcept {
  recorded = (recorded & ~HADDR) | flags | addrBits(addr);
}

FORCE_INLINE constexpr uInt16 Device::haddrIndex(AccessType flags) noexcept {
  return Bitmask::to_underlying(flags & HADDR) >> 13U;
}

#endif  // DEVICE_HXX
