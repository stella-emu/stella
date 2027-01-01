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

#ifndef DEBUGGER_HXX
#define DEBUGGER_HXX

class OSystem;
class Console;
class EventHandler;
class TiaInfoWidget;
class TiaOutputWidget;
class TiaZoomWidget;
class EditTextWidget;
class RomWidget;
class Expression;
class BreakpointMap;
class TrapArray;
class PromptWidget;
class ButtonWidget;

class M6502;
class System;
class CartDebug;
class CpuDebug;
class RiotDebug;
class TIADebug;
class DebuggerParser;
class RewindManager;
class TiaWindow;
class MemViewWindow;

#include <map>
#include <optional>
#include <unordered_map>

#include "Base.hxx"
#include "Rect.hxx"
#include "DialogContainer.hxx"
#include "DebuggerDialog.hxx"
#include "FrameBufferConstants.hxx"
#include "Cart.hxx"
#include "BreakpointMap.hxx"
#include "bspf.hxx"

/**
  The base dialog for all debugging widgets in Stella.  Also acts as the parent
  for all debugging operations in Stella (parser, 6502 debugger, etc).

  @author  Stephen Anthony
*/
class Debugger : public DialogContainer
{
  // Make these friend classes, to ease communications with the debugger
  // Although it isn't enforced, these classes should use accessor methods
  // directly, and not touch the instance variables
  friend class DebuggerParser;
  friend class EventHandler;
  friend class M6502;

  public:
    using FunctionMap    = std::unordered_map<string, unique_ptr<Expression>,
                             BSPF::StringHash, std::equal_to<>>;
    using FunctionDefMap = std::map<string, string, std::less<>>;

    /**
      Create a new debugger parent object
    */
    Debugger(OSystem& osystem, Console& console);
    ~Debugger() override;

  public:
    /**
      Initialize the debugger dialog container.
    */
    void initialize();

    /**
      The console has replaced its controllers, so the widgets showing them
      must be replaced too.
    */
    void updateControllers();

    /**
      Release everything that points into the console, which is about to be
      destroyed while this object lives on (the launcher keeps the debugger
      around until the next ROM replaces it).  Called by OSystem::closeConsole()
      while that console is still alive.  Nothing may use the debugger between
      here and the next console; the states that could are the ones that cannot
      be reached without one.
    */
    void detach();

    /**
      Initialize the video subsystem wrt this class.
    */
    FBInitStatus initializeVideo();

    /**
      Live window-resize handling, as for the launcher.  EventHandler records
      the latest dragged size (FrameBuffer::liveResize) and drives applyResize()
      to apply + re-flow it, so the window shows live content as it is dragged
      rather than a stretched snapshot.  updateTime() flushes any size the
      throttle skipped and, once the drag settles, persists the final size.
    */
    void updateTime(uInt64 time) override;
    bool applyResize() override;
    bool resizeInProgress() const override { return mySettleCountdown > 0; }

    /**
      The current (logical) size of the debugger window, which the dialog takes
      its own size from each time it lays out.
    */
    const Common::Size& size() const { return mySize; }

    /**
      The companion TIA window: a separate, debugger-controlled window showing
      the TIA image (pan/zoom inspection for now).  Toggled on demand; only
      meaningful while in the debugger.  renderTiaWindow() is called each frame
      by the main loop and draws into the companion's own window.
    */
    void toggleTiaWindow();
    void openTiaWindow();
    void closeTiaWindow();
    void renderTiaWindow();

    /**
      The user has dragged the companion TIA window's border.  Re-flows and
      presents it at the new size, independently of the debugger window.
    */
    void resizeTiaWindow(int width, int height);

    /**
      Re-apply the current HiDPI scale factor to the companion TIA window.
      Its size is tracked in logical units, so re-running the open path is
      what rescales it; the backend and its surfaces stay alive throughout.
    */
    void rescaleTiaWindow();

    /**
      Give the companion TIA window its video mode, at the size it currently
      tracks.  Shared by the initial open and by a later rescale.
    */
    void applyTiaWindowMode();

    /**
      Mark the companion TIA window as needing a redraw.  Called whenever the
      emulation state the window reflects may have changed (e.g. after a step,
      frame/scanline advance, or rewind), and when the OS asks the window to
      repaint.  A no-op when the window is closed; the actual redraw happens in
      the next renderTiaWindow().
    */
    void invalidateTiaWindow();

