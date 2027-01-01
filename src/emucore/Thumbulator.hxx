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

#ifndef THUMBULATOR_HXX
#define THUMBULATOR_HXX

// NOLINTBEGIN(bugprone-signed-bitwise)

class ThumbBusDelegate;

#include "bspf.hxx"
#include "ConsoleTiming.hxx"

class Thumbulator
{
  public:
    // control cartridge specific features of the Thumbulator class,
    // such as the start location for calling custom code
    enum class ConfigureFor: uInt8 {
      BUS,      // cartridges of type BUS
      CDF,      // cartridges of type CDF
      CDF1,     // cartridges of type CDF version 1
      CDFJ,     // cartridges of type CDFJ
      CDFJplus, // cartridges of type CDFJ+
      DPCplus   // cartridges of type DPC+
    };
    enum class ChipType: Int8 {
      AUTO = -1,
      LPC2101,    // Harmony (includes LPC2103)
      LPC2104_OC, // Dev cart overclocked (includes LPC2105)
      LPC2104,    // Dev cart (includes LPC2105)
      LPC213x,    // future use (includes LPC2132)
      numTypes
    };
    enum class MamModeType: Int8 {
      AUTO = -1, // use the mode set by the ROM's driver
      mode0, mode1, mode2, modeX
    };
    struct ChipPropsType {
      string_view name;
      double MHz;
      uInt32 flashCycles;
      uInt32 flashBanks;
    };
    // Only counts the instructions, unless STATISTICS is enabled
    struct Stats {
      uInt32 instructions{0};
      uInt32 reads{0}, writes{0};
      uInt32 nCycles{0}, sCycles{0}, iCycles{0};
      uInt32 branches{0}, taken{0};
      uInt32 mamPrefetchHits{0}, mamPrefetchMisses{0};
      uInt32 mamBranchHits{0}, mamBranchMisses{0};
      uInt32 mamDataHits{0}, mamDataMisses{0};
    };

    Thumbulator(const uInt16* rom_ptr, uInt16* ram_ptr, uInt32 rom_size,
                uInt32 c_base, uInt32 c_start, uInt32 c_stack,
                bool traponfatal, double cyclefactor,
                Thumbulator::ConfigureFor configurefor,
                ThumbBusDelegate* bus);
    ~Thumbulator() = default;

    /**
      Run the ARM code, and return when finished.  A std::runtime_error exception is
      thrown in case of any fatal errors/aborts (if enabled), containing the
      actual error, and the contents of the registers at that point in time.

      @return  The results of any debugging output (if enabled),
               otherwise an empty string
    */
    string run(uInt32& cycles, bool irqDrivenAudio);
    void enableCycleCount(bool enable) { _countCycles = CYCLE_COUNT && enable; }
    const Stats& stats() const { return _stats; }
    uInt32 cycles() const { return _totalCycles; }
    ChipPropsType setChipType(ChipType type = ChipType::AUTO);
    void setMamMode(MamModeType mode);
    void lockMamMode(bool lock) { _lockMamcr = lock; }
    MamModeType mamMode() const { return static_cast<MamModeType>(_mamcr); }

    void cycleFactor(double factor) {
      if constexpr(CYCLE_COUNT) _armCyclesFactor = factor;
    }
    double cycleFactor() const { return _armCyclesFactor; }

    // Register/cycle surface exposed to the bus delegate, so that cartridges
    // can emulate their own 32-bit ARM driver routines.  See ThumbBusDelegate.
    // Defined in the source file, like the inline functions they use.
    uInt32 reg(uInt32 n);
    void setReg(uInt32 n, uInt32 value);
    uInt32 flashCycles() const { return _flashCycles; }
    void incArmCycles(uInt32 cycles) {
      if constexpr(CYCLE_COUNT) _totalCycles += cycles;
    }

    /**
      Normally when a fatal error is encountered, the ARM emulation
      immediately throws an exception and exits.  This method allows execution
      to continue, and simply log the error.

      Note that this is meant for developers only, and should normally be
      always enabled.  It can be used to temporarily ignore illegal reads
      and writes, but a ROM which consistently performs these operations
      should be fixed, as it can cause crashes on real hardware.

      @param enable  Enable (the default) or disable exceptions on fatal errors
    */
    void trapFatalErrors(bool enable) { _trapOnFatal = enable; }

