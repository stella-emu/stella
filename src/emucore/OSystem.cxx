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

#include <random>

#include "bspf.hxx"
#include "Logger.hxx"

#include "MediaFactory.hxx"
#include "Sound.hxx"

#ifdef CHEATCODE_SUPPORT
  #include "CheatManager.hxx"
#endif
#ifdef DEBUGGER_SUPPORT
  #include "Debugger.hxx"
#endif
#ifdef GUI_SUPPORT
  #include "BrowserDialog.hxx"
  #include "MessageBox.hxx"
  #include "OverlayMenu.hxx"
  #include "Launcher.hxx"
  #include "TimeMachine.hxx"
#endif

#include "AsciiFold.hxx"
#include "FSNode.hxx"
#include "MD5.hxx"
#include "Cart.hxx"
#include "CartCreator.hxx"
#include "CartDetector.hxx"
#include "FrameBuffer.hxx"
#include "TIASurface.hxx"
#include "TIAConstants.hxx"
#include "Settings.hxx"
#include "PropsSet.hxx"
#include "EventHandler.hxx"
#include "PNGLibrary.hxx"
#include "JPGLibrary.hxx"
#include "Console.hxx"
#include "Random.hxx"
#include "StateManager.hxx"
#include "TimerManager.hxx"
#ifdef GUI_SUPPORT
  #include "HighScoresManager.hxx"
  #include "FontManager.hxx"
  #include "UpdateChecker.hxx"
#endif
#include "Version.hxx"
#include "TIA.hxx"
#include "RawStream.hxx"
#include "DispatchResult.hxx"
#include "EmulationWorker.hxx"
#include "AudioSettings.hxx"
#include "M6532.hxx"

#include "OSystem.hxx"

