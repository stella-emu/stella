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

#ifdef DEBUGGER_SUPPORT
  #define THUMB_CYCLE_COUNT
  //#define COUNT_OPS
  //#define THUMB_STATS
#endif

#ifdef THUMB_CYCLE_COUNT
  #define TIMER_0           // enable timer 0 support (e.g. for measuring cycle count)
#endif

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
      string name;
      double MHz;
      uInt32 flashCycles;
      uInt32 flashBanks;
    };
    // All fields always present (cheap) so thumbStat()'s by-reference argument
    // binds even when THUMB_STATS is off; the increment itself is elided then.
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
    void enableCycleCount(bool enable) { _countCycles = enable; }
    const Stats& stats() const { return _stats; }
    uInt32 cycles() const { return _totalCycles; }
    ChipPropsType setChipType(ChipType type = ChipType::AUTO);
    void setMamMode(MamModeType mode) {
      mamcr = mode == MamModeType::AUTO ? driverMamMode() : mode;
    }
    void lockMamMode(bool lock) { _lockMamcr = lock; }
    MamModeType mamMode() const { return static_cast<MamModeType>(mamcr); }

  #ifdef THUMB_CYCLE_COUNT
    void cycleFactor(double factor) { _armCyclesFactor = factor; }
    double cycleFactor() const { return _armCyclesFactor; }
  #else
    void cycleFactor(double) { }
    double cycleFactor() const { return 1.0; }
  #endif

    // Register/cycle surface exposed to the bus delegate, so that cartridges
    // can emulate their own 32-bit ARM driver routines.  See ThumbBusDelegate.
    // reg()/setReg() are defined out-of-line as read/write_register have
    // internal linkage.
    uInt32 reg(uInt32 n);
    void setReg(uInt32 n, uInt32 value);
    uInt32 flashCycles() const {
    #ifdef THUMB_CYCLE_COUNT
      return _flashCycles;
    #else
      return 4;
    #endif
    }
    void incArmCycles([[maybe_unused]] uInt32 cycles) {
    #ifdef THUMB_CYCLE_COUNT
      _totalCycles += cycles;
    #endif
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
    void trapFatalErrors(bool enable) { trapOnFatal = enable; }

    /**
      Inform the Thumbulator class about the console currently in use,
      which is used to accurately determine how many 6507 cycles have
      passed while ARM code is being executed.
    */
    void setConsoleTiming(ConsoleTiming timing);

  private:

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
    // Always defined (even without cycle counting) so the cycle-helper
    // signatures below compile in non-debugger builds.
    enum class AccessType: uInt8 {
      branch, data
    };
    const std::array<ChipPropsType,
        U32(ChipType::numTypes)> ChipProps =
    {{
      { "LPC2101..3",    70.0, 4, 1 }, // LPC2101_02_03
      { "LPC2104..6 OC", 70.0, 4, 2 }, // LPC2104_05_06 Overclocked
      { "LPC2104..6",    60.0, 3, 2 }, // LPC2104_05_06
      { "LPC213x",       60.0, 3, 1 }, // LPC2132..
    }};

  private:
    string doRun(uInt32& cycles, bool irqDrivenAudio);
    // Returns false if the ARM code has enabled cycle counting meanwhile
    template<bool COUNT> bool runLoop();
    uInt32 read_register(uInt32 reg);
    template<bool COUNT> void write_register(uInt32 reg, uInt32 data);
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
    void updateTimer(uInt32 cycles);

    Op decodeInstructionWord(uint16_t inst, uInt32 pc);

    void do_cvflag(uInt32 a, uInt32 b, uInt32 c);

    // Throw a std::runtime_error exception containing an error referencing the
    // given message and variables
    // Note that the return value is never used in these methods
    int fatalError(string_view opcode, uInt32 v1, string_view msg);
    int fatalError(string_view opcode, uInt32 v1, uInt32 v2, string_view msg);

    void dump_counters() const;
    void dump_regs();
    template<bool COUNT> int execute();
    int reset();

  #ifdef THUMB_CYCLE_COUNT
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
  #else
    // No-ops when cycle counting is compiled out (zero overhead).
    template<bool COUNT>
    void incSCycles(uInt32, AccessType = AccessType::data) {}
    template<bool COUNT>
    void incNCycles(uInt32, AccessType = AccessType::data) {}
    template<bool COUNT> void incICycles(uInt32 = 1) {}
    void incLdrCycles(uInt32) {}
    void incLdrbCycles(uInt32) {}
    template<bool COUNT> void incStrCycles(uInt32) {}
    template<bool COUNT> void incStrbCycles(uInt32) {}
    template<bool COUNT> void fetchTypeN() {}
    void finishFetch(bool = false) {}
  #endif
    bool searchPattern(uInt32 pattern, uInt32 repeats = 1) const;
    // Settings used by the ROM's driver (0 cycles = unknown)
    MamModeType driverMamMode() const;
    uInt32 driverFlashCycles() const;

  private:
    const uInt16* rom{nullptr};
    uInt32 romSize{0};
    uInt32 cBase{0};
    uInt32 cStart{0};
    uInt32 cStack{0};
    // Valid ROM addresses start at romStart, and end after romSpan bytes
    uInt32 romStart{0}, romSpan{0};
    uInt32 ramSize{0};
    const unique_ptr<Op[]> decodedRom;
    const unique_ptr<uInt32[]> decodedParam;
    uInt16* ram{nullptr};
    std::array<uInt32, 16> reg_norm{}; // normal execution mode, do not have a thread mode
    uInt32 znFlags{0};
    uInt32 cFlag{0};
    uInt32 vFlag{0};
    MamModeType mamcr{MamModeType::mode0};
    bool handler_mode{false};
    uInt32 systick_ctrl{0}, systick_reload{0}, systick_count{0}, systick_calibrate{0};
    ChipType _chipType{ChipType::AUTO};
    ConsoleTiming _consoleTiming{ConsoleTiming::ntsc};
    double _chipMHz{70.0};
  #ifdef THUMB_CYCLE_COUNT
    uInt32 _flashCycles{4};
    uInt32 _flashBanks{1};
  #endif
    Stats _stats{0};
    bool _irqDrivenAudio{false};
    uInt32 _totalCycles{0};

    // For emulation of LPC2103's timer 1, used for NTSC/PAL/SECAM detection.
    // Register names from documentation:
    // http://www.nxp.com/documents/user_manual/UM10161.pdf
  #ifdef TIMER_0
    uInt32 T0TCR{0};      // Timer 0 Timer Control Register
    uInt32 T0TC{0};       // Timer 0 Timer Counter
    uInt32 tim0Start{0};  // _totalCycles when Timer 0 got started last time
    uInt32 tim0Total{0};  // total cycles of Timer 0
  #endif
    uInt32 T1TCR{0};      // Timer 1 Timer Control Register
    uInt32 T1TC{0};       // Timer 1 Timer Counter
    uInt32 tim1Start{0};  // _totalCycles when Timer 1 got started last time
    uInt32 tim1Total{0};  // total cycles of Timer 1
    double timing_factor{0.0};

    std::ostringstream statusMsg;
    bool trapOnFatal{true};
    bool _countCycles{false};
    bool _lockMamcr{false};

  #ifdef THUMB_CYCLE_COUNT
    double _armCyclesFactor{1.0};
    uInt32 _fetchAddr{0};     // address of the current instruction's fetch
    bool _fetchOpen{false};   // the cycles of this fetch have not been added yet
    bool _nextFetchN{false};  // the next fetch is non-sequential
    bool _fetchBX{false};     // the current instruction is a BX

    // The Memory Accelerator Module (MAM) has one 128-bit buffer each for branch
    // targets, prefetched code and data (NXP UM10161, chapter 4)
    static constexpr uInt32 FLASH_LINE_BITS = 4, NO_LINE = ~0U;
    uInt32 _branchLine{NO_LINE}, _prefetchLine{NO_LINE}, _dataLine{NO_LINE};
    // The next line is prefetched, but stays in the Flash module until it is used
    uInt32 _flashLine{NO_LINE};
    uInt32 _flashReady{0};  // _totalCycles when this is finished
  #endif
  #ifdef COUNT_OPS
    uInt32 opCount[size_t(Op::numOps)]{0};
  #endif

    ConfigureFor configuration;

    // Services 32-bit ARM driver routines this core cannot execute itself
    ThumbBusDelegate* myBus{nullptr};

    static constexpr uInt32
      ROMADDMASK = 0x7FFFF,
      RAMADDMASK = 0x7FFF,
      RAMBASE    = 0x40000000,
      // Largest RAM area used by any driver
      DRIVERSIZE = 0xC00,

      ROMSIZE = ROMADDMASK + 1,  // 512KB
      RAMSIZE = RAMADDMASK + 1,  // 32KB

      CPSR_N = 1U << 31U,
      CPSR_Z = 1U << 30U,
      CPSR_C = 1U << 29U,
      CPSR_V = 1U << 28U;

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