    /**
      Inform the Thumbulator class about the console currently in use,
      which is used to accurately determine how many 6507 cycles have
      passed while ARM code is being executed.
    */
    void setConsoleTiming(ConsoleTiming timing);

  private:
    // The ARM cycles are only used by the debugger and developer settings
  #ifdef DEBUGGER_SUPPORT
    static constexpr bool CYCLE_COUNT = true;
  #else
    static constexpr bool CYCLE_COUNT = false;
  #endif

    // Set these to true for development; the first two are extremely slow
    static constexpr bool DISASSEMBLY = false;
    static constexpr bool ACCESS_LOG  = false;
    static constexpr bool STATISTICS  = false;
    static constexpr bool COUNT_OPS   = false;

    // The checked accesses also do the logging and statistics
    static constexpr bool FAST_ACCESS = !ACCESS_LOG && !STATISTICS;

    enum class Op : uInt8 {
      invalid,
      adc,
      add1, add2, add3, add4, add5, add6, add7,
      and_,
      asr1, asr2,
      // b1 variants:
      beq, bne, bcs, bcc, bmi, bpl, bvs, bvc, bhi, bls, bge, blt, bgt, ble,
      b2,
      bic,
      bkpt,
      // blx1 variants:
      bl, blx_thumb, blx_arm,
      blx2,
      bx,
      cmn,
      cmp1, cmp2, cmp3,
      cps,
      cpy,
      eor,
      ldmia,
      ldr1, ldr2, ldr3, ldr4,
      ldrb1, ldrb2,
      ldrh1, ldrh2,
      ldrsb,
      ldrsh,
      lsl1, lsl2,
      lsr1, lsr2,
      mov1, mov2, mov3,
      mul,
      mvn,
      neg,
      orr,
      pop,
      push,
      rev,
      rev16,
      revsh,
      ror,
      sbc,
      setend,
      stmia,
      str1, str2, str3,
      strb1, strb2,
      strh1, strh2,
      sub1, sub2, sub3, sub4,
      swi,
      sxtb,
      sxth,
      tst,
      uxtb,
      uxth,
      numOps
    };
    enum class AccessType: uInt8 {
      branch, data
    };
    static constexpr std::array<ChipPropsType,
        U32(ChipType::numTypes)> CHIP_PROPS =
    {{
      { "LPC2101..3",    70.0, 4, 1 }, // LPC2101_02_03
      { "LPC2104..6 OC", 70.0, 4, 2 }, // LPC2104_05_06 Overclocked
      { "LPC2104..6",    60.0, 3, 2 }, // LPC2104_05_06
      { "LPC213x",       60.0, 3, 1 }, // LPC2132..
    }};

    // Timer of the LPC21xx (see NXP UM10161, chapter 15)
    struct Timer {
      uInt32 control{0};  // Timer Control Register, bit 0 = timer is counting
      uInt32 counter{0};  // Timer Counter, without the cycles of the current run
      uInt32 start{0};    // ARM cycle when the timer got started last time
      uInt32 total{0};    // ARM cycles before that

      bool isCounting() const { return control & 1; }
      // Adds the time between two runs
      void elapse(uInt32 ticks);
      uInt32 read(uInt32 cycle, double factor) const;
      void write(uInt32 value, uInt32 cycle);
      void writeControl(uInt32 value, uInt32 cycle, uInt32 startDelay = 0);
    };

  private:
    string doRun(uInt32& cycles, bool irqDrivenAudio);
    // Returns false if the ARM code has enabled cycle counting meanwhile
    template<bool COUNT> bool runLoop();
    uInt32 readRegister(uInt32 reg);
    template<bool COUNT> void writeRegister(uInt32 reg, uInt32 data);
    uInt32 fetch16(uInt32 addr);
    uInt32 read16(uInt32 addr);
    uInt32 read32(uInt32 addr);
    bool isInvalidROM(uInt32 addr) const;
    bool isInvalidRAM(uInt32 addr) const;
    bool isProtectedRAM(uInt32 addr);
    void write16(uInt32 addr, uInt32 data);
    void write32(uInt32 addr, uInt32 data);
    // Used for everything except valid accesses to ROM and unprotected RAM
    uInt32 read16Checked(uInt32 addr);
    uInt32 read32Checked(uInt32 addr);
    void write16Checked(uInt32 addr, uInt32 data);
    void write32Checked(uInt32 addr, uInt32 data);
    // LPC2103 memory-mapped peripherals (MAM, Timer0/1, SysTick), split out
    // from the 32-bit memory accessors to keep those readable
    uInt32 readPeripheral(uInt32 addr);
    void writePeripheral(uInt32 addr, uInt32 data);
    void updateTimers(uInt32 cycles);

