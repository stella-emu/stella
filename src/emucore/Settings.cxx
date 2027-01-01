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

#include <cassert>

#include "bspf.hxx"
#include "OSystem.hxx"
#include "Version.hxx"
#include "Logger.hxx"
#include "AudioSettings.hxx"
#include "TIASurface.hxx"
#include "PaletteHandler.hxx"
#include "Joystick.hxx"
#include "Paddles.hxx"
#include "CartELF.hxx"
#ifdef GUI_SUPPORT
  #include "JitterEmulation.hxx"
  #include "FontManager.hxx"
#endif

#ifdef DEBUGGER_SUPPORT
  #include "DebuggerDialog.hxx"
  #include "TiaWindow.hxx"
  #include "MemViewWindow.hxx"
#endif

#include "Settings.hxx"
#include "repository/KeyValueRepositoryNoop.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Settings::Settings()
  : myRepository{std::make_shared<KeyValueRepositoryNoop>()}
{
  // If no version is recorded with the persisted settings, we set it to zero
  setPermanent(SETTINGS_VERSION_KEY, 0);
  setPermanent("stella.version", "6.2.1");

  // Video-related options
  setPermanent("video", "auto");
  setPermanent("speed", "1.0");
  setPermanent("vsync", "true");
  setPermanent("center", "true");
  setPermanent("windowedpos", Common::Point(50, 50));
  setPermanent("display", 0);
  setPermanent("uimessages", "true");
  setPermanent("pausedim", "true");
  setPermanent("bezel.show", "true");
  setPermanent("bezel.windowed", "false");
  setPermanent("bezel.win.auto", "true");
  setPermanent("bezel.win.left", "12");
  setPermanent("bezel.win.right", "12");
  setPermanent("bezel.win.top", "0");
  setPermanent("bezel.win.bottom", "0");
  // TIA specific options
  setPermanent("tia.inter", "false");
  setPermanent("tia.zoom", "3");
  setPermanent("fullscreen", "false");
  setPermanent("tia.fs_stretch", "false");
  setPermanent("tia.fs_refresh", "false");
  setPermanent("tia.fs_overscan", "0");
  setPermanent("tia.vsizeadjust", 0);
  setPermanent("tia.dbgcolors", "roygpb");
  setPermanent("tia.correct_aspect", "true");
  // Palette options
  setPermanent("palette", PaletteHandler::SETTING_STANDARD);
  setPermanent("pal.phase_ntsc", "26.2");
  setPermanent("pal.phase_pal", "31.3");
  setPermanent("pal.red_scale", "0.0");
  setPermanent("pal.green_scale", "0.0");
  setPermanent("pal.blue_scale", "0.0");
  setPermanent("pal.red_shift", "0.0");
  setPermanent("pal.green_shift", "0.0");
  setPermanent("pal.blue_shift", "0.0");

  setPermanent("pal.contrast", "0.0");
  setPermanent("pal.brightness", "0.0");
  setPermanent("pal.hue", "0.0");
  setPermanent("pal.saturation", "0.0");
  setPermanent("pal.gamma", "0.0");
  // TV filtering options
  setPermanent("tv.filter", "0");
  setPermanent(PhosphorHandler::SETTING_MODE, PhosphorHandler::VALUE_BYROM);
  setPermanent(PhosphorHandler::SETTING_BLEND, PhosphorHandler::DEFAULT_BLEND);
  setPermanent("tv.scanlines", "0");
  setPermanent("tv.scanmask", TIASurface::SETTING_STANDARD);
  // TV options when using 'custom' mode
  setPermanent("tv.sharpness", "0.0");
  setPermanent("tv.resolution", "0.0");
  setPermanent("tv.artifacts", "0.0");
  setPermanent("tv.fringing", "0.0");
  setPermanent("tv.bleed", "0.0");

  setPermanent("detectpal60", "false");
  setPermanent("detectntsc50", "false");

  // Sound options
  setPermanent(AudioSettings::SETTING_ENABLED, AudioSettings::DEFAULT_ENABLED);
  setPermanent(AudioSettings::SETTING_VOLUME, AudioSettings::DEFAULT_VOLUME);
  setPermanent(AudioSettings::SETTING_TIA_VOLUME, AudioSettings::DEFAULT_TIA_VOLUME);
  setPermanent(AudioSettings::SETTING_PRESET, I32(AudioSettings::DEFAULT_PRESET));
  setPermanent(AudioSettings::SETTING_SAMPLE_RATE, AudioSettings::DEFAULT_SAMPLE_RATE);
  setPermanent(AudioSettings::SETTING_RESAMPLING_QUALITY, I32(AudioSettings::DEFAULT_RESAMPLING_QUALITY));
  setPermanent(AudioSettings::SETTING_HEADROOM, AudioSettings::DEFAULT_HEADROOM);
  setPermanent(AudioSettings::SETTING_BUFFER_SIZE, AudioSettings::DEFAULT_BUFFER_SIZE);
  setPermanent(AudioSettings::SETTING_STEREO, AudioSettings::DEFAULT_STEREO);
  setPermanent(AudioSettings::SETTING_LOW_PASS, AudioSettings::DEFAULT_LOW_PASS);
  setPermanent(AudioSettings::SETTING_DPC_PITCH, AudioSettings::DEFAULT_DPC_PITCH);

  // Input event options
  setPermanent("event_ver", "1");
  setPermanent("keymap_emu", "");
  setPermanent("keymap_joy", "");
  setPermanent("keymap_pad", "");
  setPermanent("keymap_drv", "");
  setPermanent("keymap_key", "");
  setPermanent("keymap_ui", "");
  setPermanent("joymap", "");
  setPermanent("combomap", "");
  setPermanent("joydeadzone", "13");
  setPermanent("joyallow4", "false");
  setPermanent("autofire", "0");
  setPermanent("usemouse", "analog");
  setPermanent("grabmouse", "true");
  setPermanent("cursor", "2");
  setPermanent("paddledeadzone", "0");
  setPermanent("plinear", "100");
  setPermanent("dejitter.base", "0");
  setPermanent("dejitter.diff", "0");
  setPermanent("dsense", "10");
  setPermanent("psense", "20");
  setPermanent("msense", "10");
  setPermanent("tsense", "10");
  setPermanent("dcsense", "10");
  setPermanent("saport", "lr");
  setPermanent("modcombo", "true");

  // Snapshot options
  setPermanent("snapsavedir", "");
  setPermanent("snaploaddir", "");
  setPermanent("snapname", "int");
  setPermanent("sssingle", "false");
  setPermanent("ss1x", "false");
  setPermanent("sscrop", "false");
  setPermanent("ssinterval", "2");
  setPermanent("autoslot", "false");
  setPermanent("saveonexit", "none");
  setPermanent("statedir", "");
  setPermanent("statewithrom", "false");

  // Config files and paths
  setPermanent("romdir", "");
  setPermanent("userdir", "");
  setPermanent("saveuserdir", "false");
  setPermanent("bezel.dir", "");

  // ROM browser options
  setPermanent("exitlauncher", "false");
  setPermanent("updates", "ask");
  setPermanent("updates.lastcheck", 0);
  setPermanent("updates.skip", "");
  setPermanent("followlauncher", "false");
  setPermanent("launcherpos", Common::Point(50, 50));
  setPermanent("launcherdisplay", 0);
  setPermanent("launcherres", Common::Size(900, 600));
  setPermanent("launchersubdirs", "false");
  setPermanent("launcherextensions", "false");
  setPermanent("launcherbuttons", "false");
  setPermanent("romviewer", "1");
  setPermanent("lastrom", "");
  setPermanent("favorites", "true");
  setPermanent("_favoriteroms", "");  // internal only
  setPermanent("_recentroms", "");    // internal only
  setPermanent("maxrecentroms", "20");
  setPermanent("_popularroms", "");   // internal only
  setPermanent("altsorting", "false");

  // UI-related options
#ifdef DEBUGGER_SUPPORT
  // Only a starting point: the debugger raises this to whatever its layout says
  // it needs for the configured font and the loaded ROM (Debugger::initialize)
  setPermanent("dbg.res", Common::Size(FBMinimum::Width, FBMinimum::Height));
  setPermanent("dbg.pos", Common::Point(50, 50));
  setPermanent("dbg.display", 0);
#endif
  setPermanent("uipalette", "standard");
  setPermanent("uipalette2", "dark");
  setPermanent("altuipalette", "false");
  setPermanent("autouipalette", "false");
  setPermanent("hidpi", "auto");
  setPermanent("listdelay", "300");
  setPermanent("mwheel", "4");
  setPermanent("mdouble", "500");
  setPermanent("ctrldelay", "400");
  setPermanent("ctrlrate", "20");
  setPermanent("basic_settings", false);
  setPermanent("dialogpos", 0);
  setPermanent("confirmexit", false);
  setPermanent("autopause", false);

  // One font per UI part; "auto" lets the role choose (see FontManager::loadConfig())
  setPermanent("ui.font.dialog", "medium");
  setPermanent("ui.font.info", "auto");
  setPermanent("ui.font.small", "auto");
  setPermanent("ui.font.launcher", "medium");
  setPermanent("ui.font.rominfo", "auto");
  setPermanent("ui.font.debuggerlabel", "auto");
  setPermanent("ui.font.debuggertext", "low_medium");
  setPermanent("ui.font.debuggerdisasm", "auto");

  // Misc options
  setPermanent("loglevel", I32(Logger::Level::INFO));
  setPermanent("logtoconsole", "0");
  setPermanent("avoxport", "");
  setPermanent("avoxmode", "emulated");
  setPermanent("fastscbios", "true");
  setPermanent("threads", "false");
  setTemporary("romloadcount", "0");
  setTemporary("maxres", "");
  setPermanent("initials", "");
  setTemporary("turbo", "0");
  setPermanent("plusroms.nick", "");
  setTemporary("plusroms.id", "");
  setPermanent("plusroms.fixedid", "");
  setPermanent("filterbstypes", "true");

#ifdef DEBUGGER_SUPPORT
  // Debugger/disassembly options
  setPermanent("dbg.fontstyle", "0");
  setPermanent("dbg.uhex", "false");
  setPermanent("dbg.ghostreadstrap", "true");
  setPermanent("dbg.logbreaks", "false");
  setPermanent("dbg.logexec", "false");
  setPermanent("dbg.logtrace", "false");
  setPermanent("dbg.autosave", "false");
  setPermanent("dbg.script", "");
  setPermanent("dbg.tiawindow", "false");
  setPermanent("tiawindow.res", TiaWindow::defaultSize());
  setPermanent("tiawindow.pos", Common::Point(50, 50));
  setPermanent("tiawindow.display", 0);
  setPermanent("dbg.memview", "false");
  setPermanent("memview.res", MemViewWindow::defaultSize());
  setPermanent("memview.pos", Common::Point(50, 50));
  setPermanent("memview.display", 0);
  setPermanent("memview.bh1k", "0");
  setPermanent("memview.bh2k", "0");
  setPermanent("memview.bh4k", "0");
  setPermanent("memview.singlerow", "false");
  setPermanent("memview.inverted", "false");
  setPermanent("memview.bytefade", "true");
  setPermanent("memview.separators", "true");
  setPermanent("memview.showdata", "true");
  setPermanent("memview.showpc", "true");
  setPermanent("memview.showreads", "true");
  setPermanent("memview.showwrites", "true");
  setPermanent("memview.decayrate", 40);
  setPermanent("dis.resolve", "true");
  setPermanent("dis.gfxformat", "2");
  setPermanent("dis.showaddr", "true");
  setPermanent("dis.color", "");
  setPermanent("dev.rwportbreak", "true");
  setPermanent("dev.wrportbreak", "true");
#endif

  // Player settings
  setPermanent("plr.stats", "false");
  setPermanent("plr.bankrandom", "false");
  setPermanent("plr.ramrandom", "true");
  setPermanent("plr.cpurandom", "AXYP");
  setPermanent("plr.tiarandom", "false");
  setPermanent("plr.colorloss", "false");
#ifdef GUI_SUPPORT
  setPermanent("plr.tv.jitter", "true");
  setPermanent("plr.tv.jitter_sense", JitterEmulation::PLR_SENSITIVITY);
  setPermanent("plr.tv.jitter_recovery", JitterEmulation::PLR_RECOVERY);
#else
  setPermanent("plr.tv.jitter", "false");
  setPermanent("plr.tv.jitter_sense", 1);
  setPermanent("plr.tv.jitter_recovery", 1);
#endif
  setPermanent("plr.debugcolors", "false");
  setPermanent("plr.console", "2600"); // 7800
  setPermanent("plr.timemachine", true);
  setPermanent("plr.tm.size", 200);
  setPermanent("plr.tm.uncompressed", 60);
  setPermanent("plr.tm.interval", "30f"); // = 0.5 seconds
  setPermanent("plr.tm.horizon", "10m"); // = ~10 minutes
  setPermanent("plr.detectedinfo", "false");
  setPermanent("plr.extaccess", "false");

  // Developer settings
  setPermanent("dev.settings", "false");
  setPermanent("dev.stats", "true");
  setPermanent("dev.bankrandom", "true");
  setPermanent("dev.ramrandom", "true");
  setPermanent("dev.cpurandom", "SAXYP");
  setPermanent("dev.tiarandom", "true");
  setPermanent("dev.hsrandom", "true");
  setPermanent("dev.colorloss", "true");
#ifdef GUI_SUPPORT
  setPermanent("dev.tv.jitter", "true");
  setPermanent("dev.tv.jitter_sense", JitterEmulation::DEV_SENSITIVITY);
  setPermanent("dev.tv.jitter_recovery", JitterEmulation::DEV_RECOVERY);
#else
  setPermanent("dev.tv.jitter", "false");
  setPermanent("dev.tv.jitter_sense", 1);
  setPermanent("dev.tv.jitter_recovery", 1);
#endif
  setPermanent("dev.debugcolors", "false");
  setPermanent("dev.tiadriven", "true");
  setPermanent("dev.console", "2600"); // 7800
  setPermanent("dev.tia.type", "standard");
  setPermanent("dev.tia.plinvphase", "true");
  setPermanent("dev.tia.msinvphase", "true");
  setPermanent("dev.tia.blinvphase", "true");
  setPermanent("dev.tia.pllatehmove", "true");
  setPermanent("dev.tia.mslatehmove", "true");
  setPermanent("dev.tia.bllatehmove", "true");
  setPermanent("dev.tia.pllaterespx", "true");
  setPermanent("dev.tia.mslaterespx", "true");
  setPermanent("dev.tia.bllaterespx", "true");
  setPermanent("dev.tia.delaypfbits", "true");
  setPermanent("dev.tia.delaypfcolor", "true");
  setPermanent("dev.tia.pfscoreglitch", "true");
  setPermanent("dev.tia.delaybkcolor", "true");
  setPermanent("dev.tia.delayplswap", "true");
  setPermanent("dev.tia.delayblswap", "true");
  setPermanent("dev.timemachine", true);
  setPermanent("dev.tm.size", 1000);
  setPermanent("dev.tm.uncompressed", 600);
  setPermanent("dev.tm.interval", "1f"); // = 1 frame
  setPermanent("dev.tm.horizon", "30s"); // = ~30 seconds
  setPermanent("dev.detectedinfo", "true");
  setPermanent("dev.extaccess", "true");
  setPermanent("dev.plusroms.on", "true");
  // Thumb ARM emulation options
  setPermanent("dev.thumb.trapfatal", "true");
  setPermanent("dev.arm.mips", CartridgeELF::MIPS_DEF);
#ifdef DEBUGGER_SUPPORT
  setPermanent("dev.thumb.inccycles", "true");
  setPermanent("dev.thumb.cyclefactor", "1.0");
  setPermanent("dev.thumb.chiptype", "0"); // = LPC2103
  setPermanent("dev.thumb.mammode", "-1"); // = auto-detect
#endif

  setTemporary("elf.dump", false);
  setTemporary("rawstream", "");

  // Must flip only after the setPermanent/setTemporary calls above;
  // see the assert(!myConstructed) in each
  // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer)
  myConstructed = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::setRepository(shared_ptr<KeyValueRepository> repository)
{
  myRepository = std::move(repository);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::load(const Options& options)
{
  // Load from repository (std::map)
  const auto fromFile = myRepository->load();

  // Apply file settings (no persistence writes)
  for(const auto& [key, value]: fromFile)
    setValue(key, value, false);

  // Bring anything persisted by an older version up to date, before the
  // command-line is applied, so an explicit option still wins
  migrate();

  // Apply command-line overrides (still non-persistent)
  for(const auto& [key, value]: options)
    setValue(key, value, false);

  // Finally, validate some settings, so the rest of the codebase
  // can assume the values are valid
  validate();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::save()
{
  // Convert unordered_map → map only at the boundary
  KVRMap out;
  out.insert(myPermanentSettings.begin(), myPermanentSettings.end());
  myRepository->save(out);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::migrate()
{
  // Each block brings settings written before its release up to date, so an
  // old config runs every block newer than it, in order.  Keep them
  // idempotent; nothing guarantees a block runs exactly once.
  const int version = getInt(SETTINGS_VERSION_KEY);

  if(version < 800)  // Stella 8.0.0
  {
    // Older versions saved the *detected* renderer into the preference, so no
    // persisted value reflects a choice made under SDL3.  Hand everyone back to
    // auto-detection, which each platform then resolves for itself
    // (FBBackendSDL::autoRenderer).
    // (setValue, not setPermanent: the latter ignores an existing key.)
    setValue("video", "auto");

    // 'adeadzone' was renamed to 'paddledeadzone'
    if(const string deadZone = getString("adeadzone"); !deadZone.empty())
      setValue("paddledeadzone", deadZone);

  #ifdef DEBUGGER_SUPPORT
    // ARM cycle counting matches hardware now; old corrections would distort it
    setValue("dev.thumb.cyclefactor", "1.0");
    setValue("dev.thumb.mammode", "-1");
  #endif
  }

  setValue(SETTINGS_VERSION_KEY, SETTINGS_VERSION);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::validate()
{
  const auto clampSetting = [&](string_view key, int lo, int hi, int def) {
    int v = getInt(key);
    BSPF::clamp(v, lo, hi, def);
    setValue(key, v);
  };
  const auto requireOneOf = [&](string_view key,
                                std::initializer_list<string_view> valid,
                                string_view def) {
    string_view s = getString(key);
    if(std::ranges::none_of(valid, [&](string_view v){ return s == v; }))
      setValue(key, def);
  };

  if (getFloat("speed") <= 0) setValue("speed", "1.0");

  clampSetting("tia.vsizeadjust", -5, 5, 0);

  string s{getString("tia.dbgcolors")};
  std::ranges::sort(s);
  if(s != "bgopry") setValue("tia.dbgcolors", "roygpb");

  if(PhosphorHandler::toPhosphorMode(getString(PhosphorHandler::SETTING_MODE)) == PhosphorHandler::ByRom)
    setValue(PhosphorHandler::SETTING_MODE, PhosphorHandler::VALUE_BYROM);
  if(const int v = getInt(PhosphorHandler::SETTING_BLEND); v < 0 || v > 100)
    setValue(PhosphorHandler::SETTING_BLEND, PhosphorHandler::DEFAULT_BLEND);

  requireOneOf("tv.scanmask", {
    TIASurface::SETTING_STANDARD, TIASurface::SETTING_THIN,
    TIASurface::SETTING_PIXELS,   TIASurface::SETTING_APERTURE,
    TIASurface::SETTING_MAME
  }, TIASurface::SETTING_STANDARD);
  clampSetting("tv.filter", 0, 5, 0);

  requireOneOf("palette", {
    PaletteHandler::SETTING_STANDARD, PaletteHandler::SETTING_Z26,
    PaletteHandler::SETTING_JOSHO,    PaletteHandler::SETTING_USER,
    PaletteHandler::SETTING_CUSTOM
  }, PaletteHandler::SETTING_STANDARD);

#ifdef GUI_SUPPORT
  clampSetting("dev.tv.jitter_sense",    JitterEmulation::MIN_SENSITIVITY, JitterEmulation::MAX_SENSITIVITY, JitterEmulation::DEV_SENSITIVITY);
  clampSetting("dev.tv.jitter_recovery", JitterEmulation::MIN_RECOVERY,    JitterEmulation::MAX_RECOVERY,    JitterEmulation::DEV_RECOVERY);
  clampSetting("plr.tv.jitter_sense",    JitterEmulation::MIN_SENSITIVITY, JitterEmulation::MAX_SENSITIVITY, JitterEmulation::PLR_SENSITIVITY);
  clampSetting("plr.tv.jitter_recovery", 1, 20,                                                              JitterEmulation::PLR_RECOVERY);
#endif

  clampSetting("dev.tm.size", 20, 1000, 20);
  clampSetting("dev.tm.uncompressed", 0, getInt("dev.tm.size"), getInt("dev.tm.size"));
  clampSetting("plr.tm.size", 20, 1000, 20);
  clampSetting("plr.tm.uncompressed", 0, getInt("plr.tm.size"), getInt("plr.tm.size"));

#ifdef SOUND_SUPPORT
  AudioSettings::normalize(*this);
#endif

  setValue("joydeadzone",    BSPF::clamp(getInt("joydeadzone"),    Controller::MIN_DIGITAL_DEADZONE, Joystick::MAX_DIGITAL_DEADZONE));
  setValue("paddledeadzone", BSPF::clamp(getInt("paddledeadzone"), Controller::MIN_ANALOG_DEADZONE,  Controller::MAX_ANALOG_DEADZONE));
  setValue("psense",         BSPF::clamp(getInt("psense"),         Paddles::MIN_ANALOG_SENSE,        Paddles::MAX_ANALOG_SENSE));
  setValue("plinear",        BSPF::clamp(getInt("plinear"),        Paddles::MIN_ANALOG_LINEARITY,    Paddles::MAX_ANALOG_LINEARITY));
  setValue("dejitter.base",  BSPF::clamp(getInt("dejitter.base"),  Paddles::MIN_DEJITTER,            Paddles::MAX_DEJITTER));
  setValue("dejitter.diff",  BSPF::clamp(getInt("dejitter.diff"),  Paddles::MIN_DEJITTER,            Paddles::MAX_DEJITTER));
  setValue("dsense",         BSPF::clamp(getInt("dsense"),         Paddles::MIN_DIGITAL_SENSE,       Paddles::MAX_DIGITAL_SENSE));
  setValue("msense",         BSPF::clamp(getInt("msense"),         Controller::MIN_MOUSE_SENSE,      Controller::MAX_MOUSE_SENSE));
  setValue("autofire",       BSPF::clamp(getInt("autofire"),       0,                                30));

  clampSetting("cursor",     0, 3,  2);
  clampSetting("tsense",     1, 20, 10);
  clampSetting("dcsense",    1, 20, 10);
  clampSetting("ssinterval", 1, 10, 2);
  clampSetting("loglevel",   I32(Logger::Level::MIN),
                             I32(Logger::Level::MAX),
                             I32(Logger::Level::INFO));
  if(getInt("romviewer") < 0) setValue("romviewer", 0);

#ifdef GUI_SUPPORT
  // Which names a role accepts belongs to the font registry, so each is
  // checked against it rather than against a copy of the list here.  The
  // debugger's roles take a subset of the names the rest of the UI does
  using FontRole = FontManager::FontRole;
  const auto requireFont = [&](FontRole role, string_view def) {
    const string_view key = FontManager::settingKey(role);
    if(!FontManager::isRoleFont(role, getString(key)))
      setValue(key, def);
  };

  requireFont(FontRole::Dialog,         "medium");
  requireFont(FontRole::Info,           "auto");
  requireFont(FontRole::Small,          "auto");
  requireFont(FontRole::Launcher,       "medium");
  requireFont(FontRole::RomInfo,        "auto");
  requireFont(FontRole::DebuggerLabel,  "auto");
  requireFont(FontRole::DebuggerText,   "low_medium");
  requireFont(FontRole::DebuggerDisasm, "auto");
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::usage()
{
  std::stringstream buf;
  buf
    << "\nStella version " << STELLA_VERSION
    << "\n\n"
    << "Usage: stella [options ...] romfile\n"
    << "       Run without any options or romfile to use the ROM launcher\n\n"
    << "Common options:\n\n"
    << "  -fullscreen     <1|0>       Enable fullscreen mode\n"
    << "  -vsync          <1|0>       Synchronize screen updates to vertical blank\n"
    << "  -video          <type>      Renderer to use (default 'auto' picks the best\n"
    << "                              one for the platform)\n"
    << "  -tia.zoom       <zoom>      Zoom level of the TIA image in windowed mode\n"
    << "  -tv.filter      <0-5>       Set TV effects off (0) or to specified mode (1-5)\n"
    << "  -palette        <standard|  Use the specified color palette\n"
    << "                   z26|josho|\n"
    << "                   user|custom>\n"
  #ifdef SOUND_SUPPORT
    << "  -audio.enabled  <1|0>       Enable audio\n"
    << "  -audio.volume   <0-100>     Master volume\n"
  #endif
    << "  -speed          <number>    Run emulation at the given speed\n"
    << "  -romdir         <dir>       Set the path where the ROM launcher will start\n"
    << "  -basedir        <path>      Override the base directory for all config files\n"
    << "  -baseinappdir               Use the application's directory as the base\n"
    << "                              directory (portable install)\n"
    << "  -rominfo        <rom>       Display detailed information for the given ROM\n"
    << "  -loglevel       <0|1|2>     Set level of logging during application run\n"
    << "  -logtoconsole   <1|0>       Log output to console/commandline\n"
    << "  -help                       Show the text you're now reading\n\n"
    << "Override game properties for the ROM being started:\n\n"
    << "  -bs             <type>      Cartridge (bankswitch) type\n"
    << "  -lc             <type>      Left controller type\n"
    << "  -rc             <type>      Right controller type\n"
    << "  -bc             <type>      Both controller types\n"
    << "  -format         <format>    Display format (Auto, NTSC, PAL, SECAM, ...)\n\n"
  #ifdef DEBUGGER_SUPPORT
    << "Developer options:\n\n"
    << "  -debug                      Start in debugger mode\n"
    << "  -break          <address>   Set a breakpoint at 'address'\n"
    << "  -dev.settings   <1|0>       Select developer (1) or player (0) settings\n\n"
  #endif
    << "Stella has MANY more options; almost every setting can also be given on the\n"
    << "command line.  For the complete list, see the Command Line Reference in the\n"
    << "User's Guide (installed with Stella, and online at\n"
    << "https://stella-emu.github.io/docs/commandline.html).\n\n";

  cout << buf.view() << std::flush;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const Variant& Settings::value(string_view key) const
{
  // Try to find the named setting and answer its value
  if(const auto it = myPermanentSettings.find(key); it != myPermanentSettings.end())
    return it->second;

  if(const auto it = myTemporarySettings.find(key); it != myTemporarySettings.end())
    return it->second;

  return EmptyVariant();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::setValue(string_view key, const Variant& value, bool persist)
{
  auto* atomic = persist ? myRepository->atomic() : nullptr;

  if(const auto it = myPermanentSettings.find(key); it != myPermanentSettings.end())
  {
    if(it->second != value)
    {
      if(atomic)
        atomic->save(key, value);

      it->second = value;
    }
  }
  else
    myTemporarySettings.insert_or_assign(string(key), value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::setPermanent(string_view key, const Variant& value)
{
  assert(!myConstructed);  // only for use by the c'tor; see setValue

  myPermanentSettings.emplace(key, value);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void Settings::setTemporary(string_view key, const Variant& value)
{
  assert(!myConstructed);  // only for use by the c'tor; see setValue

  myTemporarySettings.emplace(key, value);
}