    /**
      The memory-view window; these mirror the TIA window's methods above.
      The debugger, TIA and memory-view windows may all be open at once.
    */
    void toggleMemViewWindow();
    void openMemViewWindow();
    void closeMemViewWindow();
    void renderMemViewWindow();
    void resizeMemViewWindow(int width, int height);
    void rescaleMemViewWindow();
    void applyMemViewWindowMode();

    /**
      Render every open companion window.  Called once per frame by the main
      loop; each is a no-op unless open or pending.
    */
    void renderSecondaryWindow();

    /**
      Re-apply the current HiDPI scale factor to every open companion window.
    */
    void rescaleSecondaryWindows();

    /**
      Wrapper method for EventHandler::enterDebugMode() for those classes
      that don't have access to EventHandler.

      @param message  Message to display when entering debugger
      @param address  An address associated with the message
    */
    bool start(string_view message = "", int address = -1, bool read = true,
               string_view toolTip = "");
    bool startWithFatalError(string_view message = "");

    /**
      Leave the debugger, either to the emulation or to the ROM launcher.
      The request is acted on from updateTime(), so the rest of a script
      still runs inside the debugger.
    */
    void exit(bool exitrom);

    /**
      Executed when debugger is quit.
    */
    void quit();

    bool addFunction(string_view name, string_view def,
                     unique_ptr<Expression> exp, bool builtin = false);
    static bool isBuiltinFunction(string_view name);
    bool delFunction(string_view name);
    const Expression& getFunction(string_view name) const;

    const string& getFunctionDef(string_view name) const;
    FunctionDefMap getFunctionDefMap() const;
    static string builtinHelp();

    /**
      Methods used by the command parser for tab-completion
      In this case, return completions from the function list
    */
    void getCompletions(string_view in, StringList& list, int fuzziness) const;

    /**
      The debugger subsystem responsible for all CPU state
    */
    CpuDebug& cpuDebug() const { return *myCpuDebug; }

    /**
      The debugger subsystem responsible for all Cart RAM/ROM state
    */
    CartDebug& cartDebug() const { return *myCartDebug; }

    /**
      The debugger subsystem responsible for all RIOT state
    */
    RiotDebug& riotDebug() const { return *myRiotDebug; }

    /**
      The debugger subsystem responsible for all TIA state
    */
    TIADebug& tiaDebug() const { return *myTiaDebug; }

    const GUI::Font& lfont() const      { return myDialog->lfont();     }
    const GUI::Font& nlfont() const     { return myDialog->nfont();     }
    void changeFont() const;

    DebuggerParser& parser() const      { return *myParser;             }
    PromptWidget& prompt() const        { return myDialog->prompt();    }
    RomWidget& rom() const              { return myDialog->rom();       }
    TiaOutputWidget& tiaOutput() const  { return myDialog->tiaOutput(); }

    /**
      The debugger's own keys, for use from its companion windows (see
      DebuggerDialog::handleGlobalKeyDown()).  Return true if handled.
    */
    bool handleGlobalKeyDown(StellaKey key, StellaMod mod, bool repeated) const {
      return myDialog->handleGlobalKeyDown(key, mod, repeated);
    }
    bool handleGlobalKeyUp(StellaKey key, StellaMod mod) const {
      return myDialog->handleGlobalKeyUp(key, mod);
    }

    BreakpointMap& breakPoints() const;

    TrapArray& readTraps() const;
    TrapArray& writeTraps() const;

    /**
      Sets a breakpoint.

      Returns true if successfully set
    */
    bool setBreakPoint(uInt16 addr, uInt16 bank = BreakpointMap::ANY_BANK,
                       uInt32 flags = 0) const;

    /**
      Clears a breakpoint.

      Returns true if successfully cleared
    */
    bool clearBreakPoint(uInt16 addr, uInt16 bank) const;

    /**
      Toggles a breakpoint

      Returns new state of breakpoint
    */
    bool toggleBreakPoint(uInt16 addr, uInt16 bank) const;

    /**
      Checks for a breakpoint.

      Returns true if existing, else false
    */
    bool checkBreakPoint(uInt16 addr, uInt16 bank) const;

