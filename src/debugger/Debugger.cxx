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

#include "Version.hxx"
#include "OSystem.hxx"
#include "FrameBuffer.hxx"
#include "EventHandler.hxx"
#include "FSNode.hxx"
#include "Settings.hxx"
#include "DebuggerDialog.hxx"
#include "TiaWindow.hxx"
#include "MemViewWindow.hxx"
#include "PromptWidget.hxx"
#include "DebuggerParser.hxx"
#include "StateManager.hxx"
#include "RewindManager.hxx"
#include "TimerManager.hxx"

#include "Console.hxx"
#include "System.hxx"
#include "M6502.hxx"
#include "Cart.hxx"

#include "CartDebug.hxx"
#include "CpuDebug.hxx"
#include "RiotDebug.hxx"
#include "TIADebug.hxx"

#include "TiaInfoWidget.hxx"
#include "EditTextWidget.hxx"

#include "RomWidget.hxx"
#include "Expression.hxx"
#include "YaccParser.hxx"

#include "TIA.hxx"
#include "Debugger.hxx"
#include "DispatchResult.hxx"

using Common::Base;

Debugger* Debugger::myStaticDebugger = nullptr;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Debugger::Debugger(OSystem& osystem, Console& console)
  : DialogContainer(osystem),
    myConsole{&console},
    mySystem{&console.system()}
{
  // Init parser
  myParser = std::make_unique<DebuggerParser>(*this, osystem.settings());

  // Create debugger subsystems
  myCpuDebug  = std::make_unique<CpuDebug>(*this, console);
  myCartDebug = std::make_unique<CartDebug>(*this, console, osystem);
  myRiotDebug = std::make_unique<RiotDebug>(*this, console);
  myTiaDebug  = std::make_unique<TIADebug>(*this, console);

  // Allow access to this object from any class
  // Technically this violates pure OO programming, but since I know
  // there will only be ever one instance of debugger in Stella,
  // I don't care :)
  myStaticDebugger = this;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Debugger::~Debugger()
{
  // The static accessor must not outlive the object it hands out.  Only clear
  // it if it still refers to us: on a new ROM the replacement debugger is
  // constructed (claiming the static) before the old one is destroyed
  if(myStaticDebugger == this)
    myStaticDebugger = nullptr;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::changeFont() const
{
  // Re-resolves the fonts and re-fonts every dialog in the application.  Our
  // own separate Dialogs (the disassembly settings and colour dialogs, the
  // RAM search box, the right-click menus) are reached because they register
  // with us, so nothing here has to name them
  myOSystem.refreshFonts();

  // A larger font can raise the content minimum past the window's current
  // size (dialogMinSize() reads the just-refreshed dialog, so this must
  // follow refreshFont()); grow the window to fit, same as the launcher
  myOSystem.frameBuffer().growWindowTo(dialogMinSize());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::Size Debugger::dialogMinSize() const
{
  // The dialog's layout tree answers this: it accounts for the debugger font,
  // the proportional TIA band and whatever the current ROM's tabs ask for.  A
  // floor of one pixel keeps a size a window can actually be given, for the
  // moment before the dialog exists
  if(myDialog != nullptr)
    return myDialog->minSize();

  return Common::Size(1, 1);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::initialize()
{
  mySize = myOSystem.settings().getSize("dbg.res");
  const Common::Size& d = myOSystem.frameBuffer().desktopSize(BufferType::Debugger);

  // Only a laid-out dialog knows the window minimum, so build at the saved size, then
  // clamp; the dialog reads mySize back when it next lays out, so nothing is rebuilt
  mySize.clamp(FBMinimum::Width, d.w, FBMinimum::Height, d.h);

  myDialog = std::make_unique<DebuggerDialog>(myOSystem, *this,
                                              mySize.w, mySize.h);

  const Common::Size minSize = dialogMinSize();
  mySize.clamp(minSize.w, d.w, minSize.h, d.h);

  myOSystem.settings().setValue("dbg.res", mySize);

  myCartDebug->setDebugWidget(myDialog->cartDebug());

  saveOldState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::updateControllers()
{
  myDialog->rebuildRiotTab();

  // As in initialize() and changeFont(): the minimum may now exceed our size
  const Common::Size minSize = dialogMinSize();
  auto& fb = myOSystem.frameBuffer();
  if(myOSystem.eventHandler().state() == EventHandlerState::DEBUGGER)
    fb.growWindowTo(minSize);
  else
  {
    const Common::Size& d = fb.desktopSize(BufferType::Debugger);
    mySize.clamp(minSize.w, d.w, minSize.h, d.h);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::detach()
{
  // The subsystems hold their own references to the console and its system,
  // and describe one ROM only; they are rebuilt with the next console
  myCpuDebug.reset();
  myCartDebug.reset();
  myRiotDebug.reset();
  myTiaDebug.reset();

  myConsole = nullptr;
  mySystem  = nullptr;

  // A pending companion-window open would otherwise fire later with no console
  myTiaWindowPending = false;
  myMemViewWindowPending = false;

  // An open companion window shows this console's state and its widgets point
  // into it, so it must not outlive the ROM
  closeTiaWindow();
  closeMemViewWindow();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBInitStatus Debugger::initializeVideo()
{
  auto& fb = myOSystem.frameBuffer();

  const FBInitStatus status = fb.createDisplay(
    string{STELLA_FULL_TITLE} + ": Debugger mode",
    BufferType::Debugger, mySize);

  // The debugger window may be resized, but not below its usable minimum
  // (which depends on the configured debugger font size)
  fb.setWindowMinSize(dialogMinSize());

  return status;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::updateSize()
{
  const auto& fb = myOSystem.frameBuffer();

  const uInt32 scale = fb.hidpiScaleFactor(window());
  const Common::Rect& r = FrameBuffer::imageRect(window());
  const Common::Size minSize = dialogMinSize();

  // Follow the window, even past the desktop it opened on (when dragged across
  // monitors); only the minimum applies
  mySize = Common::Size(std::max(r.w() / scale, minSize.w),
                        std::max(r.h() / scale, minSize.h));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::applyResize()
{
  // Throttle to roughly the display rate; see Launcher::applyResize
  const uInt64 INTERVAL =
      LiveResize::blocksMainLoop() ? 0 : 1000000 / 60;  // microseconds
  const uInt64 now = TimerManager::getTicks();
  if(now - myLastResizeTime < INTERVAL)
    return false;

  // Nothing to do unless a new size is pending
  if(!myOSystem.frameBuffer().applyLiveResize(window()))
    return false;

  myLastResizeTime = now;
  updateSize();
  relayout();
  mySettleCountdown = 15;  // ~frames of idle before the resize is settled
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::updateTime(uInt64 time)
{
  DialogContainer::updateTime(time);

  // The stack that asked to exit has unwound by now, so the console can
  // safely be torn down
  if(myPendingExit != PendingExit::None)
  {
    if(std::exchange(myPendingExit, PendingExit::None) == PendingExit::ExitRom)
      myOSystem.eventHandler().handleEvent(Event::ExitGame);
    else
    {
      myOSystem.eventHandler().leaveDebugMode();
      myOSystem.console().tia().clearPendingFrame();
    }
    return;
  }

  // Catch any size the event handler's throttle skipped (notably the final one), and
  // persist the settled size once idle
  auto& fb = myOSystem.frameBuffer();
  if(fb.applyLiveResize(window()))
  {
    updateSize();
    relayout();
    mySettleCountdown = 15;
  }
  // NOLINTNEXTLINE(bugprone-inc-dec-in-conditions)
  else if(mySettleCountdown > 0 && --mySettleCountdown == 0)
  {
    fb.resizeSettled();
    myOSystem.settings().setValue("dbg.res", mySize);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::start(string_view message, int address, bool read,
                     string_view toolTip)
{
  if(myOSystem.eventHandler().enterDebugMode())
  {
    myFirstLog = true;
    // This must be done *after* we enter debug mode,
    // so the message isn't erased

    string text{message};
    if(address > -1)
      text += cartDebug().getLabel(address, read, 4);
    myDialog->message().setText(text);
    myDialog->message().setToolTip(toolTip);
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::startWithFatalError(string_view message)
{
  if(myOSystem.eventHandler().enterDebugMode())
  {
    // This must be done *after* we enter debug mode,
    // so the dialog is properly shown
    myDialog->showFatalMessage(message);
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::quit()
{
  if(myOSystem.settings().getBool("dbg.autosave")
     && myDialog->prompt().isLoaded())
    myParser->run("save");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::exit(bool exitrom)
{
  // Deferred; see myPendingExit.  Exiting the ROM takes precedence.
  if(exitrom)
    myPendingExit = PendingExit::ExitRom;
  else if(myPendingExit == PendingExit::None)
    myPendingExit = PendingExit::Run;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Debugger::autoExec(StringList* history)
{
  string output;

  // Init builtins first, since the scripts can use them
  for(const auto& func: ourBuiltinFunctions)
  {
    auto expr = YaccParser::parse(func.defn);
    if(expr)
      addFunction(func.name, func.defn, std::move(expr), true);
    else
      cerr << std::format("ERROR in builtin function {}!\n", func.name);
  }

  // autoexec.script is always run
  const FSNode autoexec(myOSystem.baseDir().getPath() + "autoexec.script");
  output += std::format(
    "autoExec():\n{}\n",
    myParser->exec(autoexec, history)
  );

  // Also, "romname.script" if present. Per the documentation this lives in
  // the same directory as the ROM; fall back to the user directory (where
  // the 'save'/autosave commands write it) for backward compatibility.
  FSNode romname = myOSystem.romFile().getSiblingNode(".script");
  if(!romname.exists())
    romname = FSNode(myOSystem.userDir().getPath() +
                     myOSystem.romFile().getNameWithExt(".script"));
  output += std::format("{}\n", myParser->exec(romname, history));

  // Also, script specified via -dbg.script command line parameter
  const string scriptPath = myOSystem.settings().getString("dbg.script");
  if(!scriptPath.empty())
  {
    const FSNode script(scriptPath);
    output += std::format("{}\n", myParser->exec(script, history));
  }

  return output;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
BreakpointMap& Debugger::breakPoints() const
{
  return mySystem->m6502().breakPoints();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
TrapArray& Debugger::readTraps() const
{
  return mySystem->m6502().readTraps();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
TrapArray& Debugger::writeTraps() const
{
  return mySystem->m6502().writeTraps();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Debugger::run(string_view command)
{
  return myParser->run(command);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Debugger::invIfChanged(int reg, int oldReg)
{
  string ret;

  const bool changed = reg != oldReg;
  if(changed) ret += '\177';
  ret += Common::Base::toString(reg, Common::Base::Fmt::_16_2);
  if(changed) ret += '\177';

  return ret;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::reset()
{
  mySystem->reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
/* Element 0 of args is the address. The remaining elements are the data
   to poke, starting at the given address.
*/
string Debugger::setRAM(const IntArray& args)
{
  if(args.empty())
    return "no arguments provided";

  const size_t count = args.size(), written = count - 1;
  int address = args[0];
  for(auto i = 1UZ; i < count; ++i)
    mySystem->pokeOob(address++, args[i]);

  return std::format("changed {} {}", written,
    written == 1 ? "location" : "locations");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::saveState(int state)
{
  myOSystem.state().saveState(state);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::saveAllStates()
{
  myOSystem.state().rewindManager().saveAllStates();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::loadState(int state)
{
  // We're loading a new state, so we start with a clean slate
  mySystem->clearDirtyPages();
  myOSystem.state().loadState(state);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::loadAllStates()
{
  // We're loading new states, so we start with a clean slate
  mySystem->clearDirtyPages();
  myOSystem.state().rewindManager().loadAllStates();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Debugger::step(bool save)
{
  if(save)
    saveOldState();

  const uInt64 startCycle = mySystem->cycles();
  auto& tia = myOSystem.console().tia();

  tia.updateScanlineByStep();
  // A break at the current cycle (breakpoint at PC, or a trap hit by the
  // previous step) stops the first attempt before anything executes; the
  // second attempt gets past it
  if(mySystem->cycles() == startCycle)
    tia.updateScanlineByStep();
  tia.flushLineCache();

  if(save)
    addState("step");
  return I32(mySystem->cycles() - startCycle);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// trace is just like step, except it treats a subroutine call as one
// instruction.

// This implementation is not perfect: it just watches the program counter,
// instead of tracking (possibly) nested JSR/RTS pairs. In particular, it
// will fail for recursive subroutine calls. However, with 128 bytes of RAM
// to share between stack and variables, I doubt any 2600 games will ever
// use recursion...

int Debugger::trace(uInt32 count)
{
  saveOldState();

  const uInt64 startCycle = mySystem->cycles();

  for(uInt32 i = 0; i < count; ++i)
  {
    // 32 is the 6502 JSR instruction:
    if(mySystem->peekOob(myCpuDebug->pc()) == 32)
    {
      const uInt64 jsrCycle = mySystem->cycles();
      const int targetPC = myCpuDebug->pc() + 3; // return address

      // set temporary breakpoint at target PC (if not existing already)
      const uInt16 bank = myCartDebug->getBank(targetPC);
      const bool tempBreak = !checkBreakPoint(targetPC, bank);
      if(tempBreak)
      {
        // add temporary breakpoint and remove later
        setBreakPoint(targetPC, bank, BreakpointMap::ONE_SHOT);
      }

      mySystem->m6502().execute(11900000); // max. ~10 seconds
      // As in step(), a break at the current cycle blocks the first attempt
      if(mySystem->cycles() == jsrCycle)
        mySystem->m6502().execute(11900000);
      myOSystem.console().tia().flushLineCache();

      // Execution can stop before the temporary breakpoint is hit (even at
      // the return address, e.g. by a stack read trap); a stale one would
      // trigger later, outside of trace
      if(tempBreak)
        clearBreakPoint(targetPC, bank);

      // A breakpoint, trap or the time limit ended the subroutine early
      if(myCpuDebug->pc() != targetPC)
        break;
    }
    else
      step(false);
  }

  addState("trace");
  return I32(mySystem->cycles() - startCycle);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::setBreakPoint(uInt16 addr, uInt16 bank, uInt32 flags) const
{
  if(checkBreakPoint(addr, bank))
    return false;

  breakPoints().add(addr, bank, flags);
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::clearBreakPoint(uInt16 addr, uInt16 bank) const
{
  if(!checkBreakPoint(addr, bank))
    return false;

  breakPoints().erase(addr, bank);
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::checkBreakPoint(uInt16 addr, uInt16 bank) const
{
  return breakPoints().check(addr, bank);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::toggleBreakPoint(uInt16 addr, uInt16 bank) const
{
  if(checkBreakPoint(addr, bank))
    clearBreakPoint(addr, bank);
  else
    setBreakPoint(addr, bank);

  return breakPoints().check(addr, bank);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::addReadTrap(uInt16 t) const
{
  readTraps().initialize();
  readTraps().add(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::addWriteTrap(uInt16 t) const
{
  writeTraps().initialize();
  writeTraps().add(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::addTrap(uInt16 t) const
{
  addReadTrap(t);
  addWriteTrap(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::removeReadTrap(uInt16 t) const
{
  readTraps().initialize();
  readTraps().remove(t);
}

void Debugger::removeWriteTrap(uInt16 t) const
{
  writeTraps().initialize();
  writeTraps().remove(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::removeTrap(uInt16 t) const
{
  removeReadTrap(t);
  removeWriteTrap(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::readTrap(uInt16 t) const
{
  return readTraps().isInitialized() && readTraps().isSet(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::writeTrap(uInt16 t) const
{
  return writeTraps().isInitialized() && writeTraps().isSet(t);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::log(string_view triggerMsg)
{
  const int pc = myCpuDebug->pc();
  const auto romBanks = myCartDebug->romBankCount();

  if(myFirstLog)
  {
    string header = "Trigger:  Frame Scn Cy Pxl | PS       A  X  Y  SP | ";
    if(romBanks > 1)
      header += (romBanks > 9) ? "Bk/" : "B/";

    header += "Addr Code     Disasm";
    Logger::log(header);
    myFirstLog = false;
  }

  string msg;

  // Main CPU/timing line
  msg += std::format(
    "{:<10} {} {} {} {} | ",
    triggerMsg,
    Base::toString(myTiaDebug->frameCount(), Base::Fmt::_10_5),
    Base::toString(myTiaDebug->scanlines(), Base::Fmt::_10_3),
    Base::toString(myTiaDebug->clocksThisLine() / 3, Base::Fmt::_10_02),
    Base::toString(myTiaDebug->clocksThisLine() - 68, Base::Fmt::_10_3)
  );

  // Status flags
  msg += std::format(
    "{}{}-{}{}{}{}{} {:02X} {:02X} {:02X} {:02X} |",
    myCpuDebug->n() ? "N" : "n",
    myCpuDebug->v() ? "V" : "v",
    myCpuDebug->b() ? "B" : "b",
    myCpuDebug->d() ? "D" : "d",
    myCpuDebug->i() ? "I" : "i",
    myCpuDebug->z() ? "Z" : "z",
    myCpuDebug->c() ? "C" : "c",
    myCpuDebug->a(),
    myCpuDebug->x(),
    myCpuDebug->y(),
    myCpuDebug->sp()
  );

  // Bank info
  if(romBanks > 1)
  {
    const auto bank = myCartDebug->getBank(pc);
    msg += (romBanks > 9)
      ? Base::toString(bank, Base::Fmt::_10)
      : (" " + std::to_string(bank));
    msg += '/';
  }
  else
    msg += ' ';

  // First find the lines in the range, and determine the longest string
  const auto& disasm = myCartDebug->disassembly();
  const uInt16 start = U32(pc) & mySystem->addressMask();

  for(const auto& tag: disasm.list)
  {
    if((tag.address & mySystem->addressMask()) >= start)
    {
      const string pcStr = Base::hex4(pc);
      msg += std::format("{} {:<8} {}", pcStr, tag.bytes, tag.disasm.substr(0, 7));

      if(tag.disasm.size() > 8)
        msg += tag.disasm.substr(8);

      break;
    }
  }

  Logger::log(msg);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::optional<size_t> Debugger::bankViewIndex(uInt16 addr) const
{
  if(!myBankView)
    return std::nullopt;

  const uInt16 address = addr & mySystem->addressMask();
  if(address < myBankView->start || address - myBankView->start >= std::ssize(myBankView->data))
    return std::nullopt;

  return address - myBankView->start;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt8 Debugger::peek(uInt16 addr, Device::AccessType flags)
{
  if(const auto index = bankViewIndex(addr); myBankView && index)
  {
    myBankView->flags[*index] |= flags;
    return myBankView->data[*index];
  }
  return mySystem->peekOob(addr, myBankView ? Device::NONE : flags);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Debugger::dpeek(uInt16 addr, Device::AccessType flags)
{
  return U16(U32(peek(addr, flags)) | (U32(peek(U16(addr + 1), flags)) << 8U));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::poke(uInt16 addr, uInt8 value, Device::AccessType flags)
{
  mySystem->pokeOob(addr, value, flags);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
M6502& Debugger::m6502() const
{
  return mySystem->m6502();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Debugger::peekAsInt(int addr, Device::AccessType flags)
{
  return mySystem->peekOob(U16(addr), flags);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Debugger::dpeekAsInt(int addr, Device::AccessType flags)
{
  return U32(mySystem->peekOob(U16(addr), flags)) |
            (U32(mySystem->peekOob(U16(addr+1), flags)) << 8U);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessType Debugger::getAccessFlags(uInt16 addr) const
{
  if(const auto index = bankViewIndex(addr); myBankView && index)
    return myBankView->flags[*index];

  return mySystem->getAccessFlags(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::setAccessFlags(uInt16 addr, Device::AccessType flags)
{
  if(const auto index = bankViewIndex(addr); myBankView && index)
    myBankView->flags[*index] |= flags;
  else
    mySystem->setAccessFlags(addr, flags);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Device::AccessCounter Debugger::getAccessCounter(uInt16 addr) const
{
  if(const auto index = bankViewIndex(addr); myBankView && index)
    return myBankView->counters[*index];

  return mySystem->getAccessCounter(addr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 Debugger::getBaseAddress(uInt32 addr, bool read)
{
  if((addr & 0x1080U) == 0x0000) // (addr & 0b 0001 0000 1000 0000) == 0b 0000 0000 0000 0000
  {
    if(read)
      // ADDR_TIA read (%xxx0 xxxx 0xxx ????)
      return addr & 0x000fU; // 0b 0000 0000 0000 1111
    else
      // ADDR_TIA write (%xxx0 xxxx 0x?? ????)
      return addr & 0x003fU; // 0b 0000 0000 0011 1111
  }

  // ADDR_ZPRAM (%xxx0 xx0x 1??? ????)
  if((addr & 0x1280U) == 0x0080) // (addr & 0b 0001 0010 1000 0000) == 0b 0000 0000 1000 0000
    return addr & 0x00ffU; // 0b 0000 0000 1111 1111

  // ADDR_ROM
  if(addr & 0x1000U)
    return addr & 0x1fffU; // 0b 0001 1111 1111 1111

  // ADDR_IO read/write I/O registers (%xxx0 xx1x 1xxx x0??)
  if((addr & 0x1284U) == 0x0280) // (addr & 0b 0001 0010 1000 0100) == 0b 0000 0010 1000 0000
    return addr & 0x0283U; // 0b 0000 0010 1000 0011

  // ADDR_IO write timers (%xxx0 xx1x 1xx1 ?1??)
  if(!read && (addr & 0x1294U) == 0x0294) // (addr & 0b 0001 0010 1001 0100) == 0b 0000 0010 1001 0100
    return addr & 0x029fU; // 0b 0000 0010 1001 1111

  // ADDR_IO read timers (%xxx0 xx1x 1xxx ?1x0)
  if(read && (addr & 0x1285U) == 0x0284) // (addr & 0b 0001 0010 1000 0101) == 0b 0000 0010 1000 0100
    return addr & 0x028cU; // 0b 0000 0010 1000 1100

  // ADDR_IO read timer/PA7 interrupt (%xxx0 xx1x 1xxx x1x1)
  if(read && (addr & 0x1285U) == 0x0285) // (addr & 0b 0001 0010 1000 0101) == 0b 0000 0010 1000 0101
    return addr & 0x0285U; // 0b 0000 0010 1000 0101

  // ADDR_IO write PA7 edge control (%xxx0 xx1x 1xx0 x1??)
  if(!read && (addr & 0x1294U) == 0x0284) // (addr & 0b 0001 0010 1001 0100) == 0b 0000 0010 1000 0100
    return addr & 0x0287U; // 0b 0000 0010 1000 0111

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::nextScanline(int lines)
{
  const auto label = std::format("scanline + {}", lines);

  saveOldState();

  for(int i = 0; i < lines; ++i)
    myOSystem.console().tia().updateScanline();

  addState(label);
  myOSystem.console().tia().flushLineCache();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::nextFrame(int frames)
{
  string buf = std::format("frame + {}", frames);

  saveOldState();

  DispatchResult dispatchResult;
  auto& tia = myOSystem.console().tia();
  const auto& emuTiming = myOSystem.console().emulationTiming();

  while(frames)
  {
    do
      tia.update(dispatchResult, emuTiming.maxCyclesPerTimeslice());
    while(dispatchResult.getStatus() == DispatchResult::Status::debugger);

    --frames;
  }

  addState(buf);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::updateRewindbuttons(const RewindManager& r)
{
  myDialog->rewindButton().setEnabled(!r.atFirst());
  myDialog->unwindButton().setEnabled(!r.atLast());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Debugger::windStates(uInt16 numStates, bool unwind, string& message)
{
  RewindManager& r = myOSystem.state().rewindManager();

  saveOldState();

  const uInt64 startCycles = myOSystem.console().system().cycles();
  const uInt16 winds = r.windStates(numStates, unwind);
  message = r.getUnitString(myOSystem.console().system().cycles() - startCycles);

  updateRewindbuttons(r);
  return winds;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Debugger::rewindStates(uInt16 numStates, string& message)
{
  return windStates(numStates, false, message);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt16 Debugger::unwindStates(uInt16 numStates, string& message)
{
  return windStates(numStates, true, message);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::clearAllBreakPoints() const
{
  breakPoints().clear();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::clearAllTraps() const
{
  readTraps().clearAll();
  writeTraps().clearAll();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Debugger::showWatches()
{
  return myParser->showWatches();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int Debugger::stringToValue(string_view stringval)
{
  return myParser->decipherArg(stringval);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::patchROM(uInt16 addr, uInt8 value)
{
  return myConsole->cartridge().patch(addr, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::saveOldState(bool clearDirtyPages)
{
  if(clearDirtyPages)
    mySystem->clearDirtyPages();

  myCartDebug->saveOldState();
  myCpuDebug->saveOldState();
  myRiotDebug->saveOldState();
  myTiaDebug->saveOldState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::addState(string_view rewindMsg)
{
  // Add another rewind level to the Time Machine buffer
  RewindManager& r = myOSystem.state().rewindManager();
  r.addState(rewindMsg);
  updateRewindbuttons(r);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::setStartState()
{
  // Open the memory-view window if enabled; creation is deferred to
  // renderSecondaryWindow(), once the state is DEBUGGER
  // TODO: re-enable the TIA window once it is complete
  // if(myOSystem.settings().getBool("dbg.tiawindow"))
  //   myTiaWindowPending = true;
  if(myOSystem.settings().getBool("dbg.memview"))
    myMemViewWindowPending = true;

  myPendingExit = PendingExit::None;

  // Save initial state and add it to the rewind list (except when in currently rewinding)
  const RewindManager& r = myOSystem.state().rewindManager();
  // avoid invalidating future states when entering the debugger e.g. during rewind
  if(r.atLast() && (myOSystem.eventHandler().state() != EventHandlerState::TIMEMACHINE
     || myOSystem.state().mode() == StateManager::Mode::Off))
    addState("enter debugger");
  else
    updateRewindbuttons(r);

  // Set the 're-disassemble' flag, but don't do it until the next scheduled time
  myDialog->rom().invalidate(false);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::setQuitState()
{
  // Hide the TIA window (kept alive for a fast re-open).  The memory-view
  // window stays open, to show live effects while emulating.
  myTiaWindowPending = false;
  closeTiaWindow();

  myDialog->saveConfig();
  saveOldState();

  // execute one instruction on quit. If we're
  // sitting at a breakpoint/trap, this will get us past it.
  // Somehow this feels like a hack to me, but I don't know why
  mySystem->m6502().execute(1);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::toggleTiaWindow()
{
  if(myTiaWindowOpen)
    closeTiaWindow();
  else
    openTiaWindow();

  // Reopen it with the debugger only if the user left it open
  myOSystem.settings().setValue("dbg.tiawindow", myTiaWindowOpen);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::openTiaWindow()
{
  if(myTiaWindowOpen)
    return;

  applyTiaWindowMode();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::applyTiaWindowMode()
{
  if(myTiaWindow == nullptr)
    myTiaWindow = std::make_unique<TiaWindow>(myOSystem);

  // The FrameBuffer owns this window's backend; palette, fonts and TIASurface
  // are shared with the main window
  string title{STELLA_FULL_TITLE};
  title += ": TIA";
  const FBInitStatus status = myOSystem.frameBuffer().openSecondaryWindow(
    *myTiaWindow, title,
    BufferType::TiaWindow, myTiaWindow->size(), TiaWindow::minSize());

  myTiaWindowOpen = (status == FBInitStatus::Success);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::resizeTiaWindow(int width, int height)
{
  if(!myTiaWindowOpen)
    return;

  // The companion window resizes independently of the debugger's, and re-flows
  // and presents itself here rather than waiting for the next rendered frame
  // (during a modal resize loop there isn't one)
  auto& fb = myOSystem.frameBuffer();
  if(fb.resizeSecondaryWindow(*myTiaWindow, width, height))
  {
    fb.renderSecondaryWindow(*myTiaWindow, FrameBuffer::UpdateMode::RERENDER);

    // Restart the settle: applying the resize suspended vsync on the companion's
    // backend, and only settling puts it back
    myTiaSettleCountdown = 15;  // ~frames of idle before the resize is settled
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::rescaleTiaWindow()
{
  if(!myTiaWindowOpen)
    return;

  // Re-run the open path with the window still shown, so createDisplay() applies the
  // new factor; a resize applied to a hidden window does not survive being shown
  applyTiaWindowMode();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::closeTiaWindow()
{
  if(!myTiaWindowOpen)
    return;

  myOSystem.frameBuffer().closeSecondaryWindow(*myTiaWindow);
  myTiaWindowOpen = false;

  // Nothing left to tick the countdown, and re-opening restores vsync anyway
  // (createRenderer() ends any suspension), so don't leave one pending
  myTiaSettleCountdown = 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::renderTiaWindow()
{
  // Deferred open (now that the state is DEBUGGER, so createDisplay() doesn't
  // run the emulation-mode/phosphor path against the live console)
  if(myTiaWindowPending)
  {
    myTiaWindowPending = false;
    openTiaWindow();
  }

  if(!myTiaWindowOpen)
    return;

  auto& fb = myOSystem.frameBuffer();

  // Once the countdown reaches zero, run the settle pass.  Driven here rather
  // than from updateTime(): the companion is not the active overlay, so this is
  // its only per-frame tick
  if(myTiaSettleCountdown > 0)
  {
    --myTiaSettleCountdown;
    if(myTiaSettleCountdown == 0)
      fb.settleSecondaryWindow(*myTiaWindow);
  }

  // Render on demand: the companion is presented only when its dialog/widget is
  // dirty.  That covers user interaction (zoom/pan mark the widget dirty) and
  // the initial open (Dialog::open() marks it dirty); content changes from
  // stepping the emulation come in via invalidateTiaWindow().  When nothing is
  // dirty this neither redraws nor presents, so an idle companion is free.
  fb.renderSecondaryWindow(*myTiaWindow, FrameBuffer::UpdateMode::NONE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::invalidateTiaWindow()
{
  if(!myTiaWindowOpen)
    return;

  // loadConfig() cascades to TiaDisplayWidget::loadConfig(), which marks the
  // widget dirty so renderTiaWindow() redraws it next frame.  It only sets
  // dirty flags here; the actual draw is deferred (and scoped to the secondary
  // render target) by renderTiaWindow().
  myTiaWindow->baseDialog()->loadConfig();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// The memory-view window methods mirror the TIA window's above; see those
// for the rationale.
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::toggleMemViewWindow()
{
  if(myMemViewWindowOpen)
    closeMemViewWindow();
  else
    openMemViewWindow();

  // Reopen it with the debugger only if the user left it open
  myOSystem.settings().setValue("dbg.memview", myMemViewWindowOpen);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::openMemViewWindow()
{
  if(myMemViewWindowOpen)
    return;

  applyMemViewWindowMode();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::applyMemViewWindowMode()
{
  if(myMemViewWindow == nullptr)
    myMemViewWindow = std::make_unique<MemViewWindow>(myOSystem);

  string title{STELLA_FULL_TITLE};
  title += ": Memory View";
  const FBInitStatus status = myOSystem.frameBuffer().openSecondaryWindow(
    *myMemViewWindow, title,
    BufferType::MemViewWindow, myMemViewWindow->size(), myMemViewWindow->minSize());

  myMemViewWindowOpen = (status == FBInitStatus::Success);

  // The window opened at the minimum from before the saved settings were
  // applied; re-assert it for the applied settings
  if(myMemViewWindowOpen)
    myMemViewWindow->updateMinSize();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::resizeMemViewWindow(int width, int height)
{
  if(!myMemViewWindowOpen)
    return;

  if(myOSystem.frameBuffer().resizeSecondaryWindow(*myMemViewWindow, width, height))
  {
    myOSystem.frameBuffer().renderSecondaryWindow(
      *myMemViewWindow, FrameBuffer::UpdateMode::RERENDER);

    myMemViewSettleCountdown = 15;  // ~frames of idle before the resize is settled
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::rescaleMemViewWindow()
{
  if(!myMemViewWindowOpen)
    return;

  applyMemViewWindowMode();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::closeMemViewWindow()
{
  if(!myMemViewWindowOpen)
    return;

  myOSystem.frameBuffer().closeSecondaryWindow(*myMemViewWindow);
  myMemViewWindowOpen = false;
  myMemViewSettleCountdown = 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::renderMemViewWindow()
{
  // Deferred open (now that the state is DEBUGGER); see myMemViewWindowPending
  if(myMemViewWindowPending)
  {
    myMemViewWindowPending = false;
    openMemViewWindow();
  }

  if(!myMemViewWindowOpen)
    return;

  // NOLINTNEXTLINE(bugprone-inc-dec-in-conditions)
  if(myMemViewSettleCountdown > 0 && --myMemViewSettleCountdown == 0)
    myOSystem.frameBuffer().settleSecondaryWindow(*myMemViewWindow);

  // The live RAM/heatmap redraw is in MemViewWindowDialog::tick(), run by the
  // render below; it pauses while a popup is open on top
  myOSystem.frameBuffer().renderSecondaryWindow(
    *myMemViewWindow, FrameBuffer::UpdateMode::NONE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::renderSecondaryWindow()
{
  // Each render*Window() is a no-op unless its window is open or pending
  renderTiaWindow();
  renderMemViewWindow();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::rescaleSecondaryWindows()
{
  rescaleTiaWindow();
  rescaleMemViewWindow();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::addFunction(string_view name, string_view definition,
                           unique_ptr<Expression> exp, bool builtin)
{
  myFunctions.emplace(name, std::move(exp));
  myFunctionDefs.emplace(name, definition);

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::isBuiltinFunction(string_view name)
{
  return std::ranges::any_of(ourBuiltinFunctions,
      [&name](const auto& func) { return name == func.name; });
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::delFunction(string_view name)
{
  if(!myFunctions.contains(name))
    return false;

  // We never want to delete built-in functions
  if(isBuiltinFunction(name))
      return false;

  myFunctions.erase(string{name});    // TODO: heterogeneous erase fixed in C++26

  if(!myFunctionDefs.contains(name))
    return false;

  myFunctionDefs.erase(string{name}); // TODO: heterogeneous erase fixed in C++26
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const Expression& Debugger::getFunction(string_view name) const
{
  const auto& iter = myFunctions.find(name);
  return iter != myFunctions.end() ? *iter->second : EmptyExpression();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const string& Debugger::getFunctionDef(string_view name) const
{
  const auto& iter = myFunctionDefs.find(name);
  return iter != myFunctionDefs.end() ? iter->second : EmptyString();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Debugger::FunctionDefMap Debugger::getFunctionDefMap() const
{
  return myFunctionDefs;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string Debugger::builtinHelp()
{
  std::ostringstream buf;
  auto c_maxlen = 0UZ, i_maxlen = 0UZ;

  // Get column widths for aligned output (functions)
  for(const auto& func: ourBuiltinFunctions)
  {
    c_maxlen = std::max(func.name.size(), c_maxlen);
    i_maxlen = std::max(func.defn.size(), i_maxlen);
  }

  buf << std::setfill(' ') << "\nBuilt-in functions:\n";
  for(const auto& func: ourBuiltinFunctions)
  {
    buf << std::setw(I32(c_maxlen)) << std::left << func.name
        << std::setw(2) << " "
        << std::setw(I32(i_maxlen)) << std::left << func.defn
        << std::setw(2) << " "
        << func.help
        << '\n';
  }

  // Get column widths for aligned output (pseudo-registers)
  c_maxlen = 0;
  for(const auto& reg: ourPseudoRegisters)
    c_maxlen = std::max(reg.name.size(), c_maxlen);

  buf << "\nPseudo-registers:\n";
  for(const auto& reg: ourPseudoRegisters)
  {
    buf << std::setw(I32(c_maxlen)) << std::left << reg.name
        << std::setw(2) << " "
        << std::setw(I32(i_maxlen)) << std::left << reg.help
        << '\n';
  }

  return buf.str();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Debugger::getCompletions(string_view in, StringList& list,
                              int fuzziness) const
{
  using CompareFunction = std::function<bool(string_view, string_view)>;
  static const std::vector<CompareFunction> compare = {
    BSPF::startsWith, BSPF::startsWithIgnoreCase, BSPF::matchesCamelCase
  };
  fuzziness = BSPF::clamp(fuzziness, 0, I32(compare.size() - 1));

  // skip if filter equals "_" only
  if(!BSPF::equalsIgnoreCase(in, "_"))
  {
    for(const auto& iter: myFunctions)
    {
      const string_view l = iter.first;
      if(compare[fuzziness](l, in))
        list.emplace_back(l);
    }

    for(const auto& reg: ourPseudoRegisters)
      if(compare[fuzziness](reg.name, in))
        list.emplace_back(reg.name);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool Debugger::canExit() const
{
  return baseDialogIsActive();
}

// NOLINTBEGIN(bugprone-throwing-static-initialization)
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::array<Debugger::BuiltinFunction, 18> Debugger::ourBuiltinFunctions = { {
  // left joystick:
  { "_joy0Left",    "!(*SWCHA & $40)", "Left joystick moved left" },
  { "_joy0Right",   "!(*SWCHA & $80)", "Left joystick moved right" },
  { "_joy0Up",      "!(*SWCHA & $10)", "Left joystick moved up" },
  { "_joy0Down",    "!(*SWCHA & $20)", "Left joystick moved down" },
  { "_joy0Fire",    "!(*INPT4 & $80)", "Left joystick fire button pressed" },

  // right joystick:
  { "_joy1Left",    "!(*SWCHA & $04)", "Right joystick moved left" },
  { "_joy1Right",   "!(*SWCHA & $08)", "Right joystick moved right" },
  { "_joy1Up",      "!(*SWCHA & $01)", "Right joystick moved up" },
  { "_joy1Down",    "!(*SWCHA & $02)", "Right joystick moved down" },
  { "_joy1Fire",    "!(*INPT5 & $80)", "Right joystick fire button pressed" },

  // console switches:
  { "_select",    "!(*SWCHB & $02)",  "Game Select pressed" },
  { "_reset",     "!(*SWCHB & $01)",  "Game Reset pressed" },
  { "_color",     "*SWCHB & $08",     "Color/BW set to Color" },
  { "_bw",        "!(*SWCHB & $08)",  "Color/BW set to BW" },
  { "_diff0B",    "!(*SWCHB & $40)",  "Left diff. set to B (easy)" },
  { "_diff0A",    "*SWCHB & $40",     "Left diff. set to A (hard)" },
  { "_diff1B",    "!(*SWCHB & $80)",  "Right diff. set to B (easy)" },
  { "_diff1A",    "*SWCHB & $80",     "Right diff. set to A (hard)" }
} };

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// Names are defined here, but processed in YaccParser
std::array<Debugger::PseudoRegister, 18> Debugger::ourPseudoRegisters = {{
// Debugger::PseudoRegister Debugger::ourPseudoRegisters[NUM_PSEUDO_REGS] = {
  { "_bank",          "Currently selected bank" },
  { "_cClocks",       "Color clocks on current scanline" },
  { "_cyclesHi",      "Higher 32 bits of number of cycles since emulation started" },
  { "_cyclesLo",      "Lower 32 bits of number of cycles since emulation started" },
  { "_fCount",        "Number of frames since emulation started" },
  { "_fCycles",       "Number of cycles since frame started" },
  { "_fTimReadCycles","Number of cycles used by timer reads since frame started" },
  { "_fWsyncCycles",  "Number of cycles skipped by WSYNC since frame started" },
  { "_iCycles",       "Number of cycles of last instruction" },
  { "_inTim",         "Curent INTIM value" },
  { "_scan",          "Current scanline count" },
  { "_scanEnd",       "Scanline count at end of last frame" },
  { "_sCycles",       "Number of cycles in current scanline" },
  { "_timInt",        "Current TIMINT value" },
  { "_timWrapRead",   "Timer read wrapped on this cycle" },
  { "_timWrapWrite",  "Timer write wrapped on this cycle" },
  { "_vBlank",        "Whether vertical blank is enabled (1 or 0)" },
  { "_vSync",         "Whether vertical sync is enabled (1 or 0)" }
  // CPU address access functions:
  /*{ "_lastRead", "last CPU read address" },
  { "_lastWrite", "last CPU write address" },
  { "__lastBaseRead", "last CPU read base address" },
  { "__lastBaseWrite", "last CPU write base address" }*/
} };
// NOLINTEND(bugprone-throwing-static-initialization)
