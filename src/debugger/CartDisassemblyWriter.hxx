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

#ifndef CART_DISASSEMBLY_WRITER_HXX
#define CART_DISASSEMBLY_WRITER_HXX

class CartDebug;

#include "bspf.hxx"
#include "Debugger.hxx"

class CartDisassemblyWriter
{
  public:
    explicit CartDisassemblyWriter(CartDebug& cartDebug);
    ~CartDisassemblyWriter() = default;

    /**
      Save a DASM-compatible disassembly of the ROM to the given path.
      If path is empty, a default path is constructed from the ROM name.

      @param path  Output file path (optional; .asm extension appended if missing)
      @return      Status message suitable for display in the debugger
    */
    string save(string path = {});

  private:
    /**
      Get the address to use for a ROM bank: where it was last seen, else where
      it can be mapped.
    */
    uInt16 bankAddress(uInt16 bank) const;

    /**
      Get the ROM file and the position of the program in it.  If the program
      is only a copy (AR), just use that instead.
    */
    void loadFile();

    /**
      Get the position of a bank in the ROM file.

      @param bank     The ROM bank
      @param address  The start address of the bank
      @return  The position, which is negative if the file doesn't have the
               first bytes; nullopt if there is no fixed relation
    */
    std::optional<Int32> bankPosition(uInt16 bank, uInt16 address) const;

    /**
      Format a part of the ROM file which doesn't belong to any bank.

      @param start  The position of the first byte
      @param end    The position after the last byte
    */
    string fileData(size_t start, size_t end) const;

    /**
      Copy a ROM bank and what is known about it, without switching banks or
      recording the accesses.

      @param bank     The bank to copy
      @param address  The address to use for the bank
    */
    Debugger::BankView copyBank(uInt16 bank, uInt16 address) const;

  private:
    CartDebug& myCartDebug;

    // The ROM file, and where the program (all banks) starts in it
    ByteArray myFile;
    Int32 myProgramStart{0};

  private:
    // Following constructors and assignment operators not supported
    CartDisassemblyWriter() = delete;
    CartDisassemblyWriter(const CartDisassemblyWriter&) = delete;
    CartDisassemblyWriter(CartDisassemblyWriter&&) = delete;
    CartDisassemblyWriter& operator=(const CartDisassemblyWriter&) = delete;
    CartDisassemblyWriter& operator=(CartDisassemblyWriter&&) = delete;
};

#endif  // CART_DISASSEMBLY_WRITER_HXX