    /**
      Run the debugger command and return the result.
    */
    string run(string_view command);

    string autoExec(StringList* history);

    string showWatches();

    /**
      Convert between string->integer and integer->string, taking into
      account the current base format.
    */
    int stringToValue(string_view stringval);

    /* Convenience methods to get/set bit(s) in an 8-bit register */
    static constexpr uInt8 set_bit(uInt8 input, uInt8 bit, bool on)
    {
      if(on)
        return U8(input | (1U << bit));
      else
        return U8(input & ~(1U << bit));
    }
    static constexpr void set_bits(uInt8 reg, BoolArray& bits)
    {
      bits.clear();
      for(uInt32 i = 0; i < 8; ++i)
      {
        if(reg & (1U<<(7-i)))
          bits.push_back(true);
        else
          bits.push_back(false);
      }
    }
    static constexpr uInt8 get_bits(const BoolArray& bits)
    {
      uInt8 result = 0x0;
      for(uInt32 i = 0; i < 8; ++i)
        if(bits[i])
          result |= (1U<<(7-i));
      return result;
    }

    /** Invert given input if it differs from its previous value */
    static string invIfChanged(int reg, int oldReg);

    /**
      This is used when we want the debugger from a class that can't
      receive the debugger object in any other way.

      It's basically a hack to prevent the need to pass debugger objects
      everywhere, but I feel it's better to place it here then in
      YaccParser (which technically isn't related to it at all).
    */
    static Debugger& debugger() { return *myStaticDebugger; }

    /** Convenience methods to access peek/poke from System */
    uInt8 peek(uInt16 addr, Device::AccessType flags = Device::NONE);
    uInt16 dpeek(uInt16 addr, Device::AccessType flags = Device::NONE);
    void poke(uInt16 addr, uInt8 value, Device::AccessType flags = Device::NONE);

    /** Convenience method to access the 6502 from System */
    M6502& m6502() const;

    /** These are now exposed so Expressions can use them. */
    int peekAsInt(int addr, Device::AccessType flags = Device::NONE);
    int dpeekAsInt(int addr, Device::AccessType flags = Device::NONE);
    Device::AccessType getAccessFlags(uInt16 addr) const;
    void setAccessFlags(uInt16 addr, Device::AccessType flags);
    Device::AccessCounter getAccessCounter(uInt16 addr) const;

    /**
      A copy of a ROM bank, which doesn't have to be mapped.  Changes of the
      flags stay in the copy.
    */
    struct BankView {
      // First address, without mirrors
      uInt16 start{0};
      ByteArray data;
      vector<Device::AccessType> flags;
      vector<Device::AccessCounter> counters;
    };

    /**
      Let peek(), dpeek() and the access methods above use a copy of a bank for
      its addresses, instead of what is mapped there.  Reading other addresses
      doesn't record anything while a bank is used.

      @param view  The bank to use, or nullopt to use the cart again
    */
    void setBankView(std::optional<BankView> view) { myBankView = std::move(view); }

    static uInt32 getBaseAddress(uInt32 addr, bool read);

    bool patchROM(uInt16 addr, uInt8 value);

    /**
      Answers whether the debugger can be exited.  Currently this only
      happens when no other dialogs are active.
    */
    bool canExit() const;

    /**
      Return (and possibly create) the bottom-most dialog of this container.
    */
    Dialog* baseDialog() override { return myDialog.get(); }

  private:
    /**
      Save state of each debugger subsystem and, by default, mark all
      pages as clean (ie, turn off the dirty flag).
    */
    void saveOldState(bool clearDirtyPages = true);

    /**
      Saves a rewind state with the given message.
    */
    void addState(string_view rewindMsg);

    /**
      Set initial state before entering the debugger.
    */
    void setStartState();

    /**
      Set final state before leaving the debugger.
    */
    void setQuitState();

    int step(bool save = true);
    int trace(uInt32 count = 1);
    void nextScanline(int lines);
    void nextFrame(int frames);
    uInt16 rewindStates(uInt16 numStates, string& message);
    uInt16 unwindStates(uInt16 numStates, string& message);

    void clearAllBreakPoints() const;

