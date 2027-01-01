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

//============================================================================
// This class provides Thumb emulation code ("Thumbulator")
//    by David Welch (dwelch@dwelch.com)
// Modified by Fred Quimby
// Code is public domain and used with the author's consent
//============================================================================

// NOLINTBEGIN(bugprone-signed-bitwise)

#include "bspf.hxx"
#include "Base.hxx"
#include "ThumbBusDelegate.hxx"
#include "Thumbulator.hxx"

using Common::Base;

namespace {
  // Cycles for a data access to a peripheral register, including the bus wait
  // states (measured on LPC2103 hardware with VPBDIV = 1)
  constexpr uInt32 PERIPHERAL_CYCLES = 6;

  // 6507 cycles needed by the driver to start and end an ARM call
  constexpr double DRIVER_CYCLES = 3.1;

  // While the ARM code runs, the 6507 executes NOPs, followed by a JMP
  // (from the CDF driver source; exact for all CDF and DPC+ calls measured)
  uInt32 stallCycles(double armCycles)
  {
    return 2 * (U32((armCycles + DRIVER_CYCLES) / 2) + 1) + 3;
  }

  constexpr uInt32 CONV_DATA(uInt32 d) {
    if constexpr(std::endian::native == std::endian::big)
      return (((d & 0xFFFF)>>8) | ((d & 0xFFFF)<<8)) & 0xFFFF;
    else
      return d & 0xFFFF;
  }
  constexpr uInt32 CONV_RAMROM(uInt32 d) {
    if constexpr(std::endian::native == std::endian::big)
      return ((d>>8) | (d<<8)) & 0xFFFF;
    else
      return d;
  }

}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::Thumbulator(const uInt16* rom_ptr, uInt16* ram_ptr, uInt32 rom_size,
                         uInt32 c_base, uInt32 c_start, uInt32 c_stack,
                         bool traponfatal, double cyclefactor,
                         Thumbulator::ConfigureFor configurefor,
                         ThumbBusDelegate* bus)
  : _rom{rom_ptr},
    _romSize{rom_size},
    _cBase{c_base},
    _cStart{c_start},
    _cStack{c_stack},
    _decodedRom(_romSize / 2),
    // +1: a slot for decodeInstructionWord()'s uncached (RAM-resident code) path,
    // whose pc falls outside [0, _romSize); see execute()
    _decodedParam(_romSize / 2 + 1),
    _ram{ram_ptr},
    _configuration{configurefor},
    _bus{bus}
{
  for(uInt32 i = 0; i < _romSize / 2; ++i)
    _decodedRom[i] = decodeInstructionWord(CONV_RAMROM(_rom[i]), i * 2);

  _romStart = _configuration == ConfigureFor::DPCplus ? 0xc00 : 0x750; // was 0x800
  _romSpan = std::max(_romSize, _romStart) - _romStart;

  switch(_romSize) // CDFJ+ allows more than 8 KB RAM depending on ROM sizes
  {
    case 64_KB:
    case 128_KB:
      _ramSize = U32(16_KB);
      break;

    case 256_KB:
    case 512_KB:
      _ramSize = U32(32_KB);
      break;

    default: // assuming 32 KB
      _ramSize = U32(8_KB);
      break;
  }

  setConsoleTiming(ConsoleTiming::ntsc);
  trapFatalErrors(traponfatal);
  cycleFactor(cyclefactor);
  reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool COUNT>
bool Thumbulator::runLoop()
{
  do
  {
    if(execute<COUNT>())
      return true;
    if(_stats.instructions > 500000) // way more than would otherwise be possible
      throw std::runtime_error("instructions > 500000");
  }
  while(_countCycles == COUNT);

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Thumbulator::doRun(uInt32& cycles, bool irqDrivenAudio)
{
  reset();
  if(_callMamMode != MamModeType::AUTO && !_lockMamcr)
    _mamcr = _callMamMode;

  while(!(_countCycles ? runLoop<true>() : runLoop<false>()));

  if constexpr(CYCLE_COUNT)
  {
    _totalCycles *= _armCyclesFactor;

    // The driver's 20 kHz audio interrupt takes ~16% of the time, mostly waiting
    // for the 6507 bus (measured on LPC2103 hardware, matches the driver source)
    if(irqDrivenAudio)
      _totalCycles *= 1.187;
  }
  cycles = _countCycles ? stallCycles(_totalCycles / _timingFactor) : 0;

  if constexpr(DISASSEMBLY || ACCESS_LOG)
  {
    dumpCounters();
    cout << _statusMsg.view() << '\n';
    return _statusMsg.str();
  }
  return "";
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::setConsoleTiming(ConsoleTiming timing)
{
  // this sets how many ticks of the Harmony/Melody clock
  // will occur per tick of the 6507 clock
  constexpr double NTSC   = 1.19318166666667;  // NTSC  6507 clock rate
  constexpr double PAL    = 1.182298;          // PAL   6507 clock rate
  constexpr double SECAM  = 1.187500;          // SECAM 6507 clock rate

  _consoleTiming = timing;
  switch(timing)
  {
    case ConsoleTiming::ntsc:   _timingFactor = _chipMHz / NTSC;   break;
    case ConsoleTiming::pal:    _timingFactor = _chipMHz / PAL;    break;
    case ConsoleTiming::secam:  _timingFactor = _chipMHz / SECAM;  break;
    default:  break;  // satisfy compiler
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::Timer::elapse(uInt32 ticks)
{
  if(isCounting())
  {
    counter += ticks;
    total = start = 0;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::Timer::read(uInt32 cycle, double factor) const
{
  const uInt32 cycles = total + (isCounting() ? cycle - start : 0);

  return U32(counter + cycles * factor);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::Timer::write(uInt32 value, uInt32 cycle)
{
  counter = value;
  start = cycle;
  total = 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::Timer::writeControl(uInt32 value, uInt32 cycle, uInt32 startDelay)
{
  const bool wasCounting = isCounting();

  control = value;
  if(isCounting() && !wasCounting)
    start = cycle + startDelay;
  else if(!isCounting() && wasCounting)
    total += cycle - start;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::updateTimers(uInt32 cycles)
{
  const uInt32 ticks = U32(cycles * _timingFactor);

  _timer0.elapse(ticks);
  _timer1.elapse(ticks);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Thumbulator::run(uInt32& cycles, bool irqDrivenAudio)
{
  updateTimers(cycles);
  return doRun(cycles, irqDrivenAudio);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::fatalError(string_view opcode, uInt32 v1, string_view msg)
{
  _statusMsg << "Thumb ARM emulation fatal error:\n"
             << opcode << "(" << Base::HEX8 << v1 << "), " << msg << '\n';
  dumpRegs();
  if(_trapOnFatal)
    throw std::runtime_error(_statusMsg.str());
  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::fatalError(string_view opcode, uInt32 v1, uInt32 v2,
                               string_view msg)
{
  _statusMsg << "Thumb ARM emulation fatal error:\n"
             << opcode << "(" << Base::HEX8 << v1 << "," << v2 << "), " << msg
             << '\n';
  dumpRegs();
  if(_trapOnFatal)
    throw std::runtime_error(_statusMsg.str());
  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::dumpCounters() const
{
  cout << "\n\ninstructions " << _stats.instructions << '\n';
  if constexpr(STATISTICS)
    cout << "reads        " << _stats.reads << '\n'
         << "writes       " << _stats.writes << '\n'
         << "memcycles    " << (_stats.instructions + _stats.reads + _stats.writes) << '\n';
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doDissRegs(uInt32 regs, string_view special)
{
  if constexpr(DISASSEMBLY)
  {
    string_view sep;

    _statusMsg << '{';
    for(; regs; regs &= regs - 1, sep = ",")
      _statusMsg << std::format("{}r{}", sep, std::countr_zero(regs));
    if(!special.empty())
      _statusMsg << sep << special;
    _statusMsg << "}\n";
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::dumpRegs()
{
  for(int cnt = 0; cnt <= 12; ++cnt)
  {
    _statusMsg << "R" << std::dec << std::setfill(' ') << std::setw(2) << std::left << cnt
      << "= " << Base::HEX8 << _regNorm[cnt];
    if((cnt + 1) % 4 == 0)
      _statusMsg << '\n';
    else
      _statusMsg << "  ";
  }
  _statusMsg << "\nSP = " << Base::HEX8 << _regNorm[13] << "  "
             << "LR = " << Base::HEX8 << _regNorm[14] << "  "
             << "PC = " << Base::HEX8 << _regNorm[15] << '\n';
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::fetch16(uInt32 addr)
{
  // Valid ROM addresses are handled in execute()
  if(isInvalidRAM(addr))
    return fatalError("fetch16", addr, "abort");

  const uInt32 idx = (addr - RAM_BASE) >> 1;
  const uInt32 data = CONV_RAMROM(_ram[idx]);

  doDbug("fetch16({:08x})={:04x}\n", idx, data);
  return data;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::write16Checked(uInt32 addr, uInt32 data)
{
  if(addr & 1)
    fatalError("write16", addr, "abort - misaligned");

  thumbStat(_stats.writes);
  doDbug("write16({:08x},{:08x})\n", addr, data);

  if((addr & REGION_MASK) == RAM_BASE)
  {
    if(isInvalidRAM(addr))
      fatalError("write16", addr, "abort - out of range");
    else if(isProtectedRAM(addr))
      fatalError("write16", addr, "to driver area");
    else
      _ram[(addr - RAM_BASE) >> 1] = CONV_DATA(data);
  }
  else if(addr == MAMCR)
  {
    doDbug("write16(MAMCR,{:08x}) *\n", data);
    if(!_lockMamcr)
      _mamcr = static_cast<MamModeType>(data & 0x3);
  }
  else
    fatalError("write16", addr, data, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::write32Checked(uInt32 addr, uInt32 data)
{
  if(addr & 3)
    fatalError("write32", addr, "abort - misaligned");

  doDbug("write32({:08x},{:08x})\n", addr, data);

  switch(addr & REGION_MASK)
  {
    case HALT_BASE:
      dumpCounters();
      throw std::runtime_error("HALT");

    case PERI_BASE:
      writePeripheral(addr, data);
      return;

    case DEBUG_BASE:
      switch(addr & 0xFF)
      {
        case 0x00:
          _statusMsg << "[" << Base::HEX8 << readRegister(14) << "]["
                     << addr << "] " << data << '\n';
          return;

        case 0x10:
        case 0x20:
          _statusMsg << Base::HEX8 << data << '\n';
          return;

        default:
          break;
      }
      return;

    case RAM_BASE:
      write16Checked(addr+0, (data >>  0) & 0xFFFF);
      write16Checked(addr+2, (data >> 16) & 0xFFFF);
      return;

    default:
      break;
  }
  fatalError("write32", addr, data, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool Thumbulator::isInvalidROM(uInt32 addr) const
{
  // Also true for addresses below _romStart, due to the wraparound
  return addr - _romStart >= _romSpan;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool Thumbulator::isInvalidRAM(uInt32 addr) const
{
  // Also true for addresses below RAM_BASE, due to the wraparound
  return addr - RAM_BASE >= _ramSize;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE bool Thumbulator::isProtectedRAM(uInt32 addr)
{
  // Protected is within the driver RAM.
  // For CDF variations parts of the driver RAM are reused to hold the
  // datastream information, so are not write protected.
  // Additionally for CDFJ+ the Fast Fetcher offset is not write protected.

  if(addr < RAM_BASE) return false;
  addr -= RAM_BASE;

  switch(_configuration) {
    case ConfigureFor::DPCplus:
      return (addr < 0x0c00) && (addr > 0x0028);

    case ConfigureFor::CDF:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x06e0) && (addr < (0x0e60 + 284)));

    case ConfigureFor::CDF1:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x00a0) && (addr < (0x00a0 + 284)));

    case ConfigureFor::CDFJ:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x0098) && (addr < (0x0098 + 292)));

    case ConfigureFor::CDFJplus:
      return (addr < 0x0800) && (addr > 0x0028) && !((addr >= 0x0098) && (addr < (0x0098 + 292))) && addr != 0x3E0;

    case ConfigureFor::BUS:
      return (addr < 0x06d8) && (addr > 0x0028);

    default:
      break;  // Stop braindead compiler from complaining
  }

  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::read16Checked(uInt32 addr)
{
  if(addr & 1)
    fatalError("read16", addr, "abort - misaligned");
  thumbStat(_stats.reads);

  switch(addr & REGION_MASK)
  {
    case ROM_BASE:
    case RAM_BASE:
    {
      const bool isRAM = addr >= RAM_BASE;

      if(isRAM ? isInvalidRAM(addr) : isInvalidROM(addr))
        return fatalError("read16", addr, "abort - out of range");

      const uInt32 idx = (addr & ~REGION_MASK) >> 1;
      const uInt32 data = CONV_RAMROM(isRAM ? _ram[idx] : _rom[idx]);

      doDbug("read16({:08x})={:04x}\n", idx, data);
      return data;
    }

    default:
      if(addr == MAMCR)
      {
        doDbug("read32(MAMCR{})={} *", addr, U32(_mamcr));
        return U32(_mamcr);
      }
      break;
  }
  return fatalError("read16", addr, "abort");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::read32Checked(uInt32 addr)
{
  if(addr & 3)
    fatalError("read32", addr, "abort - misaligned");

  switch(addr & REGION_MASK)
  {
    case ROM_BASE:
    case RAM_BASE:
    {
      if(addr >= RAM_BASE ? isInvalidRAM(addr) : isInvalidROM(addr))
        return fatalError("read32", addr, "abort - out of range");

      const uInt32 lo = read16Checked(addr+0);
      const uInt32 data = lo | (read16Checked(addr+2) << 16);

      doDbug("read32({:08x})={:08x}\n", addr, data);
      return data;
    }

    default:
      return readPeripheral(addr);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE uInt32 Thumbulator::read16(uInt32 addr)
{
  if(FAST_ACCESS && (addr & 1) == 0)
  {
    if(!isInvalidRAM(addr))
      return CONV_RAMROM(_ram[(addr - RAM_BASE) >> 1]);
    if(!isInvalidROM(addr))
      return CONV_RAMROM(_rom[addr >> 1]);
  }
  return read16Checked(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE uInt32 Thumbulator::read32(uInt32 addr)
{
  if(FAST_ACCESS && (addr & 3) == 0)
  {
    const uInt16* data = nullptr;

    if(!isInvalidRAM(addr))
      data = &_ram[(addr - RAM_BASE) >> 1];
    else if(!isInvalidROM(addr))
      data = &_rom[addr >> 1];
    if(data)
      return CONV_RAMROM(data[0]) | (CONV_RAMROM(data[1]) << 16);
  }
  return read32Checked(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void Thumbulator::write16(uInt32 addr, uInt32 data)
{
  // RAM above the driver is never protected
  if(FAST_ACCESS && (addr & 1) == 0 && addr >= RAM_BASE + DRIVER_SIZE && !isInvalidRAM(addr))
    _ram[(addr - RAM_BASE) >> 1] = CONV_DATA(data);
  else
    write16Checked(addr, data);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void Thumbulator::write32(uInt32 addr, uInt32 data)
{
  if(FAST_ACCESS && (addr & 3) == 0 && addr >= RAM_BASE + DRIVER_SIZE && !isInvalidRAM(addr))
  {
    const uInt32 idx = (addr - RAM_BASE) >> 1;

    _ram[idx] = CONV_DATA(data);
    _ram[idx + 1] = CONV_DATA(data >> 16);
  }
  else
    write32Checked(addr, data);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::readPeripheral(uInt32 addr)
{
  // The timers must include the cycles of the current instruction's fetch
  finishFetch();

  switch(addr)
  {
    case MAMCR:
      doDbug("read32(MAMCR{})={} *", addr, U32(_mamcr));
      return U32(_mamcr);

    case T0TCR:
      return _timer0.control;

    case T0TC:
      return _timer0.read(_totalCycles, _armCyclesFactor);

    case T1TCR:
      return _timer1.control;

    case T1TC:
      return _timer1.read(_totalCycles, _armCyclesFactor);

    case SYSTICK_CTRL:
    {
      const uInt32 data = _systickCtrl;

      _systickCtrl &= ~0x00010000U;
      return data;
    }

    case SYSTICK_LOAD:
      return _systickReload;

    case SYSTICK_VAL:
      return _systickCount;

    case APBDIV:
      // Used by ARM code to enable the cycle counting
      enableCycleCount(true);
      return 1;  // random value

    case SYSTICK_CAL:
    default:
      return _systickCalibrate;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::writePeripheral(uInt32 addr, uInt32 data)
{
  // The timers must include the cycles of the current instruction's fetch
  finishFetch();

  switch(addr)
  {
    case UART:
      doDiss("uart: [{}]\n", static_cast<char>(data & 0xFF));
      break;

    case T0TCR:
      _timer0.writeControl(data, _totalCycles);
      break;

    case T0TC:
      _timer0.write(data, _totalCycles);
      break;

    case T1TCR:
      // Starts one cycle later (measured on hardware)
      _timer1.writeControl(data, _totalCycles, _countCycles ? 1 : 0);
      break;

    case T1TC:
      _timer1.write(data, _totalCycles);
      break;

    case SYSTICK_CTRL:
    {
      const bool wasEnabled = _systickCtrl & 1;

      _systickCtrl = data & 0x00010007;
      // timer started, load count
      if(!wasEnabled && (_systickCtrl & 1))
        _systickCount = _systickReload;
      break;
    }

    case SYSTICK_LOAD:
      _systickReload = data & 0x00FFFFFF;
      break;

    case SYSTICK_VAL:
      _systickCount = data & 0x00FFFFFF;
      break;

    case SYSTICK_CAL:
      _systickCalibrate = data & 0x00FFFFFF;
      break;

    case MAMCR:
      doDbug("write32(MAMCR,{:08x}) *\n", data);
      if(!_lockMamcr)
        _mamcr = static_cast<MamModeType>(data & 0x3);
      break;

    default:
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE uInt32 Thumbulator::readRegister(uInt32 reg)
{
  reg &= 0xF;
  const uInt32 data = _regNorm[reg];
  doDbug("readRegister({})={:08x}\n", reg, data);
  return data;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool COUNT>
FORCE_INLINE void Thumbulator::writeRegister(uInt32 reg, uInt32 data)
{
  reg &= 0xF;
  doDbug("writeRegister({},{:08x})\n", reg, data);
  if(reg == 15)
  {
    data &= ~1;
    thumbStat(_stats.taken);
    // Refill the pipeline ('data' is the branch target + 2)
    incNCycles<COUNT>(data - 2, AccessType::branch);
    incSCycles<COUNT>(data, AccessType::branch);
  }
  _regNorm[reg] = data;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::reg(uInt32 n)
{
  return readRegister(n);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::setReg(uInt32 n, uInt32 value)
{
  if(_countCycles)
    writeRegister<true>(n, value);
  else
    writeRegister<false>(n, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FORCE_INLINE void Thumbulator::do_cvflag(uInt32 a, uInt32 b, uInt32 c)
{
  const uInt32 rc = a + b + c;

  // Carry out of bit 31, and signed overflow
  _cFlag = ((a & b) | ((a | b) & ~rc)) >> 31;
  _vFlag = ((a ^ rc) & (b ^ rc)) >> 31;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::Op Thumbulator::decodeInstructionWord(uint16_t inst, uInt32 pc) {
  //ADC add with carry
  if((inst & 0xFFC0) == 0x4140) return Op::adc;

  //ADD(1) small immediate two registers
  if((inst & 0xFE00) == 0x1C00 && (inst >> 6) & 0x7) return Op::add1;

  //ADD(2) big immediate one register
  if((inst & 0xF800) == 0x3000) return Op::add2;

  //ADD(3) three registers
  if((inst & 0xFE00) == 0x1800) return Op::add3;

  //ADD(4) two registers one or both high no flags
  if((inst & 0xFF00) == 0x4400) return Op::add4;

  //ADD(5) rd = pc plus immediate
  if((inst & 0xF800) == 0xA000) return Op::add5;

  //ADD(6) rd = sp plus immediate
  if((inst & 0xF800) == 0xA800) return Op::add6;

  //ADD(7) sp plus immediate
  if((inst & 0xFF80) == 0xB000) return Op::add7;

  //AND
  if((inst & 0xFFC0) == 0x4000) return Op::and_;

  //ASR(1) two register immediate
  if((inst & 0xF800) == 0x1000) return Op::asr1;

  //ASR(2) two register
  if((inst & 0xFFC0) == 0x4100) return Op::asr2;

  //B(1) conditional branch, decoded into its variants
  if((inst & 0xF000) == 0xD000)
  {
    const uInt32 op = (inst >> 8) & 0xF;
    uInt32 rb = inst & 0xFF;

    if(rb & 0x80)
      rb |= (~0U) << 8;
    rb <<= 1;
    rb += pc;
    rb += 2;
    // pc can be outside the ROM (the uncached execute() path decodes RAM-
    // resident code too); an out-of-range pc shares the one reserved slot
    // at _decodedParam[_romSize / 2] with the matching clamp in execute()'s
    // read, since only one uncached decode is ever in flight at a time
    _decodedParam[std::min(pc / 2, _romSize / 2)] = rb + 4;

    switch(op)
    {
      case 0x0: //b eq  z set
        return Op::beq;

      case 0x1: //b ne  z clear
        return Op::bne;

      case 0x2: //b cs c set
        return Op::bcs;

      case 0x3: //b cc c clear
        return Op::bcc;

      case 0x4: //b mi n set
        return Op::bmi;

      case 0x5: //b pl n clear
        return Op::bpl;

      case 0x6: //b vs v set
        return Op::bvs;

      case 0x7: //b vc v clear
        return Op::bvc;

      case 0x8: //b hi c set z clear
        return Op::bhi;

      case 0x9: //b ls c clear or z set
        return Op::bls;

      case 0xA: //b ge N == V
        return Op::bge;

      case 0xB: //b lt N != V
        return Op::blt;

      case 0xC: //b gt Z==0 and N == V
        return Op::bgt;

      case 0xD: //b le Z==1 or N != V
        return Op::ble;

      default:
        return Op::invalid;
    }
  }

  //B(2) unconditional branch
  if((inst & 0xF800) == 0xE000)
  {
    uInt32 rb = (inst >> 0) & 0x7FF;

    if(rb & (1U << 10U))
      rb |= (~0U) << 11;
    rb <<= 1;
    rb += pc;
    rb += 2;
    // pc can be outside the ROM (the uncached execute() path decodes RAM-
    // resident code too); an out-of-range pc shares the one reserved slot
    // at _decodedParam[_romSize / 2] with the matching clamp in execute()'s
    // read, since only one uncached decode is ever in flight at a time
    _decodedParam[std::min(pc / 2, _romSize / 2)] = rb + 4;

    return Op::b2;
  }

  //BIC
  if((inst & 0xFFC0) == 0x4380) return Op::bic;

  //BKPT
  if((inst & 0xFF00) == 0xBE00) return Op::bkpt;

  //BL/BLX(1) decoded into its variants
  if((inst & 0xE000) == 0xE000)
  {
    if((inst & 0x1800) == 0x1000) return Op::bl;
    else if((inst & 0x1800) == 0x1800) return Op::blx_thumb;
    else if((inst & 0x1800) == 0x0800) return Op::blx_arm;
    return Op::invalid;
  }

  //BLX(2)
  if((inst & 0xFF87) == 0x4780) return Op::blx2;

  //BX
  if((inst & 0xFF87) == 0x4700) return Op::bx;

  //CMN
  if((inst & 0xFFC0) == 0x42C0) return Op::cmn;

  //CMP(1) compare immediate
  if((inst & 0xF800) == 0x2800) return Op::cmp1;

  //CMP(2) compare register
  if((inst & 0xFFC0) == 0x4280) return Op::cmp2;

  //CMP(3) compare high register
  if((inst & 0xFF00) == 0x4500) return Op::cmp3;

  //CPS
  if((inst & 0xFFE8) == 0xB660) return Op::cps;

  //CPY copy high register
  if((inst & 0xFFC0) == 0x4600) return Op::cpy;

  //EOR
  if((inst & 0xFFC0) == 0x4040) return Op::eor;

  //LDMIA
  if((inst & 0xF800) == 0xC800) return Op::ldmia;

  //LDR(1) two register immediate
  if((inst & 0xF800) == 0x6800) return Op::ldr1;

  //LDR(2) three register
  if((inst & 0xFE00) == 0x5800) return Op::ldr2;

  //LDR(3)
  if((inst & 0xF800) == 0x4800) return Op::ldr3;

  //LDR(4)
  if((inst & 0xF800) == 0x9800) return Op::ldr4;

  //LDRB(1)
  if((inst & 0xF800) == 0x7800) return Op::ldrb1;

  //LDRB(2)
  if((inst & 0xFE00) == 0x5C00) return Op::ldrb2;

  //LDRH(1)
  if((inst & 0xF800) == 0x8800) return Op::ldrh1;

  //LDRH(2)
  if((inst & 0xFE00) == 0x5A00) return Op::ldrh2;

  //LDRSB
  if((inst & 0xFE00) == 0x5600) return Op::ldrsb;

  //LDRSH
  if((inst & 0xFE00) == 0x5E00) return Op::ldrsh;

  //LSL(1)
  if((inst & 0xF800) == 0x0000) return Op::lsl1;

  //LSL(2) two register
  if((inst & 0xFFC0) == 0x4080) return Op::lsl2;

  //LSR(1) two register immediate
  if((inst & 0xF800) == 0x0800) return Op::lsr1;

  //LSR(2) two register
  if((inst & 0xFFC0) == 0x40C0) return Op::lsr2;

  //MOV(1) immediate
  if((inst & 0xF800) == 0x2000) return Op::mov1;

  //MOV(2) two low registers
  if((inst & 0xFFC0) == 0x1C00) return Op::mov2;

  //MOV(3)
  if((inst & 0xFF00) == 0x4600) return Op::mov3;

  //MUL
  if((inst & 0xFFC0) == 0x4340) return Op::mul;

  //MVN
  if((inst & 0xFFC0) == 0x43C0) return Op::mvn;

  //NEG
  if((inst & 0xFFC0) == 0x4240) return Op::neg;

  //ORR
  if((inst & 0xFFC0) == 0x4300) return Op::orr;

  //POP
  if((inst & 0xFE00) == 0xBC00) return Op::pop;

  //PUSH
  if((inst & 0xFE00) == 0xB400) return Op::push;

  //REV
  if((inst & 0xFFC0) == 0xBA00) return Op::rev;

  //REV16
  if((inst & 0xFFC0) == 0xBA40) return Op::rev16;

  //REVSH
  if((inst & 0xFFC0) == 0xBAC0) return Op::revsh;

  //ROR
  if((inst & 0xFFC0) == 0x41C0) return Op::ror;

  //SBC
  if((inst & 0xFFC0) == 0x4180) return Op::sbc;

  //SETEND
  if((inst & 0xFFF7) == 0xB650) return Op::setend;

  //STMIA
  if((inst & 0xF800) == 0xC000) return Op::stmia;

  //STR(1)
  if((inst & 0xF800) == 0x6000) return Op::str1;

  //STR(2)
  if((inst & 0xFE00) == 0x5000) return Op::str2;

  //STR(3)
  if((inst & 0xF800) == 0x9000) return Op::str3;

  //STRB(1)
  if((inst & 0xF800) == 0x7000) return Op::strb1;

  //STRB(2)
  if((inst & 0xFE00) == 0x5400) return Op::strb2;

  //STRH(1)
  if((inst & 0xF800) == 0x8000) return Op::strh1;

  //STRH(2)
  if((inst & 0xFE00) == 0x5200) return Op::strh2;

  //SUB(1)
  if((inst & 0xFE00) == 0x1E00) return Op::sub1;

  //SUB(2)
  if((inst & 0xF800) == 0x3800) return Op::sub2;

  //SUB(3)
  if((inst & 0xFE00) == 0x1A00) return Op::sub3;

  //SUB(4)
  if((inst & 0xFF80) == 0xB080) return Op::sub4;

  //SWI SoftWare Interupt
  if((inst & 0xFF00) == 0xDF00) return Op::swi;

  //SXTB
  if((inst & 0xFFC0) == 0xB240) return Op::sxtb;

  //SXTH
  if((inst & 0xFFC0) == 0xB200) return Op::sxth;

  //TST
  if((inst & 0xFFC0) == 0x4200) return Op::tst;

  //UXTB
  if((inst & 0xFFC0) == 0xB2C0) return Op::uxtb;

  //UXTH Zero extend Halfword
  if((inst & 0xFFC0) == 0xB280) return Op::uxth;

  return Op::invalid;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool COUNT>
FORCE_INLINE bool Thumbulator::execute()  // NOLINT(readability-function-size,
                                          // google-readability-function-size,
                                          // hicpp-function-size)
{
  uInt32 sp{0}, inst{0}, ra{0}, rb{0}, rc{0}, rm{0}, rd{0}, rn{0}, rs{0};

  uInt32 pc = readRegister(15);

  const uInt32 instructionPtr = pc - 2;
  const uInt32 instructionPtr2 = instructionPtr >> 1;
  uInt32 decodedParamIdx = instructionPtr2;
  Op decodedOp{};

  // Due to the pipeline, an instruction at 'addr' fetches the one at addr + 4
  if constexpr(COUNT)
    startFetch(instructionPtr + 4);

  if(!isInvalidROM(instructionPtr)) [[likely]]
  {
    inst = CONV_RAMROM(_rom[instructionPtr2]);
    decodedOp = _decodedRom[instructionPtr2];
    doDbug("fetch16({:08x})={:04x}\n", instructionPtr2, inst);

    if constexpr(COUNT)
    {
      // Other than all other branches, conditional ones always wait for the fetch
      if((inst & 0xF000) == 0xD000)
        finishFetch();
      _fetchBX = (inst & 0xFF80) == 0x4700;
    }
  }
  else
  {
    inst = fetch16(instructionPtr);
    if(instructionPtr < _romSize)
      decodedOp = _decodedRom[instructionPtr2];
    else
    {
      // Code in RAM is decoded each time, and uses the one reserved slot which
      // decodeInstructionWord() clamps its uncached writes to
      decodedOp = decodeInstructionWord(U16(inst), instructionPtr);
      decodedParamIdx = _romSize / 2;
    }
  }

  pc += 2;
  _regNorm[15] = pc;
  doDiss("{:08x}: {:04x} ", (pc-5), inst);

  ++_stats.instructions;

  if constexpr(COUNT_OPS)
    ++_opCount[std::to_underlying(decodedOp)];

  // Conditional branches, their target was calculated when decoding them
  const auto branchIf = [&](bool condition)
  {
    thumbStat(_stats.branches);
    if(condition)
      writeRegister<COUNT>(15, _decodedParam[decodedParamIdx]);
  };
  // Signed comparison
  const auto isLess = [this] { return ((_znFlags >> 31) != 0) != (_vFlag != 0); };

  // Only the first access of a block transfer is non-sequential
  auto incBlockCycles = [this, first = true](uInt32 addr) mutable
  {
    if(first)
      incNCycles<COUNT>(addr);
    else
      incSCycles<COUNT>(addr);
    first = false;
  };

  switch(decodedOp)
  {
    //ADC
    case Op::adc: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      doDiss("adc r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      rc = _cFlag ? 1 : 0;
      writeRegister<COUNT>(rd, ra + rb + rc);
      _znFlags = ra + rb + rc;
      do_cvflag(ra, rb, rc);
      return false;
    }

    //ADD(1) small immediate two registers
    case Op::add1: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rb = (inst >> 6) & 0x7;
      // Only after an invalid fetch, otherwise this is decoded as MOV(2)
      if(rb == 0)
        break;
      doDiss("adds r{},r{},#0x{:02x}\n", rd, rn, rb);
      ra = readRegister(rn);
      rc = ra + rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(ra, rb, 0);
      return false;
    }

    //ADD(2) big immediate one register
    case Op::add2: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x7;
      doDiss("adds r{},#0x{:02x}\n", rd, rb);
      ra = readRegister(rd);
      rc = ra + rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(ra, rb, 0);
      return false;
    }

    //ADD(3) three registers
    case Op::add3: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("adds r{},r{},r{}\n", rd, rn, rm);
      ra = readRegister(rn);
      rb = readRegister(rm);
      rc = ra + rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(ra, rb, 0);
      return false;
    }

    //ADD(4) two registers one or both high no flags
    case Op::add4: {
      rd  = (inst >> 0) & 0x7;
      rd |= (inst >> 4) & 0x8;
      rm  = (inst >> 3) & 0xF;
      doDiss("add r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      rc = ra + rb;
      if(rd == 15)
      {
        if((rc & 1) == 0)
          fatalError("add pc", pc, rc, " produced an arm address");

        rc += 2;  //The program counter is special
      }
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //ADD(5) rd = pc plus immediate
    case Op::add5: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x7;
      rb <<= 2;
      doDiss("add r{},PC,#0x{:02x}\n", rd, rb);
      ra = readRegister(15);
      rc = (ra & (~3U)) + rb;
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //ADD(6) rd = sp plus immediate
    case Op::add6: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x7;
      rb <<= 2;
      doDiss("add r{},SP,#0x{:02x}\n", rd, rb);
      ra = readRegister(13);
      rc = ra + rb;
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //ADD(7) sp plus immediate
    case Op::add7: {
      rb = (inst >> 0) & 0x7F;
      rb <<= 2;
      doDiss("add SP,#0x{:02x}\n", rb);
      ra = readRegister(13);
      rc = ra + rb;
      writeRegister<COUNT>(13, rc);
      return false;
    }

    //AND
    case Op::and_: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("ands r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      rc = ra & rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //ASR(1) two register immediate
    case Op::asr1: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss("asrs r{},r{},#0x{:02x}\n", rd, rm, rb);
      rc = readRegister(rm);
      // A shift by 0 means 32, which gives the same as 31 (except for C)
      _cFlag = (rc >> (rb ? rb - 1 : 31)) & 1;
      rc = U32(I32(rc) >> (rb ? rb : 31));
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //ASR(2) two register
    case Op::asr2: {
      rd = (inst >> 0) & 0x07;
      rs = (inst >> 3) & 0x07;
      doDiss("asrs r{},r{}\n", rd, rs);
      rc = readRegister(rd);
      rb = readRegister(rs) & 0xFF;
      if(rb != 0)
      {
        _cFlag = (rc >> std::min(rb - 1, 31U)) & 1;
        rc = U32(I32(rc) >> std::min(rb, 31U));
      }
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      incICycles<COUNT>();
      return false;
    }

    //B(1) conditional branch variants:
    // (beq, bne, bcs, bcc, bmi, bpl, bvs, bvc, bhi, bls, bge, blt, bgt, ble)
    case Op::beq:
      branchIf(!_znFlags);
      return false;

    case Op::bne:
      branchIf(_znFlags);
      return false;

    case Op::bcs:
      branchIf(_cFlag);
      return false;

    case Op::bcc:
      branchIf(!_cFlag);
      return false;

    case Op::bmi:
      branchIf(_znFlags & 0x80000000);
      return false;

    case Op::bpl:
      branchIf(!(_znFlags & 0x80000000));
      return false;

    case Op::bvs:
      branchIf(_vFlag);
      return false;

    case Op::bvc:
      branchIf(!_vFlag);
      return false;

    case Op::bhi:
      branchIf(_cFlag && _znFlags);
      return false;

    case Op::bls:
      branchIf(!_cFlag || !_znFlags);
      return false;

    case Op::bge:
      branchIf(!isLess());
      return false;

    case Op::blt:
      branchIf(isLess());
      return false;

    case Op::bgt:
      branchIf(_znFlags && !isLess());
      return false;

    case Op::ble:
      branchIf(!_znFlags || isLess());
      return false;

    //B(2) unconditional branch
    case Op::b2:
      branchIf(true);
      return false;

    //BIC
    case Op::bic: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("bics r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      rc = ra & (~rb);
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //BKPT
    case Op::bkpt: {
      rb = (inst >> 0) & 0xFF;
      _statusMsg << "bkpt 0x" << Base::HEX2 << rb << '\n';
      return true;
    }

    //BL/BLX(1) variants
    // (bl, blx_thumb, blx_arm)
    case Op::bl: {
      // branch to label
      doDiss("\n");
      rb = inst & 0x7FF;
      if(rb & 0x400) rb |= ~0x7FFU; //sign extend
      rb <<= 12;
      rb += pc;
      writeRegister<COUNT>(14, rb);
      return false;
    }

    case Op::blx_thumb: {
      // branch to label, switch to thumb
      rb = readRegister(14);
      rb += (inst & 0x7FF) << 1;
      rb += 2;
      doDiss("bl 0x{:08x}\n", (rb-3));
      writeRegister<COUNT>(14, (pc-2) | 1);
      writeRegister<COUNT>(15, rb);
      return false;
    }

    case Op::blx_arm: {
      // branch to label, switch to arm
      // fxq: this should exit the code without having to detect it
      // TJ: seems to be not used
      rb = readRegister(14);
      rb += (inst & 0x7FF) << 1;
      rb &= 0xFFFFFFFC;
      rb += 2;
      doDiss("bl 0x{:08x}\n", (rb-3));
      writeRegister<COUNT>(14, (pc-2) | 1);
      writeRegister<COUNT>(15, rb);
      return false;
    }

    //BLX(2)
    case Op::blx2: {
      rm = (inst >> 3) & 0xF;
      doDiss("blx r{}\n", rm);
      rc = readRegister(rm);
      rc += 2;
      if(rc & 1)
      {
        writeRegister<COUNT>(14, (pc-2) | 1);
        writeRegister<COUNT>(15, rc);
        return false;
      }
      else
      {
        // fxq: this could serve as exit code
        return true;
      }
    }

    //BX
    case Op::bx: {
      rm = (inst >> 3) & 0xF;
      doDiss("bx r{}\n", rm);
      rc = readRegister(rm);
      rc += 2;
      if(rc & 1)
      {
        // branch to odd address denotes 16 bit ARM code
        rc &= ~1;
        writeRegister<COUNT>(15, rc);
        return false;
      }
      else
      {
        // branch to even address denotes 32 bit ARM code, which this core
        // cannot execute.  Hand it off to the bus delegate (the owning
        // cartridge), which emulates its own driver routines; it returns true
        // if it did so (execution resumes after the call) or false to stop.
        if(_bus && _bus->armBranch(pc, *this))
        {
          rc = readRegister(14); // lr
          rc += 2;
          writeRegister<COUNT>(15, rc);
          return false;
        }
        return true;
      }
    }

    //CMN
    case Op::cmn: {
      rn = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("cmns r{},r{}\n", rn, rm);
      ra = readRegister(rn);
      rb = readRegister(rm);
      rc = ra + rb;
      _znFlags = rc;
      do_cvflag(ra, rb, 0);
      return false;
    }

    //CMP(1) compare immediate
    case Op::cmp1: {
      rb = (inst >> 0) & 0xFF;
      rn = (inst >> 8) & 0x07;
      doDiss("cmp r{},#0x{:02x}\n", rn, rb);
      ra = readRegister(rn);
      rc = ra - rb;
      _znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return false;
    }

    //CMP(2) compare register
    case Op::cmp2: {
      rn = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("cmps r{},r{}\n", rn, rm);
      ra = readRegister(rn);
      rb = readRegister(rm);
      rc = ra - rb;
      _znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return false;
    }

    //CMP(3) compare high register
    case Op::cmp3: {
      rn = (inst >> 0) & 0x7;
      rn |= (inst >> 4) & 0x8;
      rm = (inst >> 3) & 0xF;
      doDiss("cmps r{},r{}\n", rn, rm);
      ra = readRegister(rn);
      rb = readRegister(rm);
      rc = ra - rb;
      _znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return false;
    }

    //CPS
    case Op::cps: {
      doDiss("cps TODO\n");
      return true;
    }

    //CPY copy high register
    case Op::cpy: {
      //same as mov except you can use both low registers
      //going to let mov handle high registers
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("cpy r{},r{}\n", rd, rm);
      rc = readRegister(rm);
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //EOR
    case Op::eor: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("eors r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      rc = ra ^ rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //LDMIA
    case Op::ldmia: {
      rn = (inst >> 8) & 0x7;
      doDiss("ldmia r{}!,", rn);
      doDissRegs(inst & 0xFF);
      sp = readRegister(rn);
      for(uInt32 regs = inst & 0xFF; regs; regs &= regs - 1)
      {
        writeRegister<COUNT>(std::countr_zero(regs), read32(sp));
        incBlockCycles(sp);
        sp += 4;
      }
      incICycles<COUNT>(); // Note: destination PC not possible, see pop instead
      //there is a write back exception.
      if((inst & (1U << rn)) == 0)
        writeRegister<COUNT>(rn, sp);
      return false;
    }

    //LDR(1) two register immediate
    case Op::ldr1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 2;
      doDiss("ldr r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = readRegister(rn) + rb;
      rc = read32(rb);
      writeRegister<COUNT>(rd, rc);
      incLdrCycles(rb);
      return false;
    }

    //LDR(2) three register
    case Op::ldr2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("ldr r{},[r{},r]\n", rd, rn);
      rb = readRegister(rn) + readRegister(rm);
      rc = read32(rb);
      writeRegister<COUNT>(rd, rc);
      incLdrCycles(rb);
      return false;
    }

    //LDR(3)
    case Op::ldr3: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      rb <<= 2;
      doDiss("ldr r{},[PC+#0x{:02x}] ", rd, rb);
      ra = readRegister(15);
      ra &= ~3;
      rb += ra;
      doDiss(";@ 0x{:02x}\n", rb);
      rc = read32(rb);
      writeRegister<COUNT>(rd, rc);
      incLdrCycles(rb);
      return false;
    }

    //LDR(4)
    case Op::ldr4: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      rb <<= 2;
      doDiss("ldr r{},[SP+#0x{:02x}]\n", rd, rb);
      ra = readRegister(13);
      //ra&=~3;
      rb += ra;
      rc = read32(rb);
      writeRegister<COUNT>(rd, rc);
      incLdrCycles(rb);
      return false;
    }

    //LDRB(1)
    case Op::ldrb1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss("ldrb r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = readRegister(rn) + rb;
      rc = read16(rb & (~1U));
      if(rb & 1)
      {
        rc >>= 8;
      }
      else
      {
      }
      writeRegister<COUNT>(rd, rc & 0xFF);
      incLdrbCycles(rb);
      return false;
    }

    //LDRB(2)
    case Op::ldrb2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("ldrb r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = read16(rb & (~1U));
      if(rb & 1)
      {
        rc >>= 8;
      }
      writeRegister<COUNT>(rd, rc & 0xFF);
      incLdrbCycles(rb);
      return false;
    }

    //LDRH(1)
    case Op::ldrh1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 1;
      doDiss("ldrh r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = readRegister(rn) + rb;
      rc = read16(rb);
      writeRegister<COUNT>(rd, rc & 0xFFFF);
      incLdrCycles(rb);
      return false;
    }

    //LDRH(2)
    case Op::ldrh2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("ldrh r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = read16(rb);
      writeRegister<COUNT>(rd, rc & 0xFFFF);
      incLdrCycles(rb);
      return false;
    }

    //LDRSB
    case Op::ldrsb: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("ldrsb r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = read16(rb & (~1U));
      if(rb & 1)
      {
        rc >>= 8;
      }
      rc = U32(I8(rc));
      writeRegister<COUNT>(rd, rc);
      incLdrbCycles(rb);
      return false;
    }

    //LDRSH
    case Op::ldrsh: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("ldrsh r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = read16(rb);
      rc = U32(I16(rc));
      writeRegister<COUNT>(rd, rc);
      incLdrCycles(rb);
      return false;
    }

    //LSL(1)
    case Op::lsl1: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss("lsls r{},r{},#0x{:02x}\n", rd, rm, rb);
      rc = readRegister(rm);
      // A shift by 0 does not change C
      if(rb != 0)
      {
        _cFlag = rc & (1U << (32-rb));
        rc <<= rb;
      }
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //LSL(2) two register
    case Op::lsl2: {
      rd = (inst >> 0) & 0x07;
      rs = (inst >> 3) & 0x07;
      doDiss("lsls r{},r{}\n", rd, rs);
      rc = readRegister(rd);
      rb = readRegister(rs) & 0xFF;
      if(rb >= 32)
      {
        _cFlag = rb == 32 ? rc & 1 : 0;
        rc = 0;
      }
      else if(rb != 0)
      {
        _cFlag = rc & (1U << (32-rb));
        rc <<= rb;
      }
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      incICycles<COUNT>();
      return false;
    }

    //LSR(1) two register immediate
    case Op::lsr1: {
      rd = (inst >> 0) & 0x07;
      rm = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss("lsrs r{},r{},#0x{:02x}\n", rd, rm, rb);
      rc = readRegister(rm);
      if(rb == 0)
      {
        _cFlag = rc & 0x80000000;
        rc = 0;
      }
      else
      {
        _cFlag = rc & (1U << (rb-1));
        rc >>= rb;
      }
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //LSR(2) two register
    case Op::lsr2: {
      rd = (inst >> 0) & 0x07;
      rs = (inst >> 3) & 0x07;
      doDiss("lsrs r{},r{}\n", rd, rs);
      rc = readRegister(rd);
      rb = readRegister(rs) & 0xFF;
      if(rb >= 32)
      {
        _cFlag = rb == 32 ? rc & 0x80000000 : 0;
        rc = 0;
      }
      else if(rb != 0)
      {
        _cFlag = rc & (1U << (rb-1));
        rc >>= rb;
      }
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      incICycles<COUNT>();
      return false;
    }

    //MOV(1) immediate
    case Op::mov1: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      doDiss("movs r{},#0x{:02x}\n", rd, rb);
      writeRegister<COUNT>(rd, rb);
      _znFlags = rb;
      return false;
    }

    //MOV(2) two low registers
    case Op::mov2: {
      rd = (inst >> 0) & 7;
      rn = (inst >> 3) & 7;
      doDiss("movs r{},r{}\n", rd, rn);
      rc = readRegister(rn);
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      _cFlag = 0;
      _vFlag = 0;
      return false;
    }

    //MOV(3)
    case Op::mov3: {
      rd  = (inst >> 0) & 0x7;
      rd |= (inst >> 4) & 0x8;
      rm  = (inst >> 3) & 0xF;
      doDiss("mov r{},r{}\n", rd, rm);
      rc = readRegister(rm);
      if(rd == 15)
        rc += 2;  //The program counter is special
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //MUL
    case Op::mul: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("muls r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      // One internal cycle for each byte of the original Rd value, ignoring
      // leading sign bytes (measured on LPC2103 hardware)
      rc = ra ^ U32(I32(ra) >> 31);
      incICycles<COUNT>(std::max(1U, U32(std::bit_width(rc) + 7) / 8));
      rc = ra * rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //MVN
    case Op::mvn: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("mvns r{},r{}\n", rd, rm);
      ra = readRegister(rm);
      rc = (~ra);
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //NEG
    case Op::neg: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("negs r{},r{}\n", rd, rm);
      ra = readRegister(rm);
      rc = 0 - ra;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(0, ~ra, 1);
      return false;
    }

    //ORR
    case Op::orr: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("orrs r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = readRegister(rm);
      rc = ra | rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      return false;
    }

    //POP
    case Op::pop: {
      doDiss("pop ");
      doDissRegs(inst & 0xFF, inst & 0x100 ? "pc" : "");
      sp = readRegister(13);
      for(uInt32 regs = inst & 0xFF; regs; regs &= regs - 1)
      {
        writeRegister<COUNT>(std::countr_zero(regs), read32(sp));
        incBlockCycles(sp);
        sp += 4;
      }
      incICycles<COUNT>(); // load writeback (copied from ldmia)
      if(inst & 0x100)
      {
        rc = read32(sp);
        incBlockCycles(sp);
        rc += 2;
        writeRegister<COUNT>(15, rc);
        sp += 4;
      }
      writeRegister<COUNT>(13, sp);
      return false;
    }

    //PUSH
    case Op::push: {
      doDiss("push ");
      doDissRegs(inst & 0xFF, inst & 0x100 ? "lr" : "");
      sp = readRegister(13) - 4 * std::popcount(inst & 0x1FF);
      rd = sp;
      for(uInt32 regs = inst & 0xFF; regs; regs &= regs - 1)
      {
        write32(rd, readRegister(std::countr_zero(regs)));
        incBlockCycles(rd);
        rd += 4;
      }
      if(inst & 0x100)
      {
        write32(rd, readRegister(14));
        incBlockCycles(rd);
      }
      writeRegister<COUNT>(13, sp);
      fetchTypeN<COUNT>(); // ??? (copied from stmia)
      return false;
    }

    //REV
    case Op::rev: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      doDiss("rev r{},r{}\n", rd, rn);
      ra = readRegister(rn);
      rc = std::byteswap(ra);
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //REV16
    case Op::rev16: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      doDiss("rev16 r{},r{}\n", rd, rn);
      ra = readRegister(rn);
      rc = std::rotr(std::byteswap(ra), 16);
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //REVSH
    case Op::revsh: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      doDiss("revsh r{},r{}\n", rd, rn);
      ra = readRegister(rn);
      rc = U32(I16(std::byteswap(U16(ra))));
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //ROR
    case Op::ror: {
      rd = (inst >> 0) & 0x7;
      rs = (inst >> 3) & 0x7;
      doDiss("rors r{},r{}\n", rd, rs);
      rc = readRegister(rd);
      ra = readRegister(rs) & 0xFF;
      if(ra != 0)
      {
        rc = std::rotr(rc, I32(ra & 0x1F));
        _cFlag = rc & 0x80000000;
      }
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      incICycles<COUNT>();
      return false;
    }

    //SBC
    case Op::sbc: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("sbc r{},r{}\n", rd, rm);
      ra = readRegister(rd);
      rb = ~readRegister(rm);
      rc = _cFlag ? 1 : 0;
      writeRegister<COUNT>(rd, ra + rb + rc);
      _znFlags = ra + rb + rc;
      do_cvflag(ra, rb, rc);
      return false;
    }

    //SETEND
    case Op::setend: {
      _statusMsg << "setend not implemented\n";
      return true;
    }

    //STMIA
    case Op::stmia: {
      rn = (inst >> 8) & 0x7;
      doDiss("stmia r{}!,", rn);
      doDissRegs(inst & 0xFF);
      sp = readRegister(rn);
      for(uInt32 regs = inst & 0xFF; regs; regs &= regs - 1)
      {
        write32(sp, readRegister(std::countr_zero(regs)));
        incBlockCycles(sp);
        sp += 4;
      }
      writeRegister<COUNT>(rn, sp);
      fetchTypeN<COUNT>();
      return false;
    }

    //STR(1)
    case Op::str1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 2;
      doDiss("str r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = readRegister(rn) + rb;
      rc = readRegister(rd);
      write32(rb, rc);
      incStrCycles<COUNT>(rb);
      return false;
    }

    //STR(2)
    case Op::str2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("str r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = readRegister(rd);
      write32(rb, rc);
      incStrCycles<COUNT>(rb);
      return false;
    }

    //STR(3)
    case Op::str3: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      rb <<= 2;
      doDiss("str r{},[SP,#0x{:02x}]\n", rd, rb);
      rb = readRegister(13) + rb;
      rc = readRegister(rd);
      write32(rb, rc);
      incStrCycles<COUNT>(rb);
      return false;
    }

    //STRB(1)
    case Op::strb1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      doDiss("strb r{},[r{},#0x{:08x}]\n", rd, rn, rb);
      rb = readRegister(rn) + rb;
      rc = readRegister(rd);
      ra = read16(rb & (~1U));
      if(rb & 1)
      {
        ra &= 0x00FF;
        ra |= rc << 8;
      }
      else
      {
        ra &= 0xFF00;
        ra |= rc & 0x00FF;
      }
      write16(rb & (~1U), ra & 0xFFFF);
      incStrbCycles<COUNT>(rb);
      return false;
    }

    //STRB(2)
    case Op::strb2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("strb r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = readRegister(rd);
      ra = read16(rb & (~1U));
      if(rb & 1)
      {
        ra &= 0x00FF;
        ra |= rc << 8;
      }
      else
      {
        ra &= 0xFF00;
        ra |= rc & 0x00FF;
      }
      write16(rb & (~1U), ra & 0xFFFF);
      incStrbCycles<COUNT>(rb);
      return false;
    }

    //STRH(1)
    case Op::strh1: {
      rd = (inst >> 0) & 0x07;
      rn = (inst >> 3) & 0x07;
      rb = (inst >> 6) & 0x1F;
      rb <<= 1;
      doDiss("strh r{},[r{},#0x{:02x}]\n", rd, rn, rb);
      rb = readRegister(rn) + rb;
      rc=  readRegister(rd);
      write16(rb, rc & 0xFFFF);
      incStrCycles<COUNT>(rb);
      return false;
    }

    //STRH(2)
    case Op::strh2: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("strh r{},[r{},r{}]\n", rd, rn, rm);
      rb = readRegister(rn) + readRegister(rm);
      rc = readRegister(rd);
      write16(rb, rc & 0xFFFF);
      incStrCycles<COUNT>(rb);
      return false;
    }

    //SUB(1)
    case Op::sub1: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rb = (inst >> 6) & 0x7;
      doDiss("subs r{},r{},#0x{:02x}\n", rd, rn, rb);
      ra = readRegister(rn);
      rc = ra - rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return false;
    }

    //SUB(2)
    case Op::sub2: {
      rb = (inst >> 0) & 0xFF;
      rd = (inst >> 8) & 0x07;
      doDiss("subs r{},#0x{:02x}\n", rd, rb);
      ra = readRegister(rd);
      rc = ra - rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return false;
    }

    //SUB(3)
    case Op::sub3: {
      rd = (inst >> 0) & 0x7;
      rn = (inst >> 3) & 0x7;
      rm = (inst >> 6) & 0x7;
      doDiss("subs r{},r{},r{}\n", rd, rn, rm);
      ra = readRegister(rn);
      rb = readRegister(rm);
      rc = ra - rb;
      writeRegister<COUNT>(rd, rc);
      _znFlags = rc;
      do_cvflag(ra, ~rb, 1);
      return false;
    }

    //SUB(4)
    case Op::sub4: {
      rb = inst & 0x7F;
      rb <<= 2;
      doDiss("sub SP,#0x{:02x}\n", rb);
      ra = readRegister(13);
      ra -= rb;
      writeRegister<COUNT>(13, ra);
      return false;
    }

    //SWI
    case Op::swi:  // never used
      return true;

    //SXTB
    case Op::sxtb: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("sxtb r{},r{}\n", rd, rm);
      ra = readRegister(rm);
      rc = U32(I8(ra));
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //SXTH
    case Op::sxth: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("sxth r{},r{}\n", rd, rm);
      ra = readRegister(rm);
      rc = U32(I16(ra));
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //TST
    case Op::tst: {
      rn = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("tst r{},r{}\n", rn, rm);
      ra = readRegister(rn);
      rb = readRegister(rm);
      rc = ra & rb;
      _znFlags = rc;
      return false;
    }

    //UXTB
    case Op::uxtb: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("uxtb r{},r{}\n", rd, rm);
      ra = readRegister(rm);
      rc = ra & 0xFF;
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    //UXTH
    case Op::uxth: {
      rd = (inst >> 0) & 0x7;
      rm = (inst >> 3) & 0x7;
      doDiss("uxth r{},r{}\n", rd, rm);
      ra = readRegister(rm);
      rc = ra & 0xFFFF;
      writeRegister<COUNT>(rd, rc);
      return false;
    }

    // Silence compiler
    case Op::numOps:
      break;

    case Op::invalid:
    default:
      break;
  }

  _statusMsg << "invalid instruction " << Base::HEX8 << pc << " "
             << Base::HEX4 << inst << '\n';
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::reset()
{
  _regNorm.fill(0);

  _regNorm[13] = _cStack;              // SP
  _regNorm[14] = _cBase;               // LR
  _regNorm[15] = (_cStart + 2) & ~1U;  // PC (+2 for pipeline, always even)

  _znFlags = _cFlag = _vFlag = 0;

  _systickCtrl = 0x00000004;
  _systickReload = 0x00000000;
  _systickCount = 0x00000000;
  _systickCalibrate = 0x00ABCDEF;

  _statusMsg.str("");
  _stats = {};

  _totalCycles = 0;
  _nextFetchN = _fetchOpen = _fetchBX = false;
  _branchLine = _prefetchLine = _dataLine = _flashLine = NO_LINE;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::ChipPropsType Thumbulator::setChipType(ChipType type)
{
  if(type == ChipType::AUTO)
  {
    if(searchPattern(0x3016E5C0, 3))      // alternate bus location (standard = 0x3015E5C0)
      type = ChipType::LPC213x;
    else if(_romSize <= 0x8000)            // LPC2104.. is always > 32K
      type = ChipType::LPC2101;
    else if(searchPattern(0x1026E3A0))    // 70 MHz pattern (60 MHZ = 0x1025E3A0)
      type = ChipType::LPC2104_OC;
    else
      type = ChipType::LPC2104;
  }

  ChipPropsType props = CHIP_PROPS[U32(type)];

  // The driver sets the Flash timing at startup (confirmed on hardware)
  if(const uInt32 cycles = driverFlashCycles(); cycles > 0)
    props.flashCycles = cycles;

  _chipMHz = props.MHz;
  _flashCycles = props.flashCycles;
  _flashBanks = props.flashBanks;

  setConsoleTiming(_consoleTiming);

  return props;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::setMamMode(MamModeType mode)
{
  _callMamMode = MamModeType::AUTO;
  if(mode == MamModeType::AUTO)
  {
    _callMamMode = driverMamMode();
    // All other drivers fully enable the MAM once, at startup
    mode = _callMamMode == MamModeType::AUTO ? MamModeType::mode2 : _callMamMode;
  }
  _mamcr = mode;
}

// Notes:
// For exact cycle counting we have to
// - emulate the LPC21xx prefetch, branch and data buffers
// - differentiate between S and N cycles
// - simulate the pipeline (including stalls)
//
// The MAM has three buffers, each holding one 128-bit line of Flash:
// - prefetch buffer: the next line, which was read in advance
// - branch trail buffer: any other line read for an instruction fetch
// - data buffer: the last line read by a data access
// Lines not found there are read from Flash, which causes wait states. If a
// data access does this, the line prefetched meanwhile is lost.

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::startFetch(uInt32 addr)
{
  finishFetch();
  _fetchAddr = addr;
  _fetchOpen = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::finishFetch(bool discarded)
{
  if(!_fetchOpen)
    return;

  _fetchOpen = false;
  if(_nextFetchN)
  {
    _nextFetchN = false;
    fetchN(_fetchAddr, false);
  }
  else
    fetchS(_fetchAddr, discarded);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Thumbulator::fetchUnbuffered(uInt32 addr)
{
  if((addr & 0xC0000000) || _mamcr == MamModeType::modeX)
    ++_totalCycles;
  else if(_mamcr == MamModeType::mode0)
    _totalCycles += _flashCycles;
  else
    return false;

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::fetchN(uInt32 addr, bool isBranch)
{
  if(fetchUnbuffered(addr))
    return;

  const uInt32 line = addr >> FLASH_LINE_BITS;

  if(line == _branchLine || line == _prefetchLine)
  {
    // Partially enabled, the MAM mimics the timing of a Flash read
    thumbStat(_stats.mamBranchHits);
    _totalCycles += _mamcr == MamModeType::mode2 ? 1 : _flashCycles;
  }
  else if(line == _flashLine)
  {
    // A branch only waits for the rest of a running prefetch
    const bool isRunning = isBranch && _flashReady > _totalCycles;

    thumbStat(_stats.mamBranchHits);
    captureLine(line, isRunning || _mamcr == MamModeType::mode2 ? 1 : _flashCycles);
  }
  else
    readLine(line);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::fetchS(uInt32 addr, bool discarded)
{
  if(fetchUnbuffered(addr))
    return;

  const uInt32 line = addr >> FLASH_LINE_BITS;

  if(line == _branchLine || line == _prefetchLine)
  {
    thumbStat(_stats.mamPrefetchHits);
    ++_totalCycles;
    // Entering a buffered line starts the next prefetch
    if(_flashLine == NO_LINE && (addr & ((1U << FLASH_LINE_BITS) - 1)) == 0)
      startPrefetch(line + 1, _totalCycles);
  }
  else if(discarded && (line == _flashLine ? _mamcr == MamModeType::mode1
                                           : _fetchBX && _flashLine == NO_LINE))
    // Partially enabled, unconditional branches do not wait for the prefetched
    // line; BX also does not wait if there is none (measured on hardware)
    ++_totalCycles;
  else if(line == _flashLine &&
          (_flashBanks > 1 || _flashReady != _totalCycles + prefetchCycles()))
  {
    thumbStat(_stats.mamPrefetchHits);
    captureLine(line, 1);
  }
  else
    // Not prefetched, or the prefetch would only start now
    readLine(line);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::accessData(uInt32 addr)
{
  if((addr & 0xF0000000) == 0xE0000000)
    _totalCycles += PERIPHERAL_CYCLES;
  else if(!fetchUnbuffered(addr))
  {
    const uInt32 line = addr >> FLASH_LINE_BITS;

    if(line == _dataLine)
    {
      thumbStat(_stats.mamDataHits);
      _totalCycles += _mamcr == MamModeType::mode2 ? 1 : _flashCycles;
    }
    else
    {
      // Reading the Flash discards the prefetched line
      thumbStat(_stats.mamDataMisses);
      _totalCycles += _flashCycles;
      _dataLine = line;
      _flashLine = NO_LINE;
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::readLine(uInt32 line)
{
  thumbStat(_stats.mamPrefetchMisses);
  _totalCycles += _flashCycles;
  _branchLine = line;
  startPrefetch(line + 1, _totalCycles);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::captureLine(uInt32 line, uInt32 minCycles)
{
  const uInt32 flashFree = std::max(_totalCycles, _flashReady);

  _totalCycles = std::max(_totalCycles + minCycles, _flashReady);
  _prefetchLine = line;
  startPrefetch(line + 1, flashFree);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::startPrefetch(uInt32 line, uInt32 cycle)
{
  if(line == _branchLine || line == _prefetchLine)
    _flashLine = NO_LINE;
  else
  {
    _flashLine = line;
    _flashReady = cycle + prefetchCycles();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doSCycles(uInt32 addr, AccessType accessType)
{
  thumbStat(_stats.sCycles);
  finishFetch();
  if(accessType == AccessType::branch)
    fetchS(addr);
  else
    accessData(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doNCycles(uInt32 addr, AccessType accessType)
{
  thumbStat(_stats.nCycles);
  finishFetch(accessType == AccessType::branch);
  if(accessType == AccessType::branch)
    fetchN(addr, true);
  else
    accessData(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Thumbulator::doICycles(uInt32 m)
{
  thumbStat(_stats.iCycles);
  finishFetch();
  _totalCycles += m;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Thumbulator::searchPattern(uInt32 pattern, uInt32 repeats) const
{
  // Note: The pattern is defined in 1-0-3-2 byte order!
  const uInt16 patternLo = pattern >> 16;
  const uInt16 patternHi = pattern & 0xffff;
  uInt32 count = 0;

  // The pattern is always aligned to 4
  for(uInt32 i = 0; i < _romSize/2 - 2; i += 2)
  {
    if(_rom[i] == patternLo && _rom[i + 1] == patternHi && ++count == repeats)
      return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Thumbulator::driverFlashCycles() const
{
  // All drivers set up the MAM with the same instructions, in any registers:
  //   mov ra, #<cycles>; str ra, [rb, #4]; mov rc, #2; str rc, [rb]
  const uInt32 driverSize = std::min(_romSize, U32(2_KB)) / 2;
  const auto word = [this](uInt32 i) {
    return U32(CONV_RAMROM(_rom[i])) | (U32(CONV_RAMROM(_rom[i + 1])) << 16);
  };

  for(uInt32 i = 0; i + 8 <= driverSize; i += 2)
    if((word(i)     & 0xFFFF0FF8) == 0xE3A00000 &&
       (word(i + 2) & 0xFFF00FFF) == 0xE5800004 &&
       (word(i + 4) & 0xFFFF0FFF) == 0xE3A00002 &&
       (word(i + 6) & 0xFFF00FFF) == 0xE5800000)
      return word(i) & 0x7;

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Thumbulator::MamModeType Thumbulator::driverMamMode() const
{
  // CDF drivers set the mode right before they call the C code at 0x800:
  //   mov r3, #<mode>; str r3, [r2]; mov lr, pc; mov pc, #0x800
  static constexpr std::array<uInt16, 8> pattern = {
    0x3000, 0xE3A0, 0x3000, 0xE582, 0xE00F, 0xE1A0, 0xFB02, 0xE3A0
  };
  const uInt32 driverSize = std::min(_romSize, U32(2_KB)) / 2;

  for(uInt32 i = 0; i + pattern.size() <= driverSize; i += 2)
  {
    const uInt16 mode = CONV_RAMROM(_rom[i]) & 0x3;
    bool found = (CONV_RAMROM(_rom[i]) & ~0x3) == pattern[0];

    for(uInt32 j = 1; found && j < pattern.size(); ++j)
      found = CONV_RAMROM(_rom[i + j]) == pattern[j];
    if(found)
      return static_cast<MamModeType>(mode);
  }
  return MamModeType::AUTO;
}
// NOLINTEND(bugprone-signed-bitwise)