    Op decodeInstructionWord(uint16_t inst, uInt32 pc);

    void do_cvflag(uInt32 a, uInt32 b, uInt32 c);

    // Throw a std::runtime_error exception containing an error referencing the
    // given message and variables
    // If that is disabled, 0 is returned as the result of an invalid read
    uInt32 fatalError(string_view opcode, uInt32 v1, string_view msg);
    uInt32 fatalError(string_view opcode, uInt32 v1, uInt32 v2, string_view msg);

    // Development output, not even formatted when disabled
    template<typename... Args>
    void doDiss(std::format_string<Args...> fmt, Args&&... args)
    {
      if constexpr(DISASSEMBLY)
        _statusMsg << std::format(fmt, std::forward<Args>(args)...);
    }
    void doDissRegs(uInt32 regs, string_view special = "");
    template<typename... Args>
    void doDbug(std::format_string<Args...> fmt, Args&&... args)
    {
      if constexpr(ACCESS_LOG)
        _statusMsg << std::format(fmt, std::forward<Args>(args)...);
    }
    static void thumbStat(uInt32& stat)
    {
      if constexpr(STATISTICS)
        ++stat;
    }

    void dumpCounters() const;
    void dumpRegs();
    // Returns true if the ARM code has finished
    template<bool COUNT> bool execute();
    void reset();

    // An instruction's fetch is only finished when it is known if it branches
    void startFetch(uInt32 addr);
    void finishFetch(bool discarded = false);
    // Sequential and non-sequential instruction fetches, and data accesses
    void fetchS(uInt32 addr, bool discarded = false);
    void fetchN(uInt32 addr, bool isBranch);
    void accessData(uInt32 addr);
    // Adds the cycles of accesses which do not use the MAM
    bool fetchUnbuffered(uInt32 addr);
    void readLine(uInt32 line);
    void captureLine(uInt32 line, uInt32 minCycles);
    void startPrefetch(uInt32 line, uInt32 cycle);
    // With two banks, the next line is read together with the current one
    uInt32 prefetchCycles() const { return _flashBanks > 1 ? 0 : _flashCycles; }
    void doSCycles(uInt32 addr, AccessType accessType);
    void doNCycles(uInt32 addr, AccessType accessType);
    void doICycles(uInt32 m);

    // Inline gated wrappers replacing the former INC_*_CYCLES macros.  COUNT is
    // the state of _countCycles, so that not counting has no overhead.
    template<bool COUNT>
    FORCE_INLINE void incSCycles(uInt32 addr, AccessType t = AccessType::data)
    { if constexpr(COUNT) doSCycles(addr, t); }
    template<bool COUNT>
    FORCE_INLINE void incNCycles(uInt32 addr, AccessType t = AccessType::data)
    { if constexpr(COUNT) doNCycles(addr, t); }
    template<bool COUNT>
    FORCE_INLINE void incICycles(uInt32 m = 1)
    { if constexpr(COUNT) doICycles(m); }
    // Not templates, since a load can enable the counting (see readPeripheral)
    FORCE_INLINE void incLdrCycles(uInt32 rb)
    { if(_countCycles) { doNCycles(rb, AccessType::data); doICycles(1); } }
    FORCE_INLINE void incLdrbCycles(uInt32 rb)
    { incLdrCycles(rb & (~1U)); }
    template<bool COUNT>
    FORCE_INLINE void incStrCycles(uInt32 rb)
    { incNCycles<COUNT>(rb, AccessType::data); fetchTypeN<COUNT>(); }
    template<bool COUNT>
    FORCE_INLINE void incStrbCycles(uInt32 rb)
    { incStrCycles<COUNT>(rb & (~1U)); }
    // The fetch following a store is non-sequential
    template<bool COUNT>
    FORCE_INLINE void fetchTypeN() { if constexpr(COUNT) _nextFetchN = true; }

    bool searchPattern(uInt32 pattern, uInt32 repeats = 1) const;
    // Settings used by the ROM's driver (AUTO = mode is not set for each call,
    // 0 cycles = unknown)
    MamModeType driverMamMode() const;
    uInt32 driverFlashCycles() const;

