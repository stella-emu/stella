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

#include "Console.hxx"
#include "Event.hxx"
#include "EventHandler.hxx"
#include "FSNode.hxx"
#include "M6532.hxx"
#include "OSystem.hxx"
#include "System.hxx"
#include "CompuMate.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CompuMate::CompuMate(OSystem& osystem, const Console& console,
                     const Event& event, const System& system)
  : myOSystem{osystem},
    myConsole{console},
    myEvent{event},
    mySystem{system},
    myCassette(osystem, system)
{
  // These controller pointers will be retrieved by the Console, which will
  // also take ownership of them
  myLeftController  = std::make_unique<CMControl>(*this, Controller::Jack::Left, event, system);
  myRightController = std::make_unique<CMControl>(*this, Controller::Jack::Right, event, system);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::update()
{
  // Handle SWCHA changes - the following is modelled on code from z26
  auto& lp = static_cast<CMControl&>(myConsole.leftController());
  auto& rp = static_cast<CMControl&>(myConsole.rightController());

  using E  = Event::Type;
  using DP = Controller::DigitalPin;
  using AP = Controller::AnalogPin;

  // Release injected keys before the pins below are set, so the ROM never
  // sees them held for longer than requested
  if(myInjectedReleaseCycle && mySystem.cycles() >= myInjectedReleaseCycle)
  {
    for(const auto key: myInjectedKeys)
      if(key != E::NoType)
        myOSystem.eventHandler().handleEvent(key, false);
    myInjectedReleaseCycle = 0;
  }

  lp.setPin(AP::Five,  AnalogReadout::connectToGround());
  lp.setPin(AP::Nine,  AnalogReadout::connectToVcc());
  lp.setPin(DP::Six,   true);
  rp.setPin(AP::Five,  AnalogReadout::connectToVcc());
  rp.setPin(AP::Nine,  AnalogReadout::connectToGround());
  rp.setPin(DP::Six,   true);
  rp.setPin(DP::Three, true);
  rp.setPin(DP::Four,  true);

  if(myEvent.get(Event::CompuMateFunc))
    lp.setPin(AP::Five, AnalogReadout::connectToVcc());
  if(myEvent.get(Event::CompuMateShift))
    rp.setPin(AP::Nine, AnalogReadout::connectToVcc());

  // LUT for CompuMate keys; faster than manual if statements
  struct ColMap {
    E lp6, rp3, rp6, rp4;
    E shiftKey;  // key that mimics Shift+lp6 (sets RP.A9 high)
    E funcKey;   // key that mimics Func+rp4  (sets LP.A5 high)
  };

  /**
    Note that several CompuMate keys are mapped to actual keyboard keys
    for convenience, in addition to their normal mapping.  This mapping
    is done at a higher level; we just handle the CompuMate-specific
    events here:
                                             Actual key on real keyboard
      // CompuMateQuote        (Shift-0)  -> "
      // CompuMatePlus         (Shift-1)  -> + (Shift =)
      // CompuMateMinus        (Shift-2)  -> -
      // CompuMateSlash        (Shift-4)  -> /
      // CompuMateEquals       (Shift-5)  -> =
      // CompuMateQuestion     (Shift-6)  -> ?
      // CompuMateLeftBracket  (Shift-8)  -> [
      // CompuMateRightBracket (Shift-9)  -> ]
      // CompuMateBackspace (Ctrl-space)  -> Backspace
  */
  static constexpr std::array<ColMap, 10> columns {{
    { E::CompuMate7, E::CompuMateU, E::CompuMateJ, E::CompuMateM,
      E::NoType, E::NoType },
    { E::CompuMate6, E::CompuMateY, E::CompuMateH, E::CompuMateN,
      E::CompuMateQuestion, E::NoType },
    { E::CompuMate8, E::CompuMateI, E::CompuMateK, E::CompuMateComma,
      E::CompuMateLeftBracket, E::NoType },
    { E::CompuMate2, E::CompuMateW, E::CompuMateS, E::CompuMateX,
      E::CompuMateMinus, E::NoType },
    { E::CompuMate3, E::CompuMateE, E::CompuMateD, E::CompuMateC,
      E::NoType, E::NoType },
    { E::CompuMate0, E::CompuMateP, E::CompuMateEnter, E::CompuMateSpace,
      E::CompuMateQuote, E::CompuMateBackspace },
    { E::CompuMate9, E::CompuMateO, E::CompuMateL, E::CompuMatePeriod,
      E::CompuMateRightBracket, E::NoType },
    { E::CompuMate5, E::CompuMateT, E::CompuMateG, E::CompuMateB,
      E::CompuMateEquals, E::NoType },
    { E::CompuMate1, E::CompuMateQ, E::CompuMateA, E::CompuMateZ,
      E::CompuMatePlus, E::NoType },
    { E::CompuMate4, E::CompuMateR, E::CompuMateF, E::CompuMateV,
      E::CompuMateSlash, E::NoType },
  }};

  // myColumn is updated inside CartCM class
  const auto& col = columns[myColumn];

  if(col.lp6        != E::NoType && myEvent.get(col.lp6))
    lp.setPin(DP::Six,   false);
  if(col.rp3        != E::NoType && myEvent.get(col.rp3))
    rp.setPin(DP::Three, false);
  if(col.rp6        != E::NoType && myEvent.get(col.rp6))
    rp.setPin(DP::Six,   false);
  if(col.rp4        != E::NoType && myEvent.get(col.rp4))
    rp.setPin(DP::Four,  false);

  if(col.shiftKey != E::NoType && myEvent.get(col.shiftKey)) {
    rp.setPin(AP::Nine, AnalogReadout::connectToVcc());
    lp.setPin(DP::Six,  false);
  }
  if(col.funcKey  != E::NoType && myEvent.get(col.funcKey)) {
    lp.setPin(AP::Five, AnalogReadout::connectToVcc());
    rp.setPin(DP::Four, false);
  }

  // Returns true if any non-Enter character key is currently pressed
  const auto anyCharPressed = [&] -> bool {
    return std::ranges::any_of(columns, [&](const auto& cc) {
      return (cc.lp6     != E::NoType && myEvent.get(cc.lp6))
          || (cc.rp3     != E::NoType && myEvent.get(cc.rp3))
          || (cc.rp6     != E::NoType && cc.rp6 != E::CompuMateEnter && myEvent.get(cc.rp6))
          || (cc.rp4     != E::NoType && myEvent.get(cc.rp4))
          || (cc.shiftKey != E::NoType && myEvent.get(cc.shiftKey));
    });
  };

  // Detect Func+J (LOAD command).  On the text screen BASIC prints 'LOAD'
  // and waits for Enter, so the browser opens once J is released.  The music
  // and graphics screens read the tape at once and stop scanning the
  // keyboard, so update() won't see the release; open the browser now.
  // A pending injection is our own replayed Func+J, not a new command.
  if(!myLoadArm.seen && !myInjectedReleaseCycle &&
     myEvent.get(E::CompuMateFunc) && myEvent.get(E::CompuMateJ))
  {
    myLoadArm.seen = true;
    myLoadArm.bufLen = 1;  // LOAD is a single token
    myLoadArm.screen = screen();
    myLoadArm.waitingForRelease = myLoadArm.screen == Screen::Text;
    if(!myLoadArm.waitingForRelease)
      openLoadBrowser();
  }

  if(myLoadArm.seen)
  {
    if(myLoadArm.waitingForRelease && !myEvent.get(E::CompuMateJ))
    {
      myLoadArm.waitingForRelease = false;
      myLoadArm.prevAnyChar = false;
      openLoadBrowser();
    }

    // Only the text screen edits a command line that ends with Enter
    if(myLoadArm.screen == Screen::Text)
    {
      // Backspace removes the last token; if the buffer empties, load is cancelled
      const bool backspaceNow = myEvent.get(E::CompuMateBackspace) != 0;
      if(myLoadArm.seen && backspaceNow && !myLoadArm.prevBackspace && --myLoadArm.bufLen == 0)
        myLoadArm.seen = false;
      myLoadArm.prevBackspace = backspaceNow;

      // Track character keypresses to keep buffer length in sync with the ROM
      if(myLoadArm.seen && !myLoadArm.waitingForRelease)
      {
        const bool anyCharNow = anyCharPressed();
        if(anyCharNow && !myLoadArm.prevAnyChar)
          ++myLoadArm.bufLen;
        myLoadArm.prevAnyChar = anyCharNow;
      }

      const bool enterNow = myEvent.get(E::CompuMateEnter) != 0;
      if(enterNow && !myLoadArm.prevEnter && myLoadArm.seen)
        startCassetteLoad();
      myLoadArm.prevEnter = enterNow;
    }
  }

  // Detect Func+H (SAVE command); the screens behave as with LOAD
  if(!myCassette.isRecording())
  {
    if(!mySaveArm.seen && !myInjectedReleaseCycle &&
       myEvent.get(E::CompuMateFunc) && myEvent.get(E::CompuMateH))
    {
      mySaveArm.seen = true;
      mySaveArm.bufLen = 1;  // SAVE is a single token
      mySaveArm.screen = screen();
      mySaveArm.waitingForRelease = mySaveArm.screen == Screen::Text;
      if(!mySaveArm.waitingForRelease)
        openSaveBrowser();
    }

    if(mySaveArm.seen && mySaveArm.waitingForRelease && !myEvent.get(E::CompuMateH))
    {
      mySaveArm.waitingForRelease = false;
      mySaveArm.prevAnyChar = false;
      openSaveBrowser();
    }

    if(mySaveArm.screen == Screen::Text)
    {
      const bool backspaceNow = myEvent.get(E::CompuMateBackspace) != 0;
      if(mySaveArm.seen && backspaceNow && !mySaveArm.prevBackspace && --mySaveArm.bufLen == 0)
        mySaveArm.seen = false;
      mySaveArm.prevBackspace = backspaceNow;

      if(mySaveArm.seen && !mySaveArm.waitingForRelease)
      {
        const bool anyCharNow = anyCharPressed();
        if(anyCharNow && !mySaveArm.prevAnyChar)
          ++mySaveArm.bufLen;
        mySaveArm.prevAnyChar = anyCharNow;
      }

      const bool enterNow = myEvent.get(E::CompuMateEnter) != 0;
      if(enterNow && !mySaveArm.prevEnter && mySaveArm.seen)
        startCassetteSave();
      mySaveArm.prevEnter = enterNow;
    }
  }
  else
    myCassette.checkTimeout(mySystem.cycles());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::openLoadBrowser()
{
#ifdef GUI_SUPPORT
  myOSystem.eventHandler().openBrowserDialog("Load Cassette",
    browserStartPath(false),
    BrowserDialog::Mode::FileLoad,
    [this](bool ok, const FSNode& node) {
      if(ok)
        myPendingLoadPath = ourLastCassette = node;
      // leaveMenuMode() calls setState(), which clears all pending events;
      // any injected keys must therefore be set *after* the state transition
      myOSystem.eventHandler().leaveMenuMode();
      loadBrowserClosed(ok);
    },
    [](const FSNode& node) {
      return node.isDirectory() || node.hasExtension(".bin");
    });
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::loadBrowserClosed(bool ok)
{
#ifdef GUI_SUPPORT
  const bool textScreen = myLoadArm.screen == Screen::Text;
  if(!ok)
  {
    cancelCassetteLoad();
    // Erase 'LOAD' from the ROM screen
    if(textScreen)
      injectKeys(Event::CompuMateBackspace, Event::NoType, BACKSPACE_HOLD_CYCLES);
  }
  else if(!textScreen)
  {
    // The browser opened before the ROM saw Func+J, so press it again
    injectKeys(Event::CompuMateJ, Event::CompuMateFunc, FUNC_KEY_HOLD_CYCLES);
    startCassetteLoad();
  }
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::openSaveBrowser()
{
#ifdef GUI_SUPPORT
  myOSystem.eventHandler().openBrowserDialog("Save Cassette",
    browserStartPath(true),
    BrowserDialog::Mode::FileSave,
    [this](bool ok, const FSNode& node) {
      if(ok)
      {
        myCassette.setSavePath(node);
        ourLastCassette = node;
      }
      // As with LOAD: inject keys only after the state change
      myOSystem.eventHandler().leaveMenuMode();
      saveBrowserClosed(ok);
    },
    [](const FSNode& node) {
      return node.isDirectory() || node.hasExtension(".bin");
    });
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::saveBrowserClosed(bool ok)
{
#ifdef GUI_SUPPORT
  const bool textScreen = mySaveArm.screen == Screen::Text;
  if(!ok)
  {
    cancelCassetteSave();
    // Erase 'SAVE' from the ROM screen
    if(textScreen)
      injectKeys(Event::CompuMateBackspace, Event::NoType, BACKSPACE_HOLD_CYCLES);
  }
  else if(!textScreen)
  {
    // The browser opened before the ROM saw Func+H, so press it again
    injectKeys(Event::CompuMateH, Event::CompuMateFunc, FUNC_KEY_HOLD_CYCLES);
    startCassetteSave();
  }
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::injectKeys(Event::Type key, Event::Type modifier, uInt32 holdCycles)
{
  myInjectedKeys = {key, modifier};
  for(const auto k: myInjectedKeys)
    if(k != Event::NoType)
      myOSystem.eventHandler().handleEvent(k, true);
  myInjectedReleaseCycle = mySystem.cycles() + holdCycles;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string CompuMate::browserStartPath(bool directoryOnly) const
{
  // Reopen where a cassette was last chosen during this run
  if(ourLastCassette.exists())
    return directoryOnly ? ourLastCassette.getParent().getPath()
                         : ourLastCassette.getPath();
  if(const FSNode dir = ourLastCassette.getParent(); directoryOnly && dir.exists())
    return dir.getPath();
  return myOSystem.userDir().getPath();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
CompuMate::Screen CompuMate::screen() const
{
  return static_cast<Screen>(myConsole.riot().getRAM()[SCREEN_RAM_INDEX] & SCREEN_MASK);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::startCassetteLoad()
{
  myCassette.load(myPendingLoadPath, myConsole.timing());
  // Only begin playback if the load produced data; otherwise the
  // synthesised "Loading cassette" gauge would mask load()'s error message.
  if(myCassette.isLoaded())
    myCassette.startPlayback(mySystem.cycles());
  myLoadArm.reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void CompuMate::startCassetteSave()
{
  myCassette.startRecord(myConsole.timing(), mySaveArm.screen == Screen::Graphics);
  mySaveArm.reset();
}
