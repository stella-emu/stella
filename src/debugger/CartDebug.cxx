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
#include "System.hxx"
#include "M6502.hxx"
#include "FSNode.hxx"
#include "DiStella.hxx"
#include "Debugger.hxx"
#include "DebuggerParser.hxx"
#include "CpuDebug.hxx"
#include "OSystem.hxx"
#include "Settings.hxx"
#include "Version.hxx"
#include "Cart.hxx"
#include "CartDebug.hxx"
#include "CartDisassemblyWriter.hxx"
#include "CartDebugWidget.hxx"
#include "CartRamWidget.hxx"
#include "RomWidget.hxx"
#include "Base.hxx"
#include "Device.hxx"
#include "TIA.hxx"
#include "M6532.hxx"

using Common::Base;
using std::hex;

namespace {
  // Separates the user's directives from the detected types in config files
  constexpr string_view DETECTED_TYPES = "// Detected types, ignored by Stella";
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartDebug::CartDebug(Debugger& dbg, Console& console, const OSystem& osystem)
  : DebuggerSystem(dbg, console),
    myOSystem{osystem}
{
  // Add Zero-page RAM addresses
  myState.rport.reserve(128);
  myState.wport.reserve(128);
  myOldState.rport.reserve(128);
  myOldState.wport.reserve(128);
  for(uInt16 i = 0x80; i <= 0xFF; ++i)
  {
    myState.rport.push_back(i);
    myState.wport.push_back(i);
    myOldState.rport.push_back(i);
    myOldState.wport.push_back(i);
  }

  // Create bank information for each potential bank, and an extra one for ZP RAM
  // ROM sizes greater than 4096 indicate multi-bank ROMs, but we handle only
  // 4K pieces at a time
  // ROM sizes less than 4K use the actual value
  const auto image = myConsole.cartridge().getImage();

  BankInfo info;
  info.size = std::min<size_t>(image.size(), myConsole.cartridge().bankSize());

  myBankInfo.reserve(myConsole.cartridge().romBankCount() +
                     myConsole.cartridge().ramBankCount() + 1);
  for(uInt32 i = 0; i < myConsole.cartridge().romBankCount(); ++i)
    myBankInfo.push_back(info);

  for(uInt32 i = 0; i < myConsole.cartridge().ramBankCount(); ++i)
    myBankInfo.push_back(info);

  info.size = 128;  // ZP RAM
  myBankInfo.push_back(info);

  // We know the address for the startup bank right now
  myBankInfo[myConsole.cartridge().startBank()].addressList.push_front(
    myDebugger.dpeek(0xfffc));
  addLabel("Start", myDebugger.dpeek(0xfffc, Device::DATA));

  // Add system equates
  for(uInt16 addr = 0x00; addr <= 0x0F; ++addr)
  {
    mySystemAddresses.emplace(ourTIAMnemonicR[addr], addr);
    myReserved.TIARead[addr] = false;
  }
  for(uInt16 addr = 0x00; addr <= 0x3F; ++addr)
  {
    mySystemAddresses.emplace(ourTIAMnemonicW[addr], addr);
    myReserved.TIAWrite[addr] = false;
  }
  for(uInt16 addr = 0x280; addr <= 0x29F; ++addr)
  {
    mySystemAddresses.emplace(ourIOMnemonic[addr-0x280], addr);
    myReserved.IOReadWrite[addr-0x280] = false;
  }
  for(uInt16 addr = 0x80; addr <= 0xFF; ++addr)
  {
    mySystemAddresses.emplace(ourZPMnemonic[addr-0x80], addr);
    myReserved.ZPRAM[addr-0x80] = false;
  }

  myReserved.Label.clear();
  myDisassembly.list.reserve(2048);

  // Add settings for Distella
  DiStella::settings.gfxFormat =
    myOSystem.settings().getInt("dis.gfxformat") == 16 ? Base::Fmt::_16 : Base::Fmt::_2;
  DiStella::settings.resolveCode =
    myOSystem.settings().getBool("dis.resolve");
  DiStella::settings.showAddresses =
    myOSystem.settings().getBool("dis.showaddr");
  DiStella::settings.aFlag = false; // Not currently configurable
  DiStella::settings.fFlag = true;  // Not currently configurable
  DiStella::settings.rFlag = myOSystem.settings().getBool("dis.relocate");
  DiStella::settings.bFlag = true;  // Not currently configurable
  DiStella::settings.bytesWidth = 8+1;  // TODO - configure based on window size
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const DebuggerState& CartDebug::getState()
{
  myState.ram.clear();
  for(const auto addr: myState.rport)
    myState.ram.push_back(myDebugger.peek(addr));

  myState.bank = myDebugWidget->bankState();

  return myState;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartDebug::saveOldState()
{
  myOldState.ram.clear();
  for(const auto addr: myOldState.rport)
    myOldState.ram.push_back(myDebugger.peek(addr));

  myOldState.bank = myDebugWidget->bankState();
  myDebugWidget->saveOldState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::lastReadAddress()
{
  return mySystem.m6502().lastReadAddress();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::lastWriteAddress()
{
  return mySystem.m6502().lastWriteAddress();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::lastReadBaseAddress()
{
  return mySystem.m6502().lastReadBaseAddress();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::lastWriteBaseAddress()
{
  return mySystem.m6502().lastWriteBaseAddress();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::toString()
{
  uInt32 bytesPerLine = 0;

  switch(Base::format())
  {
    case Base::Fmt::_16:
    case Base::Fmt::_10:
      bytesPerLine = 0x10;
      break;

    case Base::Fmt::_2:
      bytesPerLine = 0x04;
      break;

    case Base::Fmt::DEFAULT:
    default:
      return DebuggerParser::error("invalid base, this is a BUG");
  }

  const auto& state    = static_cast<const CartState&>(getState());
  const auto& oldstate = static_cast<const CartState&>(getOldState());

  string out;
  uInt32 curraddr = 0, bytesSoFar = 0;
  for(uInt32 i = 0; i < state.ram.size(); i += bytesPerLine, bytesSoFar += bytesPerLine)
  {
    // We detect different 'pages' of RAM when the addresses jump by
    // more than the number of bytes on the previous line, or when 256
    // bytes have been previously output
    if(state.rport[i] - curraddr > bytesPerLine || bytesSoFar >= 256)
    {
      out += DebuggerParser::red(std::format(
        "{}xx: (rport = {}, wport = {})\n",
        Base::hex2(state.rport[i] >> 8U), Base::hex4(state.rport[i]),
                   Base::hex4(state.wport[i])
      ));
      bytesSoFar = 0;
    }
    curraddr = state.rport[i];
    out += Base::hex2(curraddr & 0x00ffU);
    out += ": ";

    for(uInt32 j = 0; j < bytesPerLine; ++j)
    {
      out += Debugger::invIfChanged(state.ram[i+j], oldstate.ram[i+j]);
      out += ' ';
      if(j == 0x07) out += ' ';
    }
    out += '\n';
  }

  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::disassembleAddr(uInt16 address, bool force)
{
  const Cartridge& cart = myConsole.cartridge();
  const int segCount = cart.segmentCount();
  // ROM/RAM bank or ZP-RAM?
  const int addrBank = (address & 0x1000U)
    ? getBank(address) : I32(myBankInfo.size()) - 1;

  if(segCount > 1)
  {
    bool changed = false;
    // myDisassembly.list must be cleared before calling disassemble(),
    // else the lineOfs in fillDisassemblyList will be too large
    myDisassembly.list.clear();
    myAddrToLineList.clear();

    myDisassembly.fieldwidth = 24;
    for(int seg = 0; seg < segCount; ++seg)
    {
      const int bank = cart.getSegmentBank(seg);
      Disassembly disassembly;
      AddrToLineList addrToLineList;
      BankInfo& info = myBankInfo[bank];

      info.offset = U32(cart.bankOrigin(bank)) | U32(cart.bankSize()) * seg;
      const uInt16 segAddress = bank == addrBank ? address : info.offset;
      // Disassemble segment
      changed |= disassemble(bank, segAddress, disassembly, addrToLineList, force);

       // Add extra empty line between segments
      if(seg < segCount - 1)
      {
        CartDebug::DisassemblyTag tag;
        tag.address = 0;
        tag.disasm = " ";
        disassembly.list.push_back(tag);
        addrToLineList.emplace(0, U32(disassembly.list.size() +
                               myDisassembly.list.size()) - 1);
      }
      // Aggregate segment disassemblies
      myDisassembly.list.insert(myDisassembly.list.end(),
                                std::make_move_iterator(disassembly.list.begin()),
                                std::make_move_iterator(disassembly.list.end()));
      myDisassembly.fieldwidth = std::max(myDisassembly.fieldwidth, disassembly.fieldwidth);
      myAddrToLineList.insert(addrToLineList.begin(), addrToLineList.end());
    }
    return changed;
  }
  else
    return disassemble(addrBank, address, myDisassembly, myAddrToLineList, force);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::disassemblePC(bool force)
{
  return disassembleAddr(myDebugger.cpuDebug().pc(), force);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::disassembleBank(int bank)
{
  // Provide no PC, except that a bank smaller than 4K needs one to stay in the
  // segment it is mapped to
  const BankInfo& info = myBankInfo[bank];
  const uInt16 PC = (myConsole.cartridge().segmentCount() > 1 && !info.addressList.empty())
    ? U16(info.offset + info.addressList.front() % info.size)
    : 0xFFFF;

  return disassemble(bank, PC, myDisassembly, myAddrToLineList, true);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::disassemble(int bank, uInt16 PC, Disassembly& disassembly,
                            AddrToLineList& addrToLineList, bool force)
{
  // Test current disassembly; don't re-disassemble if it hasn't changed
  // Also check if the current PC is in the current list
  const bool bankChanged = myConsole.cartridge().bankChanged();
  const int pcline = addressToLine(PC);
  const bool pcfound = (pcline != -1) && (U32(pcline) < disassembly.list.size()) &&
                       (disassembly.list[pcline].disasm[0] != '.');
  const bool pagedirty = (PC & 0x1000U) ? mySystem.isPageDirty(0x1000, 0x1FFF) :
                                          mySystem.isPageDirty(0x80, 0xFF);
  const bool changed = !mySystem.autodetectMode() &&
                       (force || bankChanged || !pcfound || pagedirty);
  if(changed)
  {
    // Are we disassembling from ROM or ZP RAM?
    BankInfo& info = myBankInfo[bank];
      //(PC & 0x1000) ? myBankInfo[getBank(PC)] :
        //myBankInfo[myBankInfo.size()-1];

    // If the offset has changed, all old addresses must be 'converted'
    // For example, if the list contains any $fxxx and the address space is now
    // $bxxx, it must be changed
    const uInt16 bankSz = myConsole.cartridge().bankSize(bank);
    const auto addrMask = U16(bankSz - 1);
    const uInt16 offset = (PC & 0x1000U)
      ? myConsole.cartridge().bankOrigin(bank, PC)
      : 0;
    if (offset && (info.offset == 0 || mySystem.addressBits() == 16))
      info.offset = offset;
    AddressList& addresses = info.addressList;
    for(auto& i: addresses)
      i = (i & addrMask) + offset; // due to DiStella we have to limit to bank-size addresses

    for(auto& i: info.directiveList)
      rebaseDirective(i, info);

    // Only add addresses when absolutely necessary, to cut down on the
    // work that Distella has to do
    if((bankChanged || !pcfound) && std::ranges::find(addresses, PC) == addresses.cend())
    {
      addresses.push_back(PC);
      if(!DiStella::settings.resolveCode)
        addDirective(Device::AccessType::CODE, PC, PC, bank);
    }
    // Always attempt to resolve code sections unless it's been
    // specifically disabled
    const bool found = fillDisassemblyList(info, disassembly, addrToLineList, PC);
    if(!found && DiStella::settings.resolveCode)
    {
      // Temporarily turn off code resolution
      DiStella::settings.resolveCode = false;
      fillDisassemblyList(info, disassembly, addrToLineList, PC);
      DiStella::settings.resolveCode = true;
    }
  }
  return changed;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::fillDisassemblyList(BankInfo& info, Disassembly& disassembly,
                                    AddrToLineList& addrToLineList, uInt16 search)
{
  disassembly.list.clear();
  addrToLineList.clear();
  // An empty address list means that DiStella can't do a disassembly
  if(info.addressList.empty())
    return false;

  disassembly.fieldwidth = 24 + myLabelLength;
  // line offset must be set before calling DiStella!
  const auto lineOfs = U32(myDisassembly.list.size());
  const DiStella distella(*this, disassembly.list, info, DiStella::settings,
                          myDisLabels, myDisDirectives, myReserved);

  // Parts of the disassembly will be accessed later in different ways
  // We place those parts in separate maps, to speed up access
  bool found = false;

  myAddrToLineIsROM = info.offset & 0x1000U;
  for(uInt32 i = 0; i < disassembly.list.size(); ++i)
  {
    const DisassemblyTag& tag = disassembly.list[i];
    const uInt16 address = tag.address & mySystem.addressMask();

    // Exclude 'Device::ROW|NONE'; they don't have a valid address
    if(tag.type != Device::ROW && tag.type != Device::NONE)
    {
      // Create a mapping from addresses to line numbers
      addrToLineList.emplace(address, i + lineOfs);

      // Did we find the search value?
      if(address == (search & mySystem.addressMask()))
        found = true;
    }
  }
  return found;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::addressToLine(uInt16 address) const
{
  // Switching between ZP RAM address space and Cart/ROM address space
  // means the line isn't present
  if(!myAddrToLineIsROM != !(address & 0x1000U))
    return -1;

  const auto& iter = myAddrToLineList.find(address & mySystem.addressMask());
  return iter != myAddrToLineList.end() ? iter->second : -1;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::disassembleLines(uInt16 start, uInt16 lines) const
{
  start &= mySystem.addressMask();

  const size_t list_size = myDisassembly.list.size();
  size_t begin = list_size, end = 0, length = 0;
  for(end = 0; end < list_size && lines > 0; ++end)
  {
    const CartDebug::DisassemblyTag& tag = myDisassembly.list[end];
    if((tag.address & mySystem.addressMask()) >= start)
    {
      if(begin == list_size) begin = end;
      if(tag.type != Device::ROW)
        length = std::max(length, tag.disasm.length());
      --lines;
    }
  }

  string out;
  for(size_t i = begin; i < end; ++i)
  {
    const CartDebug::DisassemblyTag& tag = myDisassembly.list[i];
    if(tag.type == Device::NONE)
      continue;

    if(tag.address != 0)
      std::format_to(std::back_inserter(out), "{}:  ", Base::hex4(tag.address));
    else
      out.append(7, ' ');

    std::format_to(std::back_inserter(out), "{:<{}}{:<4}   {}\n",
      tag.disasm, length + 2, tag.ccount, tag.bytes);
  }

  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::addDirective(Device::AccessType type,
                             uInt16 start, uInt16 end, int bank)
{
  if(end < start || start == 0 || end == 0)
    return false;

  if(bank < 0)  // Do we want the current bank or ZP RAM?
  {
    // With multiple segments, the PC can be in another one
    const uInt16 pc = myDebugger.cpuDebug().pc();
    bank = (pc & 0x1000U)
      ? getBank((start & 0x1000U) ? start : pc)
      : I32(myBankInfo.size())-1;
  }

  bank = std::min(bank, I32(myBankInfo.size()) - 1);
  BankInfo& info = myBankInfo[bank];
  DirectiveList& list = info.directiveList;

  DirectiveTag tag;
  tag.type = type;
  tag.start = start;
  tag.end = end;
  rebaseDirective(tag, info);

  // If the same directive and range is added, consider it a removal instead
  if(const auto it = std::ranges::find_if(list, [&tag](const auto& d) {
        return d.type == tag.type && d.start == tag.start && d.end == tag.end;
     }); it != list.end())
  {
    list.erase(it);
    return false;
  }

  // Otherwise, scan the list and make space for a 'smart' merge
  DirectiveList::iterator i;
  // Note that there are 4 possibilities:
  //  1: a range is completely inside the new range
  //  2: a range is completely outside the new range
  //  3: a range overlaps at the beginning of the new range
  //  4: a range overlaps at the end of the new range
  for(i = list.begin(); i != list.end(); )
  {
    // Case 1: remove range that is completely inside new range
    if(tag.start <= i->start && tag.end >= i->end)
    {
      i = list.erase(i);
    }
    // Case 2: split the old range
    else if(tag.start >= i->start && tag.end <= i->end)
    {
      // Only split when necessary
      if(tag.type == i->type)
        return true;  // node is fine as-is

      // Create new endpoint
      DirectiveTag tag2;
      tag2.type = i->type;
      tag2.start = tag.end + 1;
      tag2.end = i->end;

      // Modify startpoint
      i->end = tag.start - 1;

      // Insert new endpoint
      ++i;
      list.insert(i, tag2);
      break;  // no need to go further; this is the insertion point
    }
    // Case 3: truncate end of old range
    else if(tag.start >= i->start && tag.start <= i->end)
    {
      i->end = tag.start - 1;
      ++i;
    }
    // Case 4: truncate start of old range
    else if(tag.end >= i->start && tag.end <= i->end)
    {
      i->start = tag.end + 1;
      ++i;
    }
    else
      ++i;
  }

  // We now know that the new range can be inserted without overlap
  // Where possible, consecutive ranges should be merged rather than
  // new nodes created
  for(i = list.begin(); i != list.end(); ++i)
  {
    if(tag.end < i->start)  // node should be inserted *before* this one
    {
      bool createNode = true;

      // Is the new range ending consecutive with the old range beginning?
      // If so, a merge will suffice
      if(i->type == tag.type && tag.end + 1 == i->start)
      {
        i->start = tag.start;
        createNode = false;  // a merge was done, so a new node isn't needed
      }

      // Can we also merge with the previous range (if any)?
      if(i != list.begin())
      {
        auto p = i;
        --p;
        if(p->type == tag.type && p->end + 1 == tag.start)
        {
          if(createNode)  // a merge with right-hand range didn't previously occur
          {
            p->end = tag.end;
            createNode = false;  // a merge was done, so a new node isn't needed
          }
          else  // merge all three ranges
          {
            i->start = p->start;
            i = list.erase(p);
            createNode = false;  // a merge was done, so a new node isn't needed
          }
        }
      }

      // Create the node only when necessary
      if(createNode)
        i = list.insert(i, tag);

      break;
    }
  }
  // Otherwise, add the tag at the end
  if(i == list.end())
    list.push_back(tag);

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::getBank(uInt16 address)
{
  return myConsole.cartridge().getBank(address);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::getPCBank()
{
  return myConsole.cartridge().getBank(myDebugger.cpuDebug().pc());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::romBankCount() const
{
  return myConsole.cartridge().romBankCount();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::addLabel(const string& label, uInt16 address)
{
  // Only user-defined labels can be added or redefined
  switch(addressType(address))
  {
    case AddrType::TIA:
    case AddrType::IO:
      return false;
    default:
      string newLabel = uniqueLabel(label);
      myUserAddresses.emplace(newLabel, address);
      myUserLabels.emplace(address, newLabel);
      myLabelLength = std::max(myLabelLength, U16(newLabel.size()));
      mySystem.setDirtyPage(address);
      return true;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::uniqueLabel(const string& label)
{
  string uniqueLabel = label;
  int count = 0;

  while(myUserAddresses.contains(uniqueLabel))
    uniqueLabel = std::format("{}.{}", label, ++count);

  return uniqueLabel;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::removeLabel(const string& label)
{
  // Only user-defined labels can be removed
  const auto& iter = myUserAddresses.find(label);
  if(iter != myUserAddresses.end())
  {
    // Erase the address assigned to the label
    const auto& iter2 = myUserLabels.find(iter->second);
    if(iter2 != myUserLabels.end())
      myUserLabels.erase(iter2);

    // Erase the label itself
    mySystem.setDirtyPage(iter->second);
    myUserAddresses.erase(iter);

    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool CartDebug::getLabel(std::ostream& buf, uInt16 addr, bool isRead,
                         int places, bool isRam) const
{
  switch(addressType(addr))
  {
    case AddrType::TIA:
    {
      if(isRead)
      {
        const uInt16 a = addr & 0x0FU, offset = addr & 0xFFF0U;
        buf << ourTIAMnemonicR[a];
        if(offset > 0)
          buf << "|$" << Base::HEX2 << offset;
      }
      else
      {
        const uInt16 a = addr & 0x3FU, offset = addr & 0xFFC0U;
        buf << ourTIAMnemonicW[a];
        if(offset > 0)
          buf << "|$" << Base::HEX2 << offset;
      }
      return true;
    }

    case AddrType::IO:
    {
      const uInt16 a = addr & 0xFFU, offset = addr & 0xFD00U;
      if(a <= 0x9F)
      {
        buf << ourIOMnemonic[a - 0x80];
        if(offset > 0)
          buf << "|$" << Base::HEX2 << offset;
      }
      else
        buf << "$" << Base::HEX2 << addr;

      return true;
    }

    case AddrType::STACK:
      buf << "$" << Base::HEX4 << addr;
      return true;

    case AddrType::ZPRAM:
    {
      // RAM can use user-defined labels; otherwise we default to
      // standard mnemonics
      const uInt16 a = addr & 0xFFU, offset = addr & 0xFF00U;
      bool found = false;

      // Search for nearest label
      for(uInt16 i = a; i >= 0x80; --i)
      {
        if(const auto& iter = myUserLabels.find(i); iter != myUserLabels.end())
        {
          buf << iter->second;
          if(a != i)
            buf << "+$" << Base::HEX1 << (a - i);
          found = true;
          break;
        }
      }
      if(!found)
        buf << ourZPMnemonic[a - 0x80];
      if(offset > 0)
        buf << "|$" << Base::HEX2 << offset;

      return true;
    }

    case AddrType::ROM:
    {
      // These addresses can never be in the system labels list
      if(isRam) // cartridge RAM
      {
        // Search for nearest label
        for(uInt16 i = addr; i >= (addr & 0xf000U); --i)
        {
          if(const auto& iter = myUserLabels.find(i); iter != myUserLabels.end())
          {
            buf << iter->second;
            if(addr != i)
              buf << "+$" << Base::HEX1 << (addr - i);
            return true;
          }
        }
      }
      else
      {
        if(const auto& iter = myUserLabels.find(addr); iter != myUserLabels.end())
        {
          buf << iter->second;
          return true;
        }
      }
      break;
    }

    default:
      break;  // Not supposed to get here
  }

  switch(places)
  {
    case 2:
      buf << "$" << Base::HEX2 << addr;
      return true;
    case 4:
      buf << "$" << Base::HEX4 << addr;
      return true;
    case 8:
      buf << "$" << Base::HEX8 << addr;
      return true;
    default:
      break;
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::getLabel(uInt16 addr, bool isRead, int places, bool isRam) const
{
  std::ostringstream buf;
  getLabel(buf, addr, isRead, places, isRam);
  return buf.str();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int CartDebug::getAddress(string_view label) const
{
  if(const auto it1 = mySystemAddresses.find(label); it1 != mySystemAddresses.end())
    return it1->second;
  else if(const auto it2 = myUserAddresses.find(label); it2 != myUserAddresses.end())
    return it2->second;
  else
    return -1;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::loadListFile()
{
  // The default naming/location for list files is the ROM dir based on the
  // actual ROM filename

  const FSNode lst = myOSystem.romFile().getSiblingNode(".lst");
  if(!lst.isReadable())
    return DebuggerParser::warning("list file \'" + lst.getShortPath() + "\' not found");

  std::stringstream in;
  try
  {
    if(lst.read(in) == 0)
      return DebuggerParser::warning("list file '" + lst.getShortPath() + "' not found");
  }
  catch(...)
  {
    return DebuggerParser::error("list file '" + lst.getShortPath() + "' not readable");
  }

  string line;
  while(getline(in, line))
  {
    if(line.empty() || line[0] == '-')
      continue;

    // Swallow first value, then get actual numerical value for address
    // We need to read the address as a string, since it may contain 'U'
    string addr_s;
    std::istringstream buf(line);
    int addr = -1;
    buf >> addr >> addr_s;
    if(addr_s.empty())
      continue;

    addr = BSPF::stoi<16>(addr_s[0] == 'U' ? addr_s.substr(1) : addr_s);

    // For now, completely ignore ROM addresses
    if(!(U32(addr) & 0x1000U))
    {
      // Search for pattern 'xx yy  CONSTANT ='
      buf.seekg(20);  // skip potential '????'
      int xx = -1, yy = -1;
      char eq = '\0';
      buf >> hex >> xx >> hex >> yy >> line >> eq;
      if(xx >= 0 && yy >= 0 && eq == '=')
        //myUserCLabels.emplace(xx*256+yy, line);
        addLabel(line, xx * 256 + yy);
    }
  }
  myDebugger.rom().invalidate();

  return "list file '" + lst.getShortPath() + "' loaded OK";
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::loadSymbolFile()
{
  // The default naming/location for symbol files is the ROM dir based on the
  // actual ROM filename

  const FSNode sym = myOSystem.romFile().getSiblingNode(".sym");
  if(!sym.isReadable())
    return DebuggerParser::warning("symbol file \'" + sym.getShortPath() + "\' not found");

  myUserAddresses.clear();
  myUserLabels.clear();

  std::stringstream in;
  try
  {
    if(sym.read(in) == 0)
      return DebuggerParser::warning("symbol file '" + sym.getShortPath() + "' not found");
  }
  catch(...)
  {
    return DebuggerParser::error("symbol file '" + sym.getShortPath() + "' not readable");
  }

  string label;
  while(getline(in, label))
  {
    int value = -1;
    std::istringstream buf(label);
    buf >> label >> hex >> value;

    if(!label.empty() && label[0] != '-' && value >= 0)
    {
      // Make sure the value doesn't represent a constant
      // For now, we simply ignore constants completely
      //const auto& iter = myUserCLabels.find(value);
      //if(iter == myUserCLabels.end() || !BSPF::equalsIgnoreCase(label, iter->second))
      const auto& iter = myUserLabels.find(value);
      if (iter == myUserLabels.end() || !BSPF::equalsIgnoreCase(label, iter->second))
      {
        // Check for period, and strip leading number
        string::size_type pos = label.find_first_of('.', 0);
        if(pos != string::npos)
          addLabel(label.substr(pos), value);
        else
        {
          pos = label.find_last_of('$');
          if (pos == string::npos || pos != label.length() - 1)
            addLabel(label, value);
        }
      }
    }
  }
  myDebugger.rom().invalidate();

  return "symbol file '" + sym.getShortPath() + "' loaded OK";
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::loadConfigFile()
{
  // The default naming/location for config files is the CFG dir and based
  // on the actual ROM filename

  const FSNode romNode = myOSystem.romFile().getSiblingNode(".cfg");
  FSNode cfg = myOSystem.cfgDir();  cfg /= romNode.getName();
  if(!cfg.isReadable())
    return DebuggerParser::error("config file \'" + cfg.getShortPath() + "\' not found");

  std::stringstream in;
  try
  {
    cfg.read(in);
  }
  catch(...)
  {
    return DebuggerParser::error("Unable to load directives from " + cfg.getPath());
  }

  // Erase all previous directives
  for(auto& bi: myBankInfo)
    bi.directiveList.clear();

  int currentbank = 0;
  bool detected = false;
  while(in.good())
  {
    // Skip leading space
    int c = in.peek();
    while(c == ' ' || c == '\t')
    {
      in.get();
      c = in.peek();
    }

    string line;
    c = in.peek();
    if(c == '/')  // Comment, swallow line and continue
    {
      getline(in, line);
      if(line.starts_with(DETECTED_TYPES))
        detected = true;
      continue;
    }
    else if(c == '[')
    {
      in.get();
      getline(in, line, ']');
      std::istringstream buf(line);
      buf >> currentbank;
      detected = false;
    }
    else  // Should be commands from this point on
    {
      getline(in, line);
      std::stringstream buf;
      buf << line;

      // Only load the user's directives, and ignore banks which the cart
      // doesn't have (RAM comes after the ROM)
      if(detected || currentbank < 0 || std::cmp_greater_equal(currentbank, myBankInfo.size()))
        continue;

      string directive;
      uInt16 start = 0, end = 0;
      buf >> directive;
      if(BSPF::startsWithIgnoreCase(directive, "ORG"))
      {
        // TODO - figure out what to do with this
        buf >> hex >> start;
      }
      else if(BSPF::startsWithIgnoreCase(directive, "CODE"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::CODE, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "GFX"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::GFX, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "PGFX"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::PGFX, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "COL"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::COL, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "PCOL"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::PCOL, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "BCOL"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::BCOL, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "AUD"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::AUD, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "DATA"))
      {
        buf >> hex >> start >> hex >> end;
        addDirective(Device::DATA, start, end, currentbank);
      }
      else if(BSPF::startsWithIgnoreCase(directive, "ROW"))
      {
        buf >> hex >> start;
        buf >> hex >> end;
        addDirective(Device::ROW, start, end, currentbank);
      }
    }
  }
  myDebugger.rom().invalidate();

  string retVal;
  if(myConsole.cartridge().romBankCount() > 1)
    retVal = DebuggerParser::warning("config file for multi-bank ROM not fully supported\n");
  retVal += std::format("config file '{}' loaded OK", cfg.getShortPath());
  return retVal;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::saveConfigFile()
{
  // The default naming/location for config files is the CFG dir and based
  // on the actual ROM filename

  string_view name = myConsole.properties().get(PropType::Cart_Name);
  string_view md5  = myConsole.properties().get(PropType::Cart_MD5);

  // Build config file content directly into a string
  string out;
  out.reserve(512);
  std::format_to(std::back_inserter(out), "// Stella.pro: \"{}\"\n// MD5: {}\n\n", name, md5);

  // Store all bank information
  for(int b = 0; std::cmp_less(b, myBankInfo.size()); ++b)
  {
    const bool isROM = b < romBankCount();
    const DirectiveList& directives = myBankInfo[b].directiveList;
    if(!isROM && directives.empty())
      continue;

    std::format_to(std::back_inserter(out), "[{}]\n", b);
    for(const auto& i: directives)
      if(i.type != Device::NONE && i.start <= i.end)
        std::format_to(std::back_inserter(out), "{} {} {}\n",
                       AccessTypeAsString(i.type),
                       Base::hex4(i.start), Base::hex4(i.end));

    // The detected types are only for information (or other programs); as
    // directives, they would stop the disassembler from finding more code
    if(isROM)
      std::format_to(std::back_inserter(out), "{}\n{}", DETECTED_TYPES,
                     getBankDirectives(b, true));
  }

  try
  {
    const FSNode romNode = myOSystem.romFile().getSiblingNode(".cfg");
    FSNode cfg = myOSystem.cfgDir();  cfg /= romNode.getName();

    if(!cfg.getParent().isWritable())
      return DebuggerParser::error("config file \'" + cfg.getShortPath() + "\' not writable");
    if(cfg.write(out) == 0)
      return DebuggerParser::error("Unable to save directives to " + cfg.getShortPath());

    string retVal;
    if(myConsole.cartridge().romBankCount() > 1)
      retVal += DebuggerParser::warning("config file for multi-bank ROM not fully supported\n");
    retVal += "config file '";
    retVal += cfg.getShortPath();
    retVal += "' saved OK";
    return retVal;
  }
  catch(const std::runtime_error& e)
  {
    return DebuggerParser::error("Unable to save directives: " + string{e.what()});
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::saveDisassembly(string path)
{
  return CartDisassemblyWriter(*this).save(std::move(path));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::saveRom(string path)
{
  if(path.empty())
    path = std::format("{}{}.a26", myOSystem.userDir().getPath(),
                       myConsole.properties().get(PropType::Cart_Name));
  else
    // Append default extension when missing
    if(path.find_last_of('.') == string::npos)
      path += ".a26";

  const FSNode node(path);

  if(myConsole.cartridge().saveROM(node))
    return "saved ROM as " + node.getShortPath();
  else
    return DebuggerParser::error("failed to save ROM");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::saveAccessFile(string path)
{
  string out;
  out.reserve(512);
  out += myConsole.tia().getAccessCounters();
  out += myConsole.riot().getAccessCounters();
  out += myConsole.cartridge().getAccessCounters();

  try
  {
    if(path.empty())
      path = std::format("{}{}.csv", myOSystem.userDir().getPath(),
                         myConsole.properties().get(PropType::Cart_Name));
    else if(path.find_last_of('.') == string::npos)
      path += ".csv";

    const FSNode node(path);
    node.write(out);
    return "saved access counters as " + node.getShortPath();
  }
  catch(...)
  {
    return DebuggerParser::error("failed to save access counters file");
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::listConfig(int bank)
{
  const bool singleBank  = (bank >= 0 && bank < romBankCount());
  const uInt32 startbank = singleBank ? U32(bank) : 0;
  const uInt32 endbank   = singleBank ? startbank + 1 : U32(myBankInfo.size());

  string out;
  out.reserve(512);
  out += "(items marked '*' are user-defined)\n";

  for(uInt32 b = startbank; b < endbank; ++b)
  {
    const BankInfo& info = myBankInfo[b];
    // RAM is only listed when there is something to show
    const bool isROM = std::cmp_less(b, romBankCount());
    if(!isROM && info.directiveList.empty())
      continue;

    std::format_to(std::back_inserter(out), "Bank [{}]\n", b);
    for(const auto& i: info.directiveList)
    {
      if(i.type != Device::NONE)
        std::format_to(std::back_inserter(out), "(*) {} {} {}\n",
                       AccessTypeAsString(i.type),
                       Base::hex4(i.start), Base::hex4(i.end));
    }
    if(isROM)
      out += getBankDirectives(I32(b), false);
  }

  if(myConsole.cartridge().romBankCount() > 1)
  {
    out += DebuggerParser::warning("config file for multi-bank ROM not fully supported");
    out += '\n';
  }

  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::clearConfig(int bank)
{
  uInt32 startbank = 0, endbank = U32(myBankInfo.size());
  if(bank >= 0 && bank < romBankCount())
  {
    startbank = bank;
    endbank = startbank + 1;
  }

  auto count = 0UZ;
  for(uInt32 b = startbank; b < endbank; ++b)
  {
    count += myBankInfo[b].directiveList.size();
    myBankInfo[b].directiveList.clear();
  }

  if(count > 0)
    return std::format("removed {} directives from {} banks",
      count, endbank - startbank);
  return "no directives present";
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartDebug::getCompletions(string_view in, StringList& completions,
                               int fuzziness) const
{
  using CompareFunction = std::function<bool(string_view, string_view)>;
  static const std::vector<CompareFunction> mnemonicCompare = {
    BSPF::startsWith, BSPF::startsWithIgnoreCase, BSPF::matchesIgnoreCase
  };
  static const std::vector<CompareFunction> labelCompare = {
    BSPF::startsWith, BSPF::startsWithIgnoreCase, BSPF::matchesCamelCase
  };
  fuzziness = BSPF::clamp(fuzziness, 0, I32(std::min(mnemonicCompare.size(),
    labelCompare.size())) - 1);

  // First scan system equates
  for(uInt16 addr = 0x00; addr <= 0x0F; ++addr)
    if(mnemonicCompare[fuzziness](ourTIAMnemonicR[addr], in))
      completions.emplace_back(ourTIAMnemonicR[addr]);
  for(uInt16 addr = 0x00; addr <= 0x3F; ++addr)
    if(mnemonicCompare[fuzziness](ourTIAMnemonicW[addr], in))
      completions.emplace_back(ourTIAMnemonicW[addr]);
  for(uInt16 addr = 0; addr <= 0x29F-0x280; ++addr)
    if(mnemonicCompare[fuzziness](ourIOMnemonic[addr], in))
      completions.emplace_back(ourIOMnemonic[addr]);
  for(uInt16 addr = 0; addr <= 0x7F; ++addr)
    if(mnemonicCompare[fuzziness](ourZPMnemonic[addr], in))
      completions.emplace_back(ourZPMnemonic[addr]);

  // Now scan user-defined labels
  for(const auto& iter: myUserAddresses)
  {
    const string_view l = iter.first;
    if(labelCompare[fuzziness](l, in))
      completions.emplace_back(l);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CartDebug::AddrType CartDebug::addressType(uInt16 addr)
{
  // Determine the type of address to access the correct list
  // These addresses were based on (and checked against) Kroko's 2600 memory
  // map, found at http://www.qotile.net/minidig/docs/2600_mem_map.txt
  if(addr % 0x2000 < 0x1000)
  {
    if((addr & 0x00ffU) < 0x80)
      return AddrType::TIA;
    else
    {
      switch(addr & 0x0f00U)
      {
        case 0x100:
          return AddrType::STACK;
        case 0x000:  case 0x400:  case 0x500:
        case 0x800:  case 0x900:  case 0xc00:  case 0xd00:
          return AddrType::ZPRAM;
        case 0x200:  case 0x300:  case 0x600:  case 0x700:
        case 0xa00:  case 0xb00:  case 0xe00:  case 0xf00:
          return AddrType::IO;
        default:
          break;
      }
    }
  }
  return AddrType::ROM;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessType CartDebug::getBankAccessFlags(int bank, uInt16 offset) const
{
  const Cartridge& cart = myConsole.cartridge();

  // All windows of a 16-bit cart belong to the same bank; use the current one
  if(mySystem.addressBits() == 16)
    return mySystem.getAccessFlags(U16(myBankInfo[bank].offset + offset));

  // Ask the system when the bank is mapped, since that always works
  const uInt16 segments = cart.segmentCount();
  for(uInt16 s = 0; s < segments; ++s)
    if(cart.getSegmentBank(s) == bank)
      return mySystem.getAccessFlags(U16(0xF000 + s * (4_KB / segments) + offset));

  return cart.getBankAccessFlags(bank, offset);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CartDebug::rebaseDirective(DirectiveTag& tag, const BankInfo& info) const
{
  // Only the position within the bank counts, since the bank may be mapped to
  // another segment or mirror than when the directive was added
  if(!(info.offset & 0x1000U) || !(tag.start & 0x1000U) || mySystem.addressBits() == 16)
    return;

  const uInt32 length = tag.end - tag.start, start = tag.start % info.size;
  if(start + length < info.size)
  {
    tag.start = U16(info.offset + start);
    tag.end = U16(tag.start + length);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::getBankDirectives(int bank, bool withUser) const
{
  const BankInfo& info = myBankInfo[bank];

  string out;
  out.reserve(512);

  const auto addLine = [&out](Device::AccessType type, uInt32 start, uInt32 end) {
    if(const string_view name = AccessTypeAsString(type); !name.empty())
      std::format_to(std::back_inserter(out), "{} {} {}\n",
                     name, Base::hex4(start), Base::hex4(end));
  };

  const uInt32 origin = info.offset ? info.offset
                                    : myConsole.cartridge().bankOrigin(U16(bank));
  vector<Device::AccessType> types(info.size);
  for(uInt32 i = 0; i < types.size(); ++i)
    types[i] = accessTypeAbsolute(getBankAccessFlags(bank, U16(i)));

  // User directives take priority, as in the disassembler
  if(withUser)
    for(DirectiveTag tag: info.directiveList)
    {
      rebaseDirective(tag, info);
      for(uInt32 addr = tag.start; addr <= tag.end; ++addr)
        if(addr >= origin && addr - origin < types.size())
          types[addr - origin] = tag.type;
    }

  // Start with the offset for this bank
  std::format_to(std::back_inserter(out), "ORG {}\n", Base::hex4(origin));

  // Now consider each byte
  uInt32 prev = 0;
  for(uInt32 i = 1; i <= types.size(); ++i)
    if(i == types.size() || types[i] != types[prev])
    {
      addLine(types[prev], origin + prev, origin + i - 1);
      prev = i;
    }

  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::accessTypeAsString(uInt16 addr) const
{
  if(!(addr & 0x1000U))
    return DebuggerParser::error("type only defined for cart address space");

  // The "value type" flags: what a directive/access can be, excluding the
  // REFERENCED/VALID_ENTRY bookkeeping bits and the code/graphics bits.
  constexpr Device::AccessType valueTypeMask =
    Device::ROW | Device::DATA | Device::AUD | Device::BCOL | Device::PCOL | Device::COL;

  // The tables start at the beginning of the bank
  const size_t offset = addr % myBankInfo[myConsole.cartridge().getBank(addr)].size;
  const Device::AccessType directive = myDisDirectives[offset] & valueTypeMask,
                            debugger  = myDebugger.getAccessFlags(addr) & valueTypeMask,
                            label     = myDisLabels[offset];

  string out;
  out.reserve(128);
  out += "\ndirective: ";
  out += Base::toString(Bitmask::to_underlying(directive), Base::Fmt::_2_8);
  out += ' ';
  out += AccessFlagsAsString(directive);
  out += "\nemulation: ";
  out += Base::toString(Bitmask::to_underlying(debugger), Base::Fmt::_2_8);
  out += ' ';
  out += AccessFlagsAsString(debugger);
  out += "\ntentative: ";
  out += Base::toString(Bitmask::to_underlying(label), Base::Fmt::_2_8);
  out += ' ';
  out += AccessFlagsAsString(label);
  out += '\n';
  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessType CartDebug::accessTypeAbsolute(Device::AccessType flags)
{
  const Bitmask::Enum bits{flags};

  if(bits.any_of(Device::CODE | Device::TCODE)) return Device::CODE; // TODO: TCODE separate?
  else if(bits.any_of(Device::GFX))             return Device::GFX;
  else if(bits.any_of(Device::PGFX))            return Device::PGFX;
  else if(bits.any_of(Device::COL))             return Device::COL;
  else if(bits.any_of(Device::PCOL))            return Device::PCOL;
  else if(bits.any_of(Device::BCOL))            return Device::BCOL;
  else if(bits.any_of(Device::AUD))             return Device::AUD;
  else if(bits.any_of(Device::DATA))            return Device::DATA;
  else if(bits.any_of(Device::ROW))             return Device::ROW;
  else                                          return Device::NONE;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string_view CartDebug::AccessTypeAsString(Device::AccessType type)
{
  switch(type)
  {
    case Device::CODE:  return "CODE";
    case Device::TCODE: return "TCODE";
    case Device::GFX:   return "GFX";
    case Device::PGFX:  return "PGFX";
    case Device::COL:   return "COL";
    case Device::PCOL:  return "PCOL";
    case Device::BCOL:  return "BCOL";
    case Device::AUD:   return "AUD";
    case Device::DATA:  return "DATA";
    case Device::ROW:   return "ROW";
    default:            return "";
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CartDebug::AccessFlagsAsString(Device::AccessType flags)
{
  const Bitmask::Enum bits{flags};
  if(bits.empty())
    return "no flags set";

  string out;
  out.reserve(64);

  if(bits.any_of(Device::CODE))        out += "CODE ";
  if(bits.any_of(Device::TCODE))       out += "TCODE ";
  if(bits.any_of(Device::GFX))         out += "GFX ";
  if(bits.any_of(Device::PGFX))        out += "PGFX ";
  if(bits.any_of(Device::COL))         out += "COL ";
  if(bits.any_of(Device::PCOL))        out += "PCOL ";
  if(bits.any_of(Device::BCOL))        out += "BCOL ";
  if(bits.any_of(Device::AUD))         out += "AUD ";
  if(bits.any_of(Device::DATA))        out += "DATA ";
  if(bits.any_of(Device::ROW))         out += "ROW ";
  if(bits.any_of(Device::REFERENCED))  out += "*REFERENCED ";
  if(bits.any_of(Device::VALID_ENTRY)) out += "*VALID_ENTRY ";

  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const std::array<string_view, 16> CartDebug::ourTIAMnemonicR = {
  "CXM0P", "CXM1P", "CXP0FB", "CXP1FB", "CXM0FB", "CXM1FB", "CXBLPF", "CXPPMM",
  "INPT0", "INPT1", "INPT2", "INPT3", "INPT4", "INPT5", "$0e", "$0f"
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const std::array<string_view, 64> CartDebug::ourTIAMnemonicW = {
  "VSYNC", "VBLANK", "WSYNC", "RSYNC", "NUSIZ0", "NUSIZ1", "COLUP0", "COLUP1",
  "COLUPF", "COLUBK", "CTRLPF", "REFP0", "REFP1", "PF0", "PF1", "PF2",
  "RESP0", "RESP1", "RESM0", "RESM1", "RESBL", "AUDC0", "AUDC1", "AUDF0",
  "AUDF1", "AUDV0", "AUDV1", "GRP0", "GRP1", "ENAM0", "ENAM1", "ENABL",
  "HMP0", "HMP1", "HMM0", "HMM1", "HMBL", "VDELP0", "VDELP1", "VDELBL",
  "RESMP0", "RESMP1", "HMOVE", "HMCLR", "CXCLR", "$2d", "$2e", "$2f",
  "$30", "$31", "$32", "$33", "$34", "$35", "$36", "$37",
  "$38", "$39", "$3a", "$3b", "$3c", "$3d", "$3e", "$3f"
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const std::array<string_view, 32> CartDebug::ourIOMnemonic = {
  "SWCHA", "SWACNT", "SWCHB", "SWBCNT", "INTIM", "TIMINT",
  "$286", "$287", "$288", "$289", "$28a", "$28b", "$28c",
  "$28d", "$28e", "$28f", "$290", "$291", "$292", "$293",
  "TIM1T", "TIM8T", "TIM64T", "T1024T",
  "$298", "$299", "$29a", "$29b",
  "TIM1I", "TIM8I", "TIM64I", "T1024I"
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const std::array<string_view, 128> CartDebug::ourZPMnemonic = {
  "ram_80", "ram_81", "ram_82", "ram_83", "ram_84", "ram_85", "ram_86", "ram_87",
  "ram_88", "ram_89", "ram_8A", "ram_8B", "ram_8C", "ram_8D", "ram_8E", "ram_8F",
  "ram_90", "ram_91", "ram_92", "ram_93", "ram_94", "ram_95", "ram_96", "ram_97",
  "ram_98", "ram_99", "ram_9A", "ram_9B", "ram_9C", "ram_9D", "ram_9E", "ram_9F",
  "ram_A0", "ram_A1", "ram_A2", "ram_A3", "ram_A4", "ram_A5", "ram_A6", "ram_A7",
  "ram_A8", "ram_A9", "ram_AA", "ram_AB", "ram_AC", "ram_AD", "ram_AE", "ram_AF",
  "ram_B0", "ram_B1", "ram_B2", "ram_B3", "ram_B4", "ram_B5", "ram_B6", "ram_B7",
  "ram_B8", "ram_B9", "ram_BA", "ram_BB", "ram_BC", "ram_BD", "ram_BE", "ram_BF",
  "ram_C0", "ram_C1", "ram_C2", "ram_C3", "ram_C4", "ram_C5", "ram_C6", "ram_C7",
  "ram_C8", "ram_C9", "ram_CA", "ram_CB", "ram_CC", "ram_CD", "ram_CE", "ram_CF",
  "ram_D0", "ram_D1", "ram_D2", "ram_D3", "ram_D4", "ram_D5", "ram_D6", "ram_D7",
  "ram_D8", "ram_D9", "ram_DA", "ram_DB", "ram_DC", "ram_DD", "ram_DE", "ram_DF",
  "ram_E0", "ram_E1", "ram_E2", "ram_E3", "ram_E4", "ram_E5", "ram_E6", "ram_E7",
  "ram_E8", "ram_E9", "ram_EA", "ram_EB", "ram_EC", "ram_ED", "ram_EE", "ram_EF",
  "ram_F0", "ram_F1", "ram_F2", "ram_F3", "ram_F4", "ram_F5", "ram_F6", "ram_F7",
  "ram_F8", "ram_F9", "ram_FA", "ram_FB", "ram_FC", "ram_FD", "ram_FE", "ram_FF"
};