  private:
    const uInt16* _rom{nullptr};
    uInt32 _romSize{0};
    uInt32 _cBase{0};
    uInt32 _cStart{0};
    uInt32 _cStack{0};
    // Valid ROM addresses start at _romStart, and end after _romSpan bytes
    uInt32 _romStart{0}, _romSpan{0};
    vector<Op> _decodedRom;
    vector<uInt32> _decodedParam;
    uInt16* _ram{nullptr};
    uInt32 _ramSize{0};

    ConfigureFor _configuration;
    ConsoleTiming _consoleTiming{ConsoleTiming::ntsc};
    double _chipMHz{70.0};
    double _timingFactor{0.0};

    // Services 32-bit ARM driver routines this core cannot execute itself
    ThumbBusDelegate* _bus{nullptr};

    // normal execution mode, do not have a thread mode
    std::array<uInt32, 16> _regNorm{};
    uInt32 _znFlags{0};
    uInt32 _cFlag{0};
    uInt32 _vFlag{0};

    // LPC21xx peripherals; timer 1 is used for NTSC/PAL/SECAM detection
    MamModeType _mamcr{MamModeType::mode0};
    // Set by the driver before each call (AUTO = keep the current mode)
    MamModeType _callMamMode{MamModeType::AUTO};
    bool _lockMamcr{false};
    Timer _timer0, _timer1;
    uInt32 _systickCtrl{0}, _systickReload{0}, _systickCount{0}, _systickCalibrate{0};

    std::ostringstream _statusMsg;
    bool _trapOnFatal{true};
    Stats _stats;
    std::array<uInt32, U32(Op::numOps)> _opCount{};

    bool _countCycles{false};
    uInt32 _totalCycles{0};
    double _armCyclesFactor{1.0};
    uInt32 _fetchAddr{0};     // address of the current instruction's fetch
    bool _fetchOpen{false};   // the cycles of this fetch have not been added yet
    bool _nextFetchN{false};  // the next fetch is non-sequential
    bool _fetchBX{false};     // the current instruction is a BX

    // The Memory Accelerator Module (MAM) has one 128-bit buffer each for branch
    // targets, prefetched code and data (NXP UM10161, chapter 4)
    static constexpr uInt32 FLASH_LINE_BITS = 4, NO_LINE = ~0U;
    uInt32 _flashCycles{4};
    uInt32 _flashBanks{1};
    uInt32 _branchLine{NO_LINE}, _prefetchLine{NO_LINE}, _dataLine{NO_LINE};
    // The next line is prefetched, but stays in the Flash module until it is used
    uInt32 _flashLine{NO_LINE};
    uInt32 _flashReady{0};  // _totalCycles when this is finished

    // Memory map; the top four address bits select the region
    static constexpr uInt32
      REGION_MASK = 0xF0000000,
      ROM_BASE    = 0x00000000,
      RAM_BASE    = 0x40000000,
      DEBUG_BASE  = 0xD0000000,
      PERI_BASE   = 0xE0000000,
      HALT_BASE   = 0xF0000000,
      // Largest RAM area used by any driver
      DRIVER_SIZE = 0xC00;

    // Peripheral registers
    static constexpr uInt32
      UART         = 0xE0000000,
      T0TCR        = 0xE0004004,  // Timer 0 Control Register
      T0TC         = 0xE0004008,  // Timer 0 Counter
      T1TCR        = 0xE0008004,  // Timer 1 Control Register
      T1TC         = 0xE0008008,  // Timer 1 Counter
      SYSTICK_CTRL = 0xE000E010,
      SYSTICK_LOAD = 0xE000E014,
      SYSTICK_VAL  = 0xE000E018,
      SYSTICK_CAL  = 0xE000E01C,
      MAMCR        = 0xE01FC000,  // MAM Control Register
      APBDIV       = 0xE01FC100;

  private:
    // Following constructors and assignment operators not supported
    Thumbulator() = delete;
    Thumbulator(const Thumbulator&) = delete;
    Thumbulator(Thumbulator&&) = delete;
    Thumbulator& operator=(const Thumbulator&) = delete;
    Thumbulator& operator=(Thumbulator&&) = delete;
};

// NOLINTEND(bugprone-signed-bitwise)

#endif  // THUMBULATOR_HXX