using namespace std::chrono;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
OSystem::OSystem()
{
  // Get built-in features
  #ifdef SOUND_SUPPORT
    myFeatures += "Sound ";
  #endif
  #ifdef JOYSTICK_SUPPORT
    myFeatures += "Joystick ";
  #endif
  #ifdef DEBUGGER_SUPPORT
    myFeatures += "Debugger ";
  #endif
  #ifdef CHEATCODE_SUPPORT
    myFeatures += "Cheats ";
  #endif
  #ifdef IMAGE_SUPPORT
    myFeatures += "Images ";
  #endif
  #ifdef ZIP_SUPPORT
    myFeatures += "ZIP";
  #endif

  // Get build info
  myBuildInfo = std::format("Build {}, using {} [{}]",
    STELLA_BUILD, MediaFactory::backendName(), BSPF::ARCH);

  mySettings = MediaFactory::createSettings();

  myPropSet = std::make_unique<PropertiesSet>();

  Logger::instance().setLogParameters(Logger::Level::MAX, false);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
OSystem::~OSystem()
{
#ifdef GUI_SUPPORT
  // BrowserDialog/MessageBox are special dialogs that are statically
  // allocated.  So we need to make sure that they are destroyed in the
  // normal d'tor chain; not at the very end of program exit, when some
  // objects they require have already been destroyed
  BrowserDialog::hide();
  GUI::MessageBox::hide();
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystem::initialize(const Settings::Options& options)
{
  loadConfig(options);

  Logger::debug("Creating the OSystem ...");

  Logger::info(std::format(
    "Stella {}\n"
    "  Features: {}\n"
    "  {}\n\n"
    "Base directory:     '{}'\n"
    "State directory:    '{}'\n"
    "NVRam directory:    '{}'\n"
    "Persistence:        '{}'\n"
#ifdef CHEATCODE_SUPPORT
    "Cheat file:         '{}'\n"
#endif
    "Palette file:       '{}'\n",
    STELLA_VERSION,
    myFeatures,
    myBuildInfo,
    AsciiFold::toAscii(baseDir().getShortPath()),
    AsciiFold::toAscii(stateDir().getShortPath()),
    AsciiFold::toAscii(nvramDir().getShortPath()),
    AsciiFold::toAscii(describePersistence()),
#ifdef CHEATCODE_SUPPORT
    AsciiFold::toAscii(cheatFile().getShortPath()),
#endif
    AsciiFold::toAscii(paletteFile().getShortPath())));

#ifdef GUI_SUPPORT
  // The fonts come first, since the framebuffer sizes itself from the
  // dialog font.  Nothing here touches the video hardware
  myFontManager = std::make_unique<FontManager>(settings());
#endif

  // NOTE: The framebuffer MUST be created before any other object!!!
  // Get relevant information about the video hardware
  // This must be done before any graphics context is created, since
  // it may be needed to initialize the size of graphical objects
  try
  {
    myFrameBuffer = std::make_unique<FrameBuffer>(*this);
    myFrameBuffer->initialize();
  }
  catch(const std::runtime_error& e)
  {
    Logger::error(e.what());
    return false;
  }

  // Create the event handler for the system
  myEventHandler = MediaFactory::createEventHandler(*this);
  myEventHandler->initialize();

  myStateManager = std::make_unique<StateManager>(*this);

  myAudioSettings = std::make_unique<AudioSettings>(*mySettings);

  // Create the sound object; the sound subsystem isn't actually
  // opened until needed, so this is non-blocking (on those systems
  // that only have a single sound device (no hardware mixing))
  createSound();

  // Create random number generator
  const int seed = mySettings->getInt("seed");
  myRandom = std::make_unique<Random>(seed ? seed : U32(TimerManager::getTicks()));

#ifdef CHEATCODE_SUPPORT
  myCheatManager = std::make_unique<CheatManager>(*this);
  myCheatManager->loadCheatDatabase();
#endif

#ifdef GUI_SUPPORT
  // Create various subsystems (menu and launcher GUI objects, etc)
  myHighScoresManager = std::make_unique<HighScoresManager>(*this);
  myUpdateChecker = std::make_unique<UpdateChecker>(settings());
  myOverlayMenu = std::make_unique<OverlayMenu>(*this);
  myTimeMachine = std::make_unique<TimeMachine>(*this);
  myLauncher = std::make_unique<Launcher>(*this);

  myHighScoresManager->setRepository(getHighscoreRepository());
#endif

#ifdef IMAGE_SUPPORT
  // Create PNG handler
  myPNGLib = std::make_unique<PNGLibrary>(*this);
  // Create JPG handler
  myJPGLib = std::make_unique<JPGLibrary>(*this);
#endif

  // With a real AtariVox chosen and no port set, use the first port found
  if(mySettings->getString("avoxmode") == "device" &&
     mySettings->getString("avoxport").empty())
  {
    const StringList ports = MediaFactory::createSerialPort()->portNames();

    if(!ports.empty())
      mySettings->setValue("avoxport", ports[0]);
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::loadConfig(const Settings::Options& options)
{
  // Get base directory and config file from derived class
  // It will decide whether it can override its default location
  string baseDir, homeDir;
  getBaseDirectories(baseDir, homeDir,
                     ourOverrideBaseDirWithApp, ourOverrideBaseDir);

  // Get fully-qualified pathnames, and make directories when needed
  myBaseDir = FSNode(baseDir);
  if(!myBaseDir.isDirectory())
    myBaseDir.makeDir();

  myHomeDir = FSNode(homeDir);
  if(!myHomeDir.isDirectory())
    myHomeDir.makeDir();

  initPersistence(myBaseDir);

  mySettings->setRepository(getSettingsRepository());
  myPropSet->setRepository(getPropertyRepository());

  mySettings->load(options);

  // userDir is NOT affected by '-baseDir'and '-basedirinapp' params
  string userDir = mySettings->getString("userdir");
  if(userDir.empty())
    userDir = homeDir;
  myUserDir = FSNode(userDir);
  if(!myUserDir.isDirectory())
    myUserDir.makeDir();

  Logger::instance().setLogParameters(mySettings->getInt("loglevel"),
                                      mySettings->getBool("logtoconsole"));
  Logger::debug("Loading config options ...");

  // Get updated paths for all configuration files
  setConfigPaths();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::saveConfig()
{
  // Ask all subsystems to save their settings
  if(myFrameBuffer && mySettings)
    myFrameBuffer->saveConfig(settings());

  if(mySettings)
  {
    Logger::debug("Saving config options ...");
    mySettings->save();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::setConfigPaths()
{
  // Make sure all required directories actually exist
  const auto buildDirIfRequired = [](FSNode& path,
                                     const FSNode& initialPath,
                                     string_view pathToAppend = {})
  {
    path = initialPath;
    if(!pathToAppend.empty())
      path /= pathToAppend;
    if(!path.isDirectory())
      path.makeDir();
  };

  buildDirIfRequired(myNVRamDir, myBaseDir, "nvram");
#ifdef DEBUGGER_SUPPORT
  buildDirIfRequired(myCfgDir, myBaseDir, "cfg");
#endif

  myCheatFile = myBaseDir;  myCheatFile /= "stella.cht";
  myPaletteFile = myBaseDir;  myPaletteFile /= "stella.pal";
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const FSNode& OSystem::stateDir()
{
  if(mySettings->getBool("statewithrom") && myRomFile.isFile())
    myStateDir = myRomFile.getParent();
  else
    myStateDir = configuredStateDir();
  if(!myStateDir.isDirectory())
    myStateDir.makeDir();

  return myStateDir;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FSNode OSystem::configuredStateDir() const
{
  const string_view sDir = mySettings->getString("statedir");
  return sDir.empty() ? defaultStateDir() : FSNode(sDir);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FSNode OSystem::defaultStateDir() const
{
  FSNode node = myBaseDir;
  node /= "state";
  return node;
}

#ifdef IMAGE_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const FSNode& OSystem::snapshotSaveDir()
{
  const string_view ssSaveDir = mySettings->getString("snapsavedir");
  if(ssSaveDir.empty())
    mySnapshotSaveDir = userDir();
  else
    mySnapshotSaveDir = FSNode(ssSaveDir);
  if(!mySnapshotSaveDir.isDirectory())
    mySnapshotSaveDir.makeDir();

  return mySnapshotSaveDir;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const FSNode& OSystem::snapshotLoadDir()
{
  const string_view ssLoadDir = mySettings->getString("snaploaddir");
  if(ssLoadDir.empty())
    mySnapshotLoadDir = userDir();
  else
    mySnapshotLoadDir = FSNode(ssLoadDir);
  if(!mySnapshotLoadDir.isDirectory())
    mySnapshotLoadDir.makeDir();

  return mySnapshotLoadDir;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const FSNode& OSystem::bezelDir()
{
  const string_view bezelDir = mySettings->getString("bezel.dir");
  if(bezelDir.empty())
    myBezelDir = userDir();
  else
    myBezelDir = FSNode(bezelDir);
  if(!myBezelDir.isDirectory())
    myBezelDir.makeDir();

  return myBezelDir;
}
#endif  // IMAGE_SUPPORT

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::setUserDir(string_view path)
{
  mySettings->setValue("userdir", path);

  myUserDir = FSNode(path);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string OSystem::manualURL(string_view anchor)
{
  // Manual page holding each context-help anchor; any other is in index.html
  static constexpr auto PAGES = std::to_array<std::pair<string_view, string_view>>({
    { "CommandMenu",             "getting-started"  },
    { "Hotkeys",                 "hotkeys"          },
    { "Options",                 "options"          },
    { "BasicSettings",           "options"          },
    { "VideoAudio",              "options"          },
    { "VideoAudioDisplay",       "options"          },
    { "VideoAudioPalettes",      "options"          },
    { "VideoAudioEffects",       "options"          },
    { "VideoAudioBezels",        "options"          },
    { "VideoAudioAudio",         "options"          },
    { "Emulation",               "options"          },
    { "UserInterface",           "options"          },
    { "Snapshots",               "options"          },
    { "Remapping",               "options"          },
    { "Combo",                   "options"          },
    { "DevicesPorts",            "options"          },
    { "Mouse",                   "options"          },
    { "ROMInfo",                 "options"          },
    { "PowerOn",                 "options"          },
    { "ROMAudit",                "options"          },
    { "Debugger",                "options"          },
    { "DeveloperEmulator",       "options"          },
    { "DeveloperTIA",            "options"          },
    { "DeveloperVideo",          "options"          },
    { "DeveloperTimeMachine",    "options"          },
    { "DeveloperDebugger",       "options"          },
    { "TimeMachine",             "features"         },
    { "HighScores",              "features"         },
    { "Cheats",                  "features"         },
    { "Logs",                    "features"         },
    { "Properties",              "properties"       },
    { "EmulationProps",          "properties"       },
    { "ConsoleProps",            "properties"       },
    { "ControllerProps",         "properties"       },
    { "Quadtari",                "properties"       },
    { "CartridgeProps",          "properties"       },
    { "HighScoreProps",          "properties"       },
    { "HowToDebugger",           "debugger"         },
    { "GlobalButtons",           "debugger"         },
    { "PromptTab",               "debugger-prompt"  },
    { "TIATab",                  "debugger-widgets" },
    { "IOTab",                   "debugger-widgets" },
    { "AudioTab",                "debugger-widgets" },
    { "TIADisplay",              "debugger-widgets" },
    { "TIAInfo",                 "debugger-widgets" },
    { "TIAZoom",                 "debugger-widgets" },
    { "CPURegisters",            "debugger-widgets" },
    { "DataOpButtons",           "debugger-widgets" },
    { "M6532",                   "debugger-widgets" },
    { "M6532Search",             "debugger-widgets" },
    { "Disassembly",             "debugger-widgets" },
    { "DisassemblySettings",     "debugger-widgets" },
    { "DisassemblyColors",       "debugger-widgets" },
    { "BankswitchInformation",   "debugger-widgets" },
    { "CartridgeRAMInformation", "debugger-widgets" },
    { "MemoryView",              "debugger-widgets" },
  });

  // NOLINTNEXTLINE(readability-qualified-auto)
  const auto it = std::ranges::find(PAGES, anchor, &decltype(PAGES)::value_type::first);
  const string_view page = it != PAGES.end() ? it->second : "index";

  return std::format("{}{}.html#{}", MANUAL_URL, page, anchor);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystem::openURL(string_view url)
{
  return MediaFactory::openURL(string{url});
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystem::checkUserPalette(bool outputError) const
{
  // A fresh node, since the file may have been added while running
  if(!FSNode(paletteFile().getPath()).isFile())
    return false;

  try
  {
    ByteArray palette;
    const size_t size = paletteFile().read(palette);

    // Make sure the contains enough data for the NTSC, PAL and SECAM palettes
    // This means 128 colours each for NTSC and PAL, at 3 bytes per pixel
    // and 8 colours for SECAM at 3 bytes per pixel
    if(size != 128 * 3 * 2 + 8 * 3)
    {
      if(outputError)
        cerr << "ERROR: invalid palette file " << paletteFile() << '\n';

      return false;
    }
  }
  catch(...)
  {
    return false;
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBInitStatus OSystem::createFrameBuffer()
{
  // Re-initialize the framebuffer to current settings
  FBInitStatus fbstatus = FBInitStatus::FailComplete;
  switch(myEventHandler->state())
  {
  #ifdef GUI_SUPPORT
    case EventHandlerState::LAUNCHER:
      if(fbstatus = myLauncher->initializeVideo(); fbstatus != FBInitStatus::Success)
        return fbstatus;
      break;
  #endif

  #ifdef DEBUGGER_SUPPORT
    case EventHandlerState::DEBUGGER:
      if(fbstatus = myDebugger->initializeVideo(); fbstatus != FBInitStatus::Success)
        return fbstatus;
      break;
  #endif

    default:
      // Console states from which a video rebuild can be triggered: emulation,
      // pause, playback, time machine, and the Options/Command menus (both
      // expose video settings). hasConsole() is a defensive guard; no other
      // state reaches here.
      if(hasConsole())
      {
        if(fbstatus = myConsole->initializeVideo(); fbstatus != FBInitStatus::Success)
          return fbstatus;
      }
      else
        Logger::error("ERROR: No console in createFrameBuffer()");
      break;
  }
  return fbstatus;
}

#ifdef GUI_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::refreshFonts()
{
  // Re-resolve every role; the font objects are mutated in place, so nothing
  // holding a font reference has to be told about the new descriptor
  myFontManager->loadConfig(settings());

  // ...but every dialog's CACHED font-derived state (widget metrics, layout)
  // is now stale, and each container knows only about its own dialogs
  myLauncher->refreshFont();
  myOverlayMenu->refreshFont();
  myTimeMachine->refreshFont();
#ifdef DEBUGGER_SUPPORT
  // Only exists once a console has been created
  if(myDebugger)
    myDebugger->refreshFont();
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::relayoutDialogs()
{
  myLauncher->relayout();
  myOverlayMenu->relayout();
  myTimeMachine->relayout();
#ifdef DEBUGGER_SUPPORT
  // Only exists once a console has been created
  if(myDebugger)
    myDebugger->relayout();
#endif
}
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::createSound()
{
  if(!mySound)
    mySound = MediaFactory::createAudio(*this, *myAudioSettings);
#ifndef SOUND_SUPPORT
  myAudioSettings->setEnabled(false);
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string OSystem::createConsole(const FSNode& rom, string_view md5sum, bool newrom)
{
  bool showmessage = false;

  // If same ROM has been given, we reload the current one (assuming one exists)
  if(!newrom && rom == myRomFile)
  {
    showmessage = true;  // we show a message if a ROM is being reloaded
  }
  else
  {
    myRomFile = rom;
    myRomMD5  = md5sum;

    // Each time a new console is loaded, we simulate a cart removal
    // Some carts need knowledge of this, as they behave differently
    // based on how many power-cycles they've been through since plugged in
    mySettings->setValue("romloadcount", -1); // we move to the next game initially
  }

  // Seed the default phosphor blend from the current global 'tv.phosblend',
  // so a ROM whose 'Display.PPBlend' is unset inherits it when its properties
  // are loaded below
  Properties::setDefault(PropType::Display_PPBlend,
                         mySettings->getString(PhosphorHandler::SETTING_BLEND));

  // Create an instance of the 2600 game console
  myEventHandler->handleConsoleStartupEvents();

  // One raw stream for the whole run; it must exist before the framebuffer
  // is created, since that is when the palette is set
  if(!myRawStream && !mySettings->getString("rawstream").empty())
  {
    myRawStream = std::make_unique<RawStream>(mySettings->getString("rawstream"));
    if(!myRawStream->isOpen())
      myRawStream.reset();
  }

  try
  {
    // Build the replacement console before tearing down the current one, so a ROM that
    // fails to load (by throwing or returning null) leaves the running session intact
    auto newConsole = openConsole(myRomFile, myRomMD5);
    if(newConsole)
    {
      closeConsole();
      myConsole = std::move(newConsole);
    }
  }
  catch(const std::runtime_error& e)
  {
    const string err = std::format("ERROR: {}", e.what());
    Logger::error(err);
    return err;
  }

  if(myConsole)
  {
  #ifdef DEBUGGER_SUPPORT
  #ifdef GUI_SUPPORT
    // Drop dialogs cached from the outgoing debugger before it's replaced below
    // Otherwise we can get a segfault in certain situations
    BrowserDialog::hide();
    GUI::MessageBox::hide();
  #endif
    myDebugger = std::make_unique<Debugger>(*this, *myConsole);
    myDebugger->initialize();
    myConsole->attachDebugger(*myDebugger);
  #endif
  #ifdef CHEATCODE_SUPPORT
    myCheatManager->loadCheats(myRomMD5);
  #endif
    myEventHandler->reset(EventHandlerState::EMULATION);
    myEventHandler->setMouseControllerMode(mySettings->getString("usemouse"));
    if(createFrameBuffer() != FBInitStatus::Success)  // Takes care of initializeVideo()
    {
      Logger::error("ERROR: Couldn't create framebuffer for console");
      myEventHandler->reset(EventHandlerState::LAUNCHER);
      return "ERROR: Couldn't create framebuffer for console";
    }
    // A new ROM always starts with sound, even when coming from the debugger
    mySound->mute(false);
    myConsole->initializeAudio();

    if(myRawStream)
    {
      myRawStream->setRom(myRomFile.getName(), myRomMD5);
      myConsole->tia().setRawStream(myRawStream.get());
    }

    const string saveOnExit = settings().getString("saveonexit");
    const bool devSettings = settings().getBool("dev.settings");
    const bool activeTM = settings().getBool(
      devSettings ? "dev.timemachine" : "plr.timemachine");

    if (saveOnExit == "all" && activeTM)
      myEventHandler->handleEvent(Event::LoadAllStates);

    if(showmessage)
    {
      const string& id = myConsole->cartridge().multiCartID();
      if(id.empty())
        myFrameBuffer->showTextMessage("New console created");
      else
        myFrameBuffer->showTextMessage("Multicart " +
          myConsole->cartridge().detectedType() + ", loading ROM" + id);
    }
    const FSNode propsFile = myRomFile.getSiblingNode(".pro");
    string info = std::format("Game console created:\n  ROM file: {}\n",
      myRomFile.getShortPath());
    if(propsFile.exists())
      info += std::format("  PRO file: {}\n", propsFile.getShortPath());
    info += '\n';
    info += getROMInfo(*myConsole);
    Logger::info(info);

    myFrameBuffer->setCursorState();

    myEventHandler->handleConsoleStartupEvents();
    myConsole->riot().update();

  #ifdef DEBUGGER_SUPPORT
    if(mySettings->getBool("debug"))
      myEventHandler->enterDebugMode();
  #endif

    if(!showmessage)
    {
      if(settings().getBool(devSettings ? "dev.detectedinfo" : "plr.detectedinfo"))
      {
        myFrameBuffer->showTextMessage(std::format("{}/{} - {}{} - {}",
          myConsole->leftController().name(),
          myConsole->rightController().name(),
          myConsole->cartridge().detectedType(),
          myConsole->cartridge().isPlusROM() ? " PlusROM " : "",
          myConsole->getFormatString()));
      }
      else if(!myLauncherUsed)
        myFrameBuffer->showTextMessage(std::format("Stella {}", STELLA_VERSION));
    }

    // Check for first PlusROM start
    if(myConsole->cartridge().isPlusROM())
    {
      if(settings().getString("plusroms.fixedid").empty())
      {
        // Make sure there always is an id. This identifies the installation
        // to PlusROM backends, so it needs real entropy across its full
        // length: seed mt19937's entire state from random_device, rather
        // than from a single value, so the ID isn't bottlenecked on a
        // 32-bit seed.
        constexpr string_view HEX_DIGITS{"0123456789ABCDEF"};
        std::array<char, 32> id_chr{};
        std::random_device rd;
        std::array<std::random_device::result_type, std::mt19937::state_size> seedData{};
        std::ranges::generate(seedData, std::ref(rd));
        std::seed_seq seedSeq(seedData.begin(), seedData.end());
        std::mt19937 gen(seedSeq);
        std::uniform_int_distribution<int> dist(0, 15);
        std::ranges::generate(id_chr,
          [&]{ return HEX_DIGITS[dist(gen)]; });

        settings().setValue("plusroms.fixedid",
                            string_view{id_chr.data(), id_chr.size()});

        myEventHandler->changeStateByEvent(Event::PlusRomsSetupMode);
      }

      // The Device-ID is a long-lived identifier a PlusROM backend uses to
      // recognize this installation; it isn't logged in full so it can't
      // leak through a shared log file. The full ID is always visible to
      // the user themselves via the PlusROM setup dialog.
      Logger::info(std::format("PlusROM Nick: {}, ID: <redacted>",
        settings().getString("plusroms.nick")));
    }
  }

  return string{};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::optional<string> OSystem::reloadConsole(bool nextrom)
{
  mySettings->setValue("romloadprev", !nextrom);

  const auto result = createConsole(myRomFile, myRomMD5, false);

  return result.empty() ? std::nullopt : std::optional<string>(result);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystem::hasConsole() const
{
  return myConsole != nullptr &&
         myEventHandler->state() != EventHandlerState::LAUNCHER;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystem::createLauncher(string_view startdir)
{
  closeConsole();

  if(mySound)
    mySound->pause(true);

  mySettings->setValue("tmpromdir", startdir);
  bool status = false;

#ifdef GUI_SUPPORT
  myEventHandler->reset(EventHandlerState::LAUNCHER);
  if(createFrameBuffer() == FBInitStatus::Success)
  {
    myLauncher->reStack();
    myFrameBuffer->setCursorState();

    status = true;
  }
  else
    Logger::error("ERROR: Couldn't create launcher");
#endif

  myLauncherUsed = myLauncherUsed || status;
  myLauncherLostFocus = !status;
  return status;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystem::launcherLostFocus()
{
  if(myLauncherLostFocus)
    return true;

  myLauncherLostFocus = true;
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string OSystem::getROMInfo(const FSNode& romfile)
{
  unique_ptr<Console> console;
  try
  {
    string md5;
    console = openConsole(romfile, md5);
  }
  catch(const std::runtime_error& e)
  {
    return std::format("ERROR: Couldn't get ROM info ({})", e.what());
  }

  return getROMInfo(*console);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::toggleTimeMachine()
{
  myStateManager->toggleTimeMachine();
  myConsole->tia().setAudioRewindMode(myStateManager->mode() != StateManager::Mode::Off);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::resetFps()
{
  myFpsMeter.reset();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<Console> OSystem::openConsole(const FSNode& romfile, string& md5)
{
  unique_ptr<Console> console;

  // WAV/MP3 files don't need a ROM image; CartCreator handles them via PCM loading
  const bool isSoundLoad = romfile.hasExtension({".mp3", ".wav"});

  // Open the cartridge image and read it in
  ByteArray image;
  if(isSoundLoad)
    md5 = MD5::hash(romfile.getPath());  // no image to hash; derive from path
  else
    image = openROM(romfile, md5);
  if(isSoundLoad || !image.empty())
  {
    // Get a valid set of properties, including any entered on the commandline
    // For initial creation of the Cart, we're only concerned with the BS type
    Properties props;
    myPropSet->getMD5(md5, props);

    // Local helper method
    const auto CMDLINE_PROPS_UPDATE = [&](string_view name, PropType prop)
    {
      const string_view s = mySettings->getString(name);
      if(!s.empty()) props.set(prop, s);
    };

    CMDLINE_PROPS_UPDATE("bs", PropType::Cart_Type);
    CMDLINE_PROPS_UPDATE("type", PropType::Cart_Type);
    CMDLINE_PROPS_UPDATE("startbank", PropType::Cart_StartBank);

    // Now create the cartridge
    string cartmd5 = md5;
    string_view type = props.get(PropType::Cart_Type);
    const Cartridge::messageCallback callback = [&os = *this](string_view msg)
    {
      const bool devSettings = os.settings().getBool("dev.settings");

      if(os.settings().getBool(devSettings ? "dev.extaccess" : "plr.extaccess"))
        os.frameBuffer().showTextMessage(msg);
    };

    unique_ptr<Cartridge> cart =
      CartCreator::create(romfile, image, cartmd5, type, *mySettings, myBaseDir);
    cart->setMessageCallback(callback);

    // Some properties may not have a name set; we can't leave it blank
    if(props.get(PropType::Cart_Name).empty())
      props.set(PropType::Cart_Name, romfile.getBaseName());

    // It's possible that the cart created was from a piece of the image,
    // and that the md5 (and hence the cart) has changed
    if(props.get(PropType::Cart_MD5) != cartmd5)
    {
      // getMD5 resets props to defaults before searching, so save the name
      // derived above so it isn't lost when the lookup finds no entry
      const string savedName{props.get(PropType::Cart_Name)};
      if(!myPropSet->getMD5(cartmd5, props))
      {
        // Cart md5 wasn't found, so we create a new props for it
        props.set(PropType::Cart_MD5, cartmd5);
        props.set(PropType::Cart_Name, std::format("{}{}", savedName,
                                                   cart->multiCartID()));
        myPropSet->insert(props, false);
      }
    }

    CMDLINE_PROPS_UPDATE("sp", PropType::Console_SwapPorts);
    CMDLINE_PROPS_UPDATE("lc", PropType::Controller_Left);
    CMDLINE_PROPS_UPDATE("lq1", PropType::Controller_Left1);
    CMDLINE_PROPS_UPDATE("lq2", PropType::Controller_Left2);
    CMDLINE_PROPS_UPDATE("rc", PropType::Controller_Right);
    CMDLINE_PROPS_UPDATE("rq1", PropType::Controller_Right1);
    CMDLINE_PROPS_UPDATE("rq2", PropType::Controller_Right2);
    const string_view bc = mySettings->getString("bc");
    if(!bc.empty())
    {
      props.set(PropType::Controller_Left, bc);
      props.set(PropType::Controller_Right, bc);
    }
    const string_view aq = mySettings->getString("aq");
    if(!aq.empty())
    {
      props.set(PropType::Controller_Left1, aq);
      props.set(PropType::Controller_Left2, aq);
      props.set(PropType::Controller_Right1, aq);
      props.set(PropType::Controller_Right2, aq);
    }
    CMDLINE_PROPS_UPDATE("cp", PropType::Controller_SwapPaddles);
    CMDLINE_PROPS_UPDATE("ma", PropType::Controller_MouseAxis);
    CMDLINE_PROPS_UPDATE("channels", PropType::Cart_Sound);
    CMDLINE_PROPS_UPDATE("ld", PropType::Console_LeftDiff);
    CMDLINE_PROPS_UPDATE("rd", PropType::Console_RightDiff);
    CMDLINE_PROPS_UPDATE("tv", PropType::Console_TVType);
    CMDLINE_PROPS_UPDATE("format", PropType::Display_Format);
    CMDLINE_PROPS_UPDATE("vcenter", PropType::Display_VCenter);
    CMDLINE_PROPS_UPDATE("pp", PropType::Display_Phosphor);
    CMDLINE_PROPS_UPDATE("ppblend", PropType::Display_PPBlend);
    CMDLINE_PROPS_UPDATE("pxcenter", PropType::Controller_PaddlesXCenter);
    CMDLINE_PROPS_UPDATE("pycenter", PropType::Controller_PaddlesYCenter);
    CMDLINE_PROPS_UPDATE("bezelname", PropType::Bezel_Name);

    // Finally, create the cart with the correct properties
    if(cart)
      console = std::make_unique<Console>(*this, cart, props, *myAudioSettings);
  }

  return console;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::closeConsole()
{
  if(myConsole)
  {
  #ifdef CHEATCODE_SUPPORT
    // If a previous console existed, save cheats before creating a new one
    myCheatManager->saveCheats(myConsole->properties().get(PropType::Cart_MD5));
  #endif
  #ifdef DEBUGGER_SUPPORT
    // The debugger lives on without a console (the launcher keeps it until the
    // next ROM replaces it), so let it drop what points into this one.  The
    // object itself must NOT be destroyed here: we can be reached from its own
    // call stack, and freeing it would pull the ground out from under callers
    if(myDebugger)
      myDebugger->detach();
  #endif
    myConsole.reset();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ByteArray OSystem::openROM(const FSNode& rom, string& md5)
{
  // This method has a documented side-effect:
  // It not only loads a ROM and creates an array with its contents,
  // but also adds a properties entry if the one for the ROM doesn't
  // contain a valid name

  ByteArray image = openROM(rom, true);  // handle error message here
  if(!image.empty())
  {
    // If we get to this point, we know we have a valid file to open
    // Now we make sure that the file has a valid properties entry
    // To save time, only generate an MD5 if we really need one
    if(md5.empty())
      md5 = MD5::hash(image);

    // Make sure to load a per-ROM properties entry, if one exists
    myPropSet->loadPerROM(rom, md5);
  }
  return image;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string OSystem::getROMMD5(const FSNode& rom)
{
  const ByteArray image = openROM(rom, false);  // ignore error message

  return image.empty() ? string{} : MD5::hash(image);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ByteArray OSystem::openROM(const FSNode& rom, bool showErrorMessage)
{
  // WAV/MP3 files are loaded via CartCreator::createFromSoundLoad, not as raw images
  if(rom.hasExtension({".mp3", ".wav"}))
    return {};

  // First check if this is a valid ROM filename
  const bool isValidROM = rom.isFile() && Bankswitch::isValidRomName(rom);
  if(!isValidROM && showErrorMessage)
    throw std::runtime_error("Unrecognized ROM file type");

  // Next check for a proper file size
  // Streaming ROMs read only a portion of the file
  // Otherwise the size to read is 0 (meaning read the entire file)
  const size_t sizeToRead = CartDetector::isProbablyMVC(rom);
  const bool isStreaming  = sizeToRead > 0;

  // Make sure we only read up to the maximum supported cart size
  const bool isValidSize = isValidROM && (isStreaming ||
                           rom.getSize() <= Cartridge::maxSize());
  if(!isValidSize)
  {
    if(showErrorMessage)
      throw std::runtime_error("ROM file too large");
    else
      return {};
  }

  // Now we can try to open the file
  ByteArray image;
  try
  {
    if(rom.read(image, sizeToRead) == 0)
      return {};
  }
  catch(const std::runtime_error&)
  {
    if(showErrorMessage)  // If caller wants error messages, pass it back
      throw;
  }
  return image;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string OSystem::getROMInfo(const Console& console)
{
  const ConsoleInfo& info = console.about();

  return std::format(
    "  Cart Name:       {}\n"
    "  Cart MD5:        {}\n"
    "  Controller 0:    {}\n"
    "  Controller 1:    {}\n"
    "  Display Format:  {}\n"
    "  Bankswitch Type: {}\n",
    info.CartName, info.CartMD5,
    info.Control0, info.Control1,
    info.DisplayFormat, info.BankSwitch);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
float OSystem::frameRate() const
{
  return myConsole ? myConsole->currentFrameRate() : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double OSystem::dispatchEmulation(EmulationWorker& emulationWorker)
{
  if (!myConsole) return 0.;

  TIA& tia(myConsole->tia());
  const EmulationTiming& timing = myConsole->emulationTiming();
  DispatchResult dispatchResult;

  // Check whether we have a frame pending for rendering...
  const bool framePending = tia.newFramePending();
  // ... and copy it to the frame buffer. It is important to do this before
  // the worker is started to avoid racing.
  if (framePending) {
    myFpsMeter.render(tia.framesSinceLastRender());
    tia.renderToFrameBuffer();
  }

  // Start emulation on a dedicated thread. It will do its own scheduling to
  // sync 6507 and real time and will run until we stop the worker.
  emulationWorker.start(
    timing.cyclesPerSecond(),
    timing.maxCyclesPerTimeslice(),
    timing.minCyclesPerTimeslice(),
    &dispatchResult,
    &tia
  );

  // Render the frame. This may block, but emulation will continue to run on
  // the worker, so the audio pipeline is kept fed :)
  if (framePending) myFrameBuffer->updateInEmulationMode(myFpsMeter.fps());

  // Stop the worker and wait until it has finished
  const uInt64 totalCycles = emulationWorker.stop();

  // Handle the dispatch result
  switch (dispatchResult.getStatus()) {
    using enum DispatchResult::Status;
    case ok:
      break;

    case debugger:
      #ifdef DEBUGGER_SUPPORT
       myDebugger->start(
          dispatchResult.getMessage(),
          dispatchResult.getAddress(),
          dispatchResult.wasReadTrap(),
          dispatchResult.getToolTip()
        );
      #endif

      break;

    case fatal:
      #ifdef DEBUGGER_SUPPORT
        myDebugger->startWithFatalError(dispatchResult.getMessage());
      #else
        cerr << dispatchResult.getMessage() << '\n';
      #endif
        break;

    default:
      throw std::runtime_error("invalid emulation dispatch result");
  }

  // Handle frying
  if (dispatchResult.getStatus() == DispatchResult::Status::ok &&
      myEventHandler->frying())
    myConsole->fry();

  // Return the 6507 time used in seconds
  return DBL(totalCycles) / DBL(timing.cyclesPerSecond());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystem::mainLoop()
{
  // 6507 time
  time_point<high_resolution_clock> virtualTime = high_resolution_clock::now();
  // The emulation worker
  EmulationWorker emulationWorker;

  myFpsMeter.reset(TIAConstants::initialGarbageFrames);

  for(;;)
  {
    const bool wasEmulation = myEventHandler->state() == EventHandlerState::EMULATION;

    myEventHandler->poll(TimerManager::getTicks());

    if(myQuitLoop) break;  // Exit if the user wants to quit

    if (!wasEmulation && myEventHandler->state() == EventHandlerState::EMULATION) {
      myFpsMeter.reset();
      virtualTime = high_resolution_clock::now();
    }

    double timesliceSeconds;  // NOLINT(cppcoreguidelines-init-variables)

    if (myEventHandler->state() == EventHandlerState::EMULATION &&
        myRawStream && myRawStream->isBacklogged()) [[unlikely]]
    {
      // Hold off emulating until the raw stream's writer catches up, so the
      // UI stays responsive meanwhile
      timesliceSeconds = 1. / 60.;
    }
    else if (myEventHandler->state() == EventHandlerState::EMULATION)
    {
      // Dispatch emulation and render frame (if applicable)
      timesliceSeconds = dispatchEmulation(emulationWorker);
    #ifdef IMAGE_SUPPORT
      if(mySnapshotFrames > 0) [[unlikely]]
      {
        if(--mySnapshotFrames == 0)
        {
          myPNGLib->takeSnapshot();
          myQuitLoop = true;
        }
      }
    #endif
    }
    else if(myEventHandler->state() == EventHandlerState::PLAYBACK)
    {
      // Playback at emulation speed
      timesliceSeconds = DBL(myConsole->tia().scanlinesLastFrame() * 76) /
        DBL(myConsole->emulationTiming().cyclesPerSecond());
      myFrameBuffer->update();
    }
    else
    {
      // Render the GUI with 60 Hz in all other modes
      timesliceSeconds = 1. / 60.;
      myFrameBuffer->update();
    }

  #ifdef DEBUGGER_SUPPORT
    // Render the open companion windows.  Not gated on DEBUGGER state: the
    // memory-view window stays open while emulating, to show live effects.
    if(myDebugger)
      myDebugger->renderSecondaryWindow();
  #endif

    const duration<double> timeslice(timesliceSeconds);
    virtualTime += duration_cast<high_resolution_clock::duration>(timeslice);
    const time_point<high_resolution_clock> now = high_resolution_clock::now();

    // We allow 6507 time to lag behind by one frame max
    const double maxLag = myConsole
      ? (
        DBL(myConsole->emulationTiming().cyclesPerFrame()) /
        DBL(myConsole->emulationTiming().cyclesPerSecond())
      )
      : 0;

    if (duration_cast<duration<double>>(now - virtualTime).count() > maxLag)
      // If 6507 time is lagging behind more than one frame we reset it to real time
      virtualTime = now;
    else if (virtualTime > now) {
      // Wait until we have caught up with 6507 time
      std::this_thread::sleep_until(virtualTime);
    }
  }

  // Cleanup time
#ifdef CHEATCODE_SUPPORT
  if(myConsole)
    myCheatManager->saveCheats(myConsole->properties().get(PropType::Cart_MD5));

  myCheatManager->saveCheatDatabase();
#endif
}