    void addReadTrap(uInt16 t) const;
    void addWriteTrap(uInt16 t) const;
    void addTrap(uInt16 t) const;
    void removeReadTrap(uInt16 t) const;
    void removeWriteTrap(uInt16 t) const;
    void removeTrap(uInt16 t) const;
    bool readTrap(uInt16 t) const;
    bool writeTrap(uInt16 t) const;
    void clearAllTraps() const;
    void log(string_view triggerMsg);

    // Set a bunch of RAM locations at once
    string setRAM(const IntArray& args);

    void reset();

    /**
      Re-derive mySize from the (just resized) window, clamped to the allowed
      bounds.  The dialog reads it back when it re-flows.
    */
    void updateSize();

    /**
      The minimum debugger window size: the font-based minimum, raised if
      necessary so the current dialog's fixed tab content is not clipped.
    */
    Common::Size dialogMinSize() const;

    void saveState(int state);
    void saveAllStates();
    void loadState(int state);
    void loadAllStates();

  private:
    // Non-owning, and null while detached: the debugger outlives the console
    // in the launcher, so these cannot be references (see detach())
    Console* myConsole{nullptr};
    System*  mySystem{nullptr};

    unique_ptr<DebuggerDialog> myDialog;

    unique_ptr<DebuggerParser> myParser;
    unique_ptr<CartDebug>      myCartDebug;
    unique_ptr<CpuDebug>       myCpuDebug;
    unique_ptr<RiotDebug>      myRiotDebug;
    unique_ptr<TIADebug>       myTiaDebug;

    static Debugger* myStaticDebugger;

    // Replaces a part of the cart's address space (see setBankView())
    std::optional<BankView> myBankView;

    FunctionMap myFunctions;
    FunctionDefMap myFunctionDefs;

    // Dimensions of the entire debugger window
    Common::Size mySize{FBMinimum::Width, FBMinimum::Height};

    // Live window-resize handling: throttle the re-flow, and settle once the
    // user stops dragging (see applyResize()/updateTime())
    uInt64 myLastResizeTime{0};
    int    mySettleCountdown{0};

    // The companion TIA window's DialogContainer.  Its secondary window/backend
    // is owned by the (single) FrameBuffer, not here.
    unique_ptr<TiaWindow> myTiaWindow;
    bool myTiaWindowOpen{false};
    // The companion drags independently of the debugger window, so it settles
    // on its own countdown, ticked by renderTiaWindow() (see resizeTiaWindow())
    int myTiaSettleCountdown{0};
    // Deferred open: the window is created on the first render *after* the
    // state has become DEBUGGER, so its createDisplay() doesn't run the
    // emulation-mode (phosphor) path against the live console
    bool myTiaWindowPending{false};

    // The memory-view window's DialogContainer.  Mirrors myTiaWindow/
    // myTiaWindowOpen/myTiaSettleCountdown/myTiaWindowPending above.
    unique_ptr<MemViewWindow> myMemViewWindow;
    bool myMemViewWindowOpen{false};
    int myMemViewSettleCountdown{0};
    bool myMemViewWindowPending{false};

    // Deferred exits: 'run' and 'exitRom' can run from a script, or from stacks that
    // still use the console after they return, so the request is acted on from
    // updateTime() once they unwind
    enum class PendingExit: uInt8 { None, Run, ExitRom };
    PendingExit myPendingExit{PendingExit::None};

    // Various builtin functions and operations
    struct BuiltinFunction {
      string name, defn, help;
    };
    struct PseudoRegister {
      string name, help;
    };
    static std::array<BuiltinFunction, 18> ourBuiltinFunctions;
    static std::array<PseudoRegister, 18> ourPseudoRegisters;

    bool myFirstLog{true};

  private:
    // Get the position of an address in the bank view, if it has one
    std::optional<size_t> bankViewIndex(uInt16 addr) const;
    // rewind/unwind n states
    uInt16 windStates(uInt16 numStates, bool unwind, string& message);
    // update the rewind/unwind button state
    void updateRewindbuttons(const RewindManager& r);

    // Following constructors and assignment operators not supported
    Debugger() = delete;
    Debugger(const Debugger&) = delete;
    Debugger(Debugger&&) = delete;
    Debugger& operator=(const Debugger&) = delete;
    Debugger& operator=(Debugger&&) = delete;
};

#endif  // DEBUGGER_HXX
