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

#include "bspf.hxx"
#include "Base.hxx"
#include "Cart.hxx"
#include "CartDebug.hxx"
#include "Console.hxx"
#include "Debugger.hxx"
#include "DebuggerParser.hxx"
#include "Device.hxx"
#include "DiStella.hxx"
#include "FSNode.hxx"
#include "OSystem.hxx"
#include "System.hxx"
#include "Version.hxx"
#include "CartDisassemblyWriter.hxx"

using Common::Base;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartDisassemblyWriter::CartDisassemblyWriter(CartDebug& cartDebug)
  : myCartDebug{cartDebug}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 CartDisassemblyWriter::bankAddress(uInt16 bank) const
{
  const Cartridge& cart = myCartDebug.myConsole.cartridge();
  const uInt16 offset = myCartDebug.myBankInfo[bank].offset;

  if(offset && myCartDebug.mySystem.addressBits() != 16)
    return offset;
  if(cart.segmentCount() == 1)
    return cart.bankAddress(bank, 0xFFFF);

  return 0xF000U | cart.bankAddress(bank);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartDisassemblyWriter::loadFile()
{
  const Cartridge& cart = myCartDebug.myConsole.cartridge();
  const ByteSpan image = cart.getImage(),
                 program = cart.getImage(Cartridge::ImageScope::PROGRAM);
  const std::less_equal<> before;

  if(!program.empty() && before(image.data(), program.data()) &&
     before(program.data() + program.size(), image.data() + image.size()))
  {
    myFile = cart.getFile();
    myProgramStart = I32(cart.getFileOffset() + (program.data() - image.data()));
  }
  else
  {
    myFile.assign(program.begin(), program.end());
    myProgramStart = 0;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::optional<Int32> CartDisassemblyWriter::bankPosition(uInt16 bank, uInt16 address) const
{
  const Cartridge& cart = myCartDebug.myConsole.cartridge();
  const Int32 size = I32(myCartDebug.myBankInfo[bank].size);

  if(cart.romBankCount() > 1)
    return myProgramStart + bank * size;

  // All parts of the file in the bank must have the same distance to it
  const Int32 start = address & myCartDebug.mySystem.addressMask();
  std::optional<Int32> position;
  for(const auto& window: cart.addressWindows())
    if(const Int32 distance = window.start - start;
       window.source == Cartridge::WindowSource::PROGRAM &&
       distance >= 0 && distance < size)
    {
      const Int32 p = myProgramStart + I32(window.offset) - distance;
      if(position && *position != p)
        return std::nullopt;
      position = p;
    }
  return position;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Debugger::BankView CartDisassemblyWriter::copyBank(uInt16 bank, uInt16 address) const
{
  System& system = myCartDebug.mySystem;
  const Cartridge& cart = myCartDebug.myConsole.cartridge();
  const auto position = bankPosition(bank, address);
  const uInt32 size = U32(myCartDebug.myBankInfo[bank].size);
  Debugger::BankView view;

  // Banks can be incomplete in the file
  const auto fileByte = [&](uInt32 i) -> uInt8 {
    const Int32 pos = position ? *position + I32(i) : -1;
    return pos >= 0 && std::cmp_less(pos, myFile.size()) ? myFile[U32(pos)] : 0;
  };

  view.start = address & system.addressMask();
  view.data.reserve(size);
  view.flags.reserve(size);
  view.counters.reserve(size);

  // A single bank is always mapped, and doesn't have to be a part of the file
  if(cart.romBankCount() == 1)
  {
    for(uInt32 addr = address; addr < address + size; ++addr)
    {
      view.data.push_back(system.peekOob(U16(addr)));
      view.flags.push_back(system.getAccessFlags(U16(addr)));
      view.counters.push_back(system.getAccessCounter(U16(addr)));
    }
    if(!position)
      return view;
  }
  else
    for(uInt32 i = 0; i < size; ++i)
    {
      view.data.push_back(fileByte(i));
      view.flags.push_back(myCartDebug.getBankAccessFlags(bank, U16(i)));
      view.counters.push_back(cart.getBankAccessCounter(bank, U16(i)));
    }

  // Except for RAM banks, cart RAM hides the same part of each bank; the flags
  // there belong to the RAM, and these bytes are never code
  for(const auto& window: cart.addressWindows())
  {
    if(window.source != Cartridge::WindowSource::RAM ||
       cart.getBank(window.start) >= cart.romBankCount())
      continue;

    const uInt32 end = std::min<uInt32>(window.start + window.size, view.start + size);
    for(uInt32 addr = std::max(window.start, view.start); addr < end; ++addr)
    {
      const uInt32 i = addr - view.start;
      const uInt8 value = fileByte(i);
      // Code can run in RAM which was loaded from the file
      const bool isCode = value == view.data[i] && cart.romBankCount() == 1 &&
        Bitmask::Enum{view.flags[i]}.any_of(Device::CODE);

      view.data[i] = value;
      if(!isCode)
      {
        view.flags[i] = Device::DATA;
        view.counters[i] = 0;
      }
    }
  }
  return view;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDisassemblyWriter::fileData(size_t start, size_t end) const
{
  static constexpr size_t BYTES_PER_LINE = 8;

  string out = std::format(
      "\n\n;***********************************************************\n"
      ";      Data outside of the banks (${}-${} in the file)\n"
      ";***********************************************************\n\n"
      "    SEG     CODE\n"
      "{}"
      "    ORG     ${}\n\n",
      Base::hexN(I32(start), 6), Base::hexN(I32(end - 1), 6),
      start > 0 ? "    REND\n" : "",
      Base::hexN(I32(start), start > 0xFFFF ? 6 : 4));

  for(size_t pos = start; pos < end; pos += BYTES_PER_LINE)
  {
    string bytes;
    for(size_t i = pos; i < std::min(pos + BYTES_PER_LINE, end); ++i)
      bytes += std::format("{}${}", i > pos ? "," : "", Base::hex2(myFile[i]));

    out += std::format("    .byte   {:<32}; ${}\n", bytes, Base::hexN(I32(pos), 6));
  }
  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDisassemblyWriter::save(string path)
{
  // We can't print the header to the disassembly until it's actually
  // been processed; therefore buffer output to a string first
  string buf;

  // Use specific settings for disassembly output
  // This will most likely differ from what you see in the debugger
  DiStella::Settings settings;
  settings.gfxFormat = DiStella::settings.gfxFormat;
  settings.resolveCode = true;
  settings.showAddresses = false;
  settings.aFlag = false; // Otherwise DASM gets confused
  settings.fFlag = DiStella::settings.fFlag;
  settings.bytesWidth = 8+1;  // same as Stella debugger
  settings.bFlag = DiStella::settings.bFlag; // process break routine (TODO)

  CartDebug::Disassembly disasm;
  disasm.list.reserve(2048);
  const Cartridge& cart = myCartDebug.myConsole.cartridge();
  const uInt16 romBankCount = cart.romBankCount();
  const bool multiBank = romBankCount > 1;

  // Several illegal opcodes can share a mnemonic; DASM only creates one of them,
  // so write the others as data
  const auto codeLine = [](const CartDebug::DisassemblyTag& tag) -> string
  {
    static constexpr std::array<uInt8, 24> duplicates = {
      0x1a, 0x2b, 0x34, 0x3a, 0x3c, 0x44, 0x54, 0x5a, 0x5c, 0x64, 0x74, 0x7a,
      0x7c, 0x82, 0x89, 0xc2, 0xd4, 0xda, 0xdc, 0xe2, 0xeb, 0xf4, 0xfa, 0xfc
    };
    if(tag.bytes.empty() ||
       !std::ranges::contains(duplicates, std::stoi(tag.bytes, nullptr, 16)))
      return tag.disasm;

    string line = ".byte   $";
    for(const char c: tag.bytes)
      if(c == ' ')
        line += ",$";
      else
        line += c;
    return line + " ;" + tag.disasm;
  };

  // Position in the ROM file up to which everything is written
  size_t written = 0;
  bool allPlaced = true;

  loadFile();

  // Only use copies, so that nothing in the debugger changes
  CartDebug::AddrTypeArray disLabels{}, disDirectives{};
  CartDebug::ReservedEquates reserved;
  const auto userLabels = myCartDebug.myUserLabels;
  const auto userAddresses = myCartDebug.myUserAddresses;

  // Get each bank's true RORG base regardless of whether that bank has been
  // visited during emulation (info.offset is only reliable for visited banks;
  // unvisited banks leave it as 0).
  vector<uInt16> bankOrigins(romBankCount);
  for(uInt16 b = 0; b < romBankCount; ++b)
    bankOrigins[b] = bankAddress(b);

  // Detect whether any two banks have overlapping RORG ranges.  When they do,
  // plain RORG-relative labels (e.g. LF103) would collide across banks, so we
  // encode the bank index into the upper 16 bits of orgBase and use a 5/6-digit
  // label format (e.g. L00F103 / L01F103) to guarantee uniqueness.
  bool needsExtendedLabels = false;
  for(uInt16 b1 = 0; b1 < romBankCount && !needsExtendedLabels; ++b1)
  {
    const size_t size1 = myCartDebug.myBankInfo[b1].size;
    for(uInt16 b2 = b1 + 1; b2 < romBankCount; ++b2)
    {
      const size_t size2 = myCartDebug.myBankInfo[b2].size;
      if(bankOrigins[b1] < bankOrigins[b2] + size2 &&
         bankOrigins[b2] < bankOrigins[b1] + size1)
      {
        needsExtendedLabels = true;
        break;
      }
    }
  }

  // JTZ: SEG.U makes only sense if we want to define the SC-RAM constants
  // before the actual code, which would be here. IMO we should not get that
  // complicated.

  for(int bank = 0; std::cmp_less(bank, romBankCount); ++bank)
  {
    // DiStella reads the bank through the debugger; the cart isn't switched, since
    // some types only allow that once
    myCartDebug.myDebugger.setBankView(copyBank(U16(bank), bankOrigins[bank]));

    CartDebug::BankInfo info = myCartDebug.myBankInfo[bank];
    info.offset = bankOrigins[bank];

    // Seed the address list for banks not yet visited during emulation so
    // DiStella has a valid entry point.  The reset vector in the currently-
    // mapped bank is the best static approximation we have.
    if(info.addressList.empty())
    {
      const uInt16 seed = myCartDebug.myDebugger.dpeek(0xFFFC, Device::DATA);
      info.addressList.push_back(seed >= 0x1000 ? seed : info.offset);
    }

    // The bank may have been seen at other addresses
    for(auto& address: info.addressList)
      address = U16(info.offset + address % info.size);
    for(auto& directive: info.directiveList)
      myCartDebug.rebaseDirective(directive, info.offset, info.size);

    // Leave out the start of a bank if it isn't in the file, e.g. only RAM
    size_t start = written;
    const auto position = bankPosition(U16(bank), info.offset);
    if(position)
    {
      const Int32 first = std::max(0, -*position);
      if(first > 0)
      {
        info.offset = U16(info.offset + first);
        info.size -= first;

        std::erase_if(info.addressList, [&](uInt16 a) { return a < info.offset; });
        std::erase_if(info.directiveList, [&](const auto& d) { return d.end < info.offset; });
        for(auto& directive: info.directiveList)
          directive.start = std::max(directive.start, info.offset);
        if(info.addressList.empty())
          info.addressList.push_back(info.offset);
      }
      start = *position + first;
      if(start > written)
        buf += fileData(written, start);
    }
    // The position in the file matters if there is anything besides this bank
    const bool useRorg = multiBank || (position && info.size < myFile.size());

    if(multiBank)
    {
      settings.useOrgLabels = true;
      settings.labelDigits = needsExtendedLabels
          ? (romBankCount <= 16 ? 5 : 6)
          : 4;
      // JTZ: here the code makes a mistake.
      // - the bankorigins must not affect absolute addresses (this was also a problem
      //   in the old code)
      // - labels outside the current bank (e.g. hotspots, SC-RAM, references to other
      //   banks in segmented schemes) must have their individual bank label extension
      //   This won't work with the current, naive approach but is much more complicated!
      settings.orgBase = needsExtendedLabels
          ? bankOrigins[bank] + U32(bank) * 0x10000
          : bankOrigins[bank];
    }

    buf += std::format("\n\n;***********************************************************\n;      Bank {}", bank);
    if(multiBank)
      buf += std::format(" / 0..{}", romBankCount - 1);
    buf += "\n;***********************************************************\n\n";

    // Disassemble bank with save-specific settings
    disasm.list.clear();
    const DiStella distella(myCartDebug, disasm.list, info, settings,
                            disLabels, disDirectives, reserved);

    if(reserved.breakFound)
    {
      const uInt16 address = myCartDebug.myDebugger.dpeek(0xfffe);

      // Not done with addLabel(), since that also affects the listing
      if(CartDebug::addressType(address) == CartDebug::AddrType::ROM)
      {
        const string label = myCartDebug.uniqueLabel("Break");

        myCartDebug.myUserAddresses.emplace(label, address);
        myCartDebug.myUserLabels.emplace(address, label);
      }
    }

    buf += "    SEG     CODE\n";

    if(!useRorg)
      buf += std::format("    ORG     ${}\n\n", Base::hex4(info.offset));
    else
    {
      buf += std::format("    ORG     ${}\n",
                         Base::hexN(I32(start), start > 0xFFFF ? 6 : 4));
      buf += std::format("    RORG    ${}\n\n", Base::hex4(info.offset));
    }

    written = start + info.size;
    allPlaced = allPlaced && position;

    // Format in 'distella' style
    for(const auto& tag: disasm.list)
    {
      // Add label (if any)
      if(!tag.label.empty())
        buf += std::format("{:<4}\n", tag.label);
      buf += "    ";

      switch(tag.type)
      {
        case Device::CODE:
        {
          buf += std::format("{:<32}{}{}{}", codeLine(tag),
            tag.ccount.substr(0, 5), tag.ctotal, tag.ccount.substr(5, 2));
          if(tag.disasm.contains("WSYNC"))
            buf += "\n;---------------------------------------";
          break;
        }

        case Device::ROW:
          buf += std::format(".byte   {:<32}; ${} (*)", tag.disasm.substr(6, 8*4-1),
                             Base::hex4(tag.address));
          break;

        case Device::GFX:
          buf += ".byte   ";
          buf += (settings.gfxFormat == Base::Fmt::_2 ? "%" : "$");
          buf += tag.bytes;
          buf += " ; |";
          for(int c = 12; c < 20; ++c)
            buf += (tag.disasm[c] == '\x1e') ? '#' : ' ';
          buf += std::format("{:<13}${} (G)", "|", Base::hex4(tag.address));
          break;

        case Device::PGFX:
          buf += ".byte   ";
          buf += (settings.gfxFormat == Base::Fmt::_2 ? "%" : "$");
          buf += tag.bytes;
          buf += " ; |";
          for(int c = 12; c < 20; ++c)
            buf += (tag.disasm[c] == '\x1f') ? '*' : ' ';
          buf += std::format("{:<13}${} (P)", "|", Base::hex4(tag.address));
          break;

        case Device::COL:
          buf += std::format(".byte   {:<32}; ${} (C)", tag.disasm.substr(6, 15),
                             Base::hex4(tag.address));
          break;

        case Device::PCOL:
          buf += std::format(".byte   {:<32}; ${} (CP)", tag.disasm.substr(6, 15),
                             Base::hex4(tag.address));
          break;

        case Device::BCOL:
          buf += std::format(".byte   {:<32}; ${} (CB)", tag.disasm.substr(6, 15),
                             Base::hex4(tag.address));
          break;

        case Device::AUD:
          buf += std::format(".byte   {:<32}; ${} (A)", tag.disasm.substr(6, 8 * 4 - 1),
                             Base::hex4(tag.address));
          break;

        case Device::DATA:
          buf += std::format(".byte   {:<32}; ${} (D)", tag.disasm.substr(6, 8 * 4 - 1),
                             Base::hex4(tag.address));
          break;

        case Device::NONE:
        default:
          break;
      }
      buf += '\n';
    }
  }
  myCartDebug.myDebugger.setBankView(std::nullopt);

  if(allPlaced && written < myFile.size())
  {
    buf += fileData(written, myFile.size());
    written = myFile.size();
  }

  // Some boilerplate, similar to what DiStella adds
  const auto timeinfo = BSPF::localTime();
  std::ostringstream out;
  out << "; Disassembly of " << myCartDebug.myOSystem.romFile().getShortPath() << "\n"
      << "; Disassembled " << std::put_time(&timeinfo, "%c\n")
      << "; Using Stella " << STELLA_VERSION << "\n;\n"
      << "; ROM properties name : "
      << myCartDebug.myConsole.properties().get(PropType::Cart_Name) << "\n"
      << "; ROM properties MD5  : "
      << myCartDebug.myConsole.properties().get(PropType::Cart_MD5) << "\n"
      << "; Bankswitch type     : " << cart.about() << "\n;\n"
      << "; Legend: *  = CODE not yet run (tentative code)\n"
      << ";         ~  = self-modifying code (address has been both executed and written)\n"
      << ";         D  = DATA directive (referenced in some way)\n"
      << ";         G  = GFX directive, shown as '#' (stored in player, missile, ball)\n"
      << ";         P  = PGFX directive, shown as '*' (stored in playfield)\n"
      << ";         C  = COL directive, shown as color constants (stored in player color)\n"
      << ";         CP = PCOL directive, shown as color constants (stored in playfield color)\n"
      << ";         CB = BCOL directive, shown as color constants (stored in background color)\n"
      << ";         A  = AUD directive (stored in audio registers)\n"
      << ";         i  = indexed accessed only\n"
      << ";         c  = used by code executed in RAM\n"
      << ";         s  = used by stack\n"
      << ";         !  = page crossed, 1 cycle penalty\n"
      << "\n    processor 6502\n\n";

  // Bankswitch equates for multi-bank ROMs
  if(multiBank)
  {
    const uInt16 hs = cart.hotspot();
    if(hs >= 0x1000)
    {
      out << "\n;-----------------------------------------------------------\n"
          << ";      Bankswitch equates\n"
          << ";-----------------------------------------------------------\n\n";
      for(uInt16 b = 0; b < romBankCount; ++b)
        out << std::format("{:<16}= ${}\n", "BANK" + std::to_string(b),
                           Base::hex4(hs + b));
      out << "\n";
    }
  }

  out << "\n;-----------------------------------------------------------\n"
      << ";      Color constants\n"
      << ";-----------------------------------------------------------\n\n";

  if(myCartDebug.myConsole.timing() == ConsoleTiming::ntsc)
  {
    static constexpr std::array<string_view, 16> NTSC_COLOR = {
      "BLACK", "YELLOW", "BROWN", "ORANGE",
      "RED", "MAUVE", "VIOLET", "PURPLE",
      "BLUE", "BLUE_CYAN", "CYAN", "CYAN_GREEN",
      "GREEN", "GREEN_YELLOW", "GREEN_BEIGE", "BEIGE"
    };

    for(uInt32 i = 0; i < 16; ++i)
      out << std::format("{:<16} = ${}\n", NTSC_COLOR[i], Base::hex2(i << 4U));
  }
  else if(myCartDebug.myConsole.timing() == ConsoleTiming::pal)
  {
    static constexpr std::array<string_view, 16> PAL_COLOR = {
      "BLACK0", "BLACK1", "YELLOW", "GREEN_YELLOW",
      "ORANGE", "GREEN", "RED", "CYAN_GREEN",
      "MAUVE", "CYAN", "VIOLET", "BLUE_CYAN",
      "PURPLE", "BLUE", "BLACKE", "BLACKF"
    };

    for(uInt32 i = 0; i < 16; ++i)
      out << std::format("{:<16} = ${}\n", PAL_COLOR[i], Base::hex2(i << 4U));
  }
  else
  {
    static constexpr std::array<string_view, 8> SECAM_COLOR = {
      "BLACK", "BLUE", "RED", "PURPLE",
      "GREEN", "CYAN", "YELLOW", "WHITE"
    };

    for(uInt32 i = 0; i < 8; ++i)
      out << std::format("{:<16} = ${}\n", SECAM_COLOR[i], Base::hex1(i << 1U));
  }
  out << "\n";

  bool addrUsed = false;
  for(uInt16 addr = 0x00; addr <= 0x0F; ++addr)
    addrUsed = addrUsed || reserved.TIARead[addr]
      || Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}.any_of(Device::WRITE);
  for(uInt16 addr = 0x00; addr <= 0x3F; ++addr)
    addrUsed = addrUsed || reserved.TIAWrite[addr]
      || Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}.any_of(Device::DATA);
  for(uInt16 addr = 0x00; addr <= 0x17; ++addr)
    addrUsed = addrUsed || reserved.IOReadWrite[addr];

  if(addrUsed)
  {
    out << "\n;-----------------------------------------------------------\n"
        << ";      TIA and IO constants accessed\n"
        << ";-----------------------------------------------------------\n\n";

    // TIA read access
    for(uInt16 addr = 0x00; addr <= 0x0F; ++addr)
      if(reserved.TIARead[addr])
        out << std::format("{:<16}= ${}  ; (R)\n",
                           CartDebug::ourTIAMnemonicR[addr], Base::hex2(addr));
      else if (Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}.any_of(Device::DATA))
        out << std::format(";{:<15}= ${}  ; (Ri)\n",
                           CartDebug::ourTIAMnemonicR[addr], Base::hex2(addr));
    out << "\n";

    // TIA write access
    for(uInt16 addr = 0x00; addr <= 0x3F; ++addr)
      if(reserved.TIAWrite[addr])
        out << std::format("{:<16}= ${}  ; (W)\n",
                           CartDebug::ourTIAMnemonicW[addr], Base::hex2(addr));
      else if (Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}.any_of(Device::WRITE))
        out << std::format(";{:<15}= ${}  ; (Wi)\n",
                           CartDebug::ourTIAMnemonicW[addr], Base::hex2(addr));
    out << "\n";

    // RIOT IO access
    for(uInt16 addr = 0x00; addr <= 0x1F; ++addr)
      if(reserved.IOReadWrite[addr])
        out << std::format("{:<16}= ${}\n",
                           CartDebug::ourIOMnemonic[addr], Base::hex4(addr + 0x280));
  }

  addrUsed = false;
  for(uInt16 addr = 0x80; addr <= 0xFF; ++addr)
    addrUsed = addrUsed || reserved.ZPRAM[addr-0x80]
      || Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}.any_of(Device::DATA | Device::WRITE)
      || Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr|0x100U)}.any_of(Device::DATA | Device::WRITE);
  if(addrUsed)
  {
    bool addLine = false;
    out << "\n\n;-----------------------------------------------------------\n"
        << ";      RIOT RAM (zero-page) labels\n"
        << ";-----------------------------------------------------------\n\n";

    for(uInt16 addr = 0x80; addr <= 0xFF; ++addr)
    {
      const bool ramUsed =
        Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}
          .any_of(Device::DATA | Device::WRITE);
      const bool codeUsed =
        Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr)}
          .any_of(Device::CODE);
      const bool stackUsed =
        Bitmask::Enum{myCartDebug.mySystem.getAccessFlags(addr|0x100U)}
          .any_of(Device::DATA | Device::WRITE);

      if(reserved.ZPRAM[addr - 0x80] &&
         !myCartDebug.myUserLabels.contains(addr))
      {
        if(addLine)
          out << "\n";
        out << std::format("{:<16}= ${}{}\n", CartDebug::ourZPMnemonic[addr - 0x80],
          Base::hex2(addr),
          (stackUsed || codeUsed)
            ? std::format("; ({}{})", codeUsed ? "c" : "", stackUsed ? "s" : "")
            : std::string{});
        addLine = false;
      }
      else if(ramUsed || codeUsed || stackUsed)
      {
        if(addLine)
          out << "\n";
        out << std::format("{:<18}${}  ({}{}{})\n", ";", Base::hex2(addr),
          ramUsed ? "i" : "", codeUsed ? "c" : "", stackUsed ? "s" : "");
        addLine = false;
      }
      else
        addLine = true;
    }
  }

  if(!reserved.Label.empty())
  {
    out << "\n\n;-----------------------------------------------------------\n"
        << ";      Non Locatable Labels\n"
        << ";-----------------------------------------------------------\n\n";
    for(const auto& [label, addr]: reserved.Label)
      out << std::format("{:<16}= ${}\n", label, Base::hex4(addr));
  }

  if(!myCartDebug.myUserLabels.empty())
  {
    out << "\n\n;-----------------------------------------------------------\n"
        << ";      User Defined Labels\n"
        << ";-----------------------------------------------------------\n\n";
    int max_len = 16;
    for(const auto& [addr, label]: myCartDebug.myUserLabels)
      max_len = std::max(max_len, I32(label.size()));
    for(const auto& [addr, label]: myCartDebug.myUserLabels)
      out << std::format("{:<{}}= ${}\n", label, max_len, Base::hex4(addr));
  }

  // Remove the 'Break' labels again
  myCartDebug.myUserLabels = userLabels;
  myCartDebug.myUserAddresses = userAddresses;

  // And finally, output the disassembly
  out << buf;

  if(path.empty())
    path = std::format("{}{}.asm", myCartDebug.myOSystem.userDir().getPath(),
                       myCartDebug.myConsole.properties().get(PropType::Cart_Name));
  else
    // Append default extension when missing
    if(path.find_last_of('.') == string::npos)
      path += ".asm";

  const FSNode node(path);
  try
  {
    node.write(out.view());
    if(multiBank && !cart.supportsSaveDisassembly())
      return DebuggerParser::warning(
        std::format("saved {} (multi-bank type not fully supported)",
                    node.getShortPath()));
    // Without a fixed position of the bank, the rest of the file isn't saved
    if(written < myFile.size())
      return DebuggerParser::warning(
        std::format("saved {} (only {} of {} bytes)",
                    node.getShortPath(), written, myFile.size()));
    return std::format("saved {} OK", node.getShortPath());
  }
  catch(...)
  {
    return DebuggerParser::error(std::format("Unable to save disassembly to {}",
                                             node.getShortPath()));
  }
}
