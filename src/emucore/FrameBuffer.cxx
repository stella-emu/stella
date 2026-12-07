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
#include "Logger.hxx"

#include "Console.hxx"
#include "EventHandler.hxx"
#include "OSystem.hxx"
#include "Settings.hxx"
#include "TIA.hxx"
#include "RawStream.hxx"
#include "Sound.hxx"
#include "AudioSettings.hxx"
#include "MediaFactory.hxx"
#include "PNGLibrary.hxx"

#include "FBSurface.hxx"
#include "TIASurface.hxx"
#include "Bezel.hxx"
#include "FBMessageHandler.hxx"
#include "FrameBuffer.hxx"
#include "StateManager.hxx"
#include "RewindManager.hxx"

#ifdef DEBUGGER_SUPPORT
  #include "Debugger.hxx"
#endif
#ifdef GUI_SUPPORT
  #include "Font.hxx"
  #include "FontManager.hxx"
  #include "Launcher.hxx"
  #include "DialogContainer.hxx"
  #include "TimeMachine.hxx"
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FrameBuffer::FrameBuffer(OSystem& osystem)
  : myOSystem{osystem},
    myPrimaryWindow{myWindows.emplace_back()}
{
  myPrimaryWindow.msgHandler =
    std::make_unique<FBMessageHandler>(*this, osystem, myPrimaryWindow);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FrameBuffer::~FrameBuffer() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::initialize()
{
  // First create the platform-specific backend; it is needed before anything
  // else can be used
  myPrimaryWindow.backend = MediaFactory::createVideoBackend(myOSystem);

  // Get desktop resolution and supported renderers
  myPrimaryWindow.backend->queryHardware(myFullscreenDisplays, myWindowedDisplays, myRenderers);

#ifdef GUI_SUPPORT
  // The smallest UI the current font can build; 'hidpi' in 'auto' mode weighs
  // each desktop against it, so it has to be known before the loop below
  setupTIAMinZoom();
#endif

  computeDesktopSizes();

  updateTheme();
  setUIPalette();

  myGrabMouse = myOSystem.settings().getBool("grabmouse");

  // Create a TIA surface; we need it for rendering TIA images
  myTIASurface = std::make_unique<TIASurface>(myOSystem);
  // Create a bezel surface for TIA overlays
  myBezel = std::make_unique<Bezel>(myOSystem);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::computeDesktopSizes()
{
  for(const auto& display: myWindowedDisplays)
  {
    uInt32 query_w = display.second.w, query_h = display.second.h;

    // Check the 'maxres' setting, which is an undocumented developer feature
    // that specifies the desktop size (not normally set)
    const Common::Size& s = myOSystem.settings().getSize("maxres");
    if(s.valid())
    {
      query_w = s.w;
      query_h = s.h;
    }
    // Various parts of the codebase assume a minimum screen size
    Common::Size size(std::max(query_w, FBMinimum::Width), std::max(query_h, FBMinimum::Height));
    myAbsDesktopSize[display.first] = size;

    // Check for HiDPI mode (is it activated, and can we use it?)
    const bool hidpi = (((size.w / 2) >= FBMinimum::Width) &&
                        ((size.h / 2) >= FBMinimum::Height));
    myHiDPIAllowed[display.first] = hidpi;
    myHiDPIEnabled[display.first] = hidpi && wantsHiDPI(size);

    // In HiDPI mode, the desktop resolution is essentially halved
    // Later, the output is scaled and rendered in 2x mode
    if(myHiDPIEnabled[display.first])
    {
      size.w /= hidpiScaleFactor(myPrimaryWindow);
      size.h /= hidpiScaleFactor(myPrimaryWindow);
    }
    myDesktopSize[display.first] = size;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::refreshHiDPI()
{
  const uInt32 oldScale = hidpiScaleFactor(myPrimaryWindow);

  computeDesktopSizes();

  if(hidpiScaleFactor(myPrimaryWindow) == oldScale)
    return;

  // Rebuild the window of whatever is on screen at the new scale.  The sizes
  // the launcher and the debugger persist are logical, so they carry over
  // unchanged; createDisplay() applies the new factor to them
  myOSystem.createFrameBuffer();

#ifdef GUI_SUPPORT
  // Every open dialog scales its surface at layout time, so the stack has to
  // re-flow; a dialog that is currently closed picks the new factor up by
  // itself when it is next opened
  myOSystem.relayoutDialogs();
#endif

#ifdef DEBUGGER_SUPPORT
  // Each open companion window is a second backend with a window of its own,
  // which the rebuild above does not reach
  if(secondaryWindowOpen())
    myOSystem.debugger().rescaleSecondaryWindows();
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::wantsHiDPI(const Common::Size& desktop) const
{
  const string& setting = myOSystem.settings().getString("hidpi");

  if(setting != "auto")
    return myOSystem.settings().getBool("hidpi");

  // Only a high resolution screen is a candidate; with OS scaling divided out this
  // is a density test, and the height does the work (an ultrawide is merely broad)
  static constexpr uInt32 HIDPI_AUTO_WIDTH = 3000, HIDPI_AUTO_HEIGHT = 1600;

  if(desktop.w <= HIDPI_AUTO_WIDTH || desktop.h <= HIDPI_AUTO_HEIGHT)
    return false;

  // OS scaling is already divided out of this desktop size, so past this coverage the
  // smallest UI the font can build reads too small, and 2x serves the user better
  static constexpr double HIDPI_AUTO_COVERAGE = 0.38;

  const double minW = TIAConstants::viewableWidth * myTIAMinZoom,
               minH = TIAConstants::viewableHeight * myTIAMinZoom;

  return minW <= desktop.w * HIDPI_AUTO_COVERAGE &&
         minH <= desktop.h * HIDPI_AUTO_COVERAGE;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 FrameBuffer::displayId(const WindowState& win, BufferType bufferType) const
{
  uInt32 display = 0;

  if(bufferType == win.bufferType || bufferType == BufferType::None)
    display = win.backend->getCurrentDisplayID();
  else
    display = myOSystem.settings().getInt(getDisplayKey(bufferType));

  // If the requested display ID is not available, default to the first one
  // in the container (normally the primary display)
  if(!myWindowedDisplays.contains(display))
    display = myWindowedDisplays.begin()->first;

  return display;
}

#ifdef GUI_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const GUI::Font& FrameBuffer::font() const
{
  return myOSystem.fonts().font();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const GUI::Font& FrameBuffer::infoFont() const
{
  return myOSystem.fonts().infoFont();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const GUI::Font& FrameBuffer::smallFont() const
{
  return myOSystem.fonts().smallFont();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const GUI::Font& FrameBuffer::launcherFont() const
{
  return myOSystem.fonts().launcherFont();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setupTIAMinZoom()
{
  // Determine minimal zoom level based on the dialog font
  //  So what fits with default font should fit for any font.
  //  However, we have to make sure all Dialogs are sized using the fontsize.
  //  The font in the settings counts, not one stepped down by fitDialogFont()
  const Common::Size space =
    FontManager::minDialogSpace(myOSystem.fonts().configuredDialogDesc());

  // 25% steps, >= 200%
  myTIAMinZoom = std::max({DBL(space.w) / TIAConstants::viewableWidth,
                           DBL(space.h) / TIAConstants::viewableHeight, 2.});
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::fitDialogFont(const WindowState& win)
{
  // Only the primary window shows dialogs in the dialog font
  if(&win != &myPrimaryWindow)
    return;

  Common::Size space;
  switch(win.bufferType)
  {
    case BufferType::Emulator:
    {
      // The menus share the TIA window, which at the smallest zoom can still be
      // too small for the font (e.g. without aspect correction)
      const uInt32 scale = hidpiScaleFactor(win);
      space = Common::Size(win.vidMode.screenS.w / scale, win.vidMode.screenS.h / scale);
      break;
    }

    case BufferType::Launcher:
      // No limit; the launcher uses the font in the settings
      break;

    default:
      // The debugger keeps the font emulation had, so moving between the two
      // does not re-font every dialog each time
      return;
  }

  if(myOSystem.fonts().setDialogSpace(space))
    myOSystem.refreshFonts();
}
#endif  // GUI_SUPPORT

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBInitStatus FrameBuffer::createDisplay(string_view title, BufferType type,
                                        Common::Size size, bool honourHiDPI)
{
  return createDisplay(myPrimaryWindow, title, type, size, honourHiDPI);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBInitStatus FrameBuffer::createDisplay(WindowState& win, string_view title, BufferType type,
                                        Common::Size size, bool honourHiDPI)
{
  ++myInitializedCount;
  win.backend->setTitle(title);

  // Always save, maybe only the mode of the window has changed
  saveCurrentWindowPosition(win);
  win.bufferType = type;

  // In HiDPI mode, all created displays must be scaled appropriately, by
  // this window's own display (a companion window may be on another monitor)
  if(honourHiDPI && myHiDPIEnabled.at(displayId(win)))
  {
    size.w *= hidpiScaleFactor(win);
    size.h *= hidpiScaleFactor(win);
  }

  // A 'windowed' system is defined as one where the window size can be
  // larger than the screen size, as there's some sort of window manager
  // that takes care of it (all current desktop systems fall in this category)
  // However, some systems have no concept of windowing, and have hard limits
  // on how large a window can be (ie, the size of the 'desktop' is the
  // absolute upper limit on window size)
  //
  // If the WINDOWED_SUPPORT macro is defined, we treat the system as the
  // former type; if not, as the latter type

  const int display = displayId(win);
#ifdef WINDOWED_SUPPORT
  // We assume that a desktop of at least minimum acceptable size means that
  // we're running on a 'large' system, and the window size requirements
  // can be relaxed
  // Otherwise, we treat the system as if WINDOWED_SUPPORT is not defined
  if(myDesktopSize[display].w < FBMinimum::Width &&
     myDesktopSize[display].h < FBMinimum::Height &&
     size > myDesktopSize[display])
    return FBInitStatus::FailTooLarge;
#else
  // Make sure this mode is even possible
  // We only really need to worry about it in non-windowed environments,
  // where requesting a window that's too large will probably cause a crash
  if(size > myDesktopSize[display])
    return FBInitStatus::FailTooLarge;
#endif

  if(win.bufferType == BufferType::Emulator)
  {
    myBezel->load(); // make sure we have the correct bezel size

    // Determine possible TIA windowed zoom levels
    const auto currentTIAZoom = DBL(myOSystem.settings().getFloat("tia.zoom"));
    myOSystem.settings().setValue("tia.zoom",
      BSPF::clamp(currentTIAZoom, supportedTIAMinZoom(), supportedTIAMaxZoom()));
  }

  win.msgHandler->init();

  // The image size applyVideoMode() builds this window's video modes from
  win.imageSize = size;

  // Set before the window is shown, otherwise the compositor may draw the
  // wrong decorations.  Each resizable window's owner sets its own minimum.
  win.backend->setWindowResizable(isResizable(win.bufferType));

  // A new owner of the window sets its own minimum after this
  win.minSize = Common::Size();

  // Initialize video subsystem
  const string pre_about = win.backend->about();
  const FBInitStatus status = applyVideoMode(win);

  // Only set phosphor once when ROM is started
  if(inTIAMode(win))
  {
    // Phosphor mode can be enabled either globally or per-ROM
    int p_blend = 0;
    bool enable = false;
    const int phosphorMode = PhosphorHandler::toPhosphorMode(
      myOSystem.settings().getString(PhosphorHandler::SETTING_MODE));

    switch(phosphorMode)
    {
      case PhosphorHandler::Always:
        enable = true;
        p_blend = myOSystem.settings().getInt(PhosphorHandler::SETTING_BLEND);
        myOSystem.console().tia().enableAutoPhosphor(false);
        break;

      case PhosphorHandler::Auto_on:
      case PhosphorHandler::Auto:
        enable = false;
        p_blend = myOSystem.settings().getInt(PhosphorHandler::SETTING_BLEND);
        myOSystem.console().tia().enableAutoPhosphor(true, phosphorMode == PhosphorHandler::Auto_on);
        break;

      default: // PhosphorHandler::ByRom
        enable = myOSystem.console().properties().get(PropType::Display_Phosphor) == "YES";
        p_blend = BSPF::stoi(myOSystem.console().properties().get(PropType::Display_PPBlend));
        myOSystem.console().tia().enableAutoPhosphor(false);
        break;
    }
    myTIASurface->enablePhosphor(enable, p_blend);
  }

  if(status != FBInitStatus::Success)
    return status;

  // Print initial usage message, but only print it later if the status has changed
  if(myInitializedCount == 1)
  {
    Logger::info(win.backend->about());
  }
  else
  {
    const string post_about = win.backend->about();
    if(post_about != pre_about)
      Logger::info(post_about);
  }

  return status;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setWindowMinSize(const Common::Size& size)
{
  setWindowMinSize(myPrimaryWindow, size);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setWindowMinSize(WindowState& win, const Common::Size& size) const
{
  const uInt32 scale = hidpiScaleFactor(win);
  const Common::Size scaled(size.w * scale, size.h * scale);

  // A resizeable dialog re-asserts the same minimum every frame of a drag, and
  // re-applying it mid-drag can disturb the resize, so forward only a change
  if(scaled == win.minSize)
    return;
  win.minSize = scaled;
  win.backend->setWindowMinSize(scaled);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::growWindowTo(const Common::Size& minSize)
{
  growWindowTo(myPrimaryWindow, minSize);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::growWindowTo(WindowState& win, const Common::Size& minSize)
{
  setWindowMinSize(win, minSize);

  const uInt32 scale = hidpiScaleFactor(win);
  const Common::Rect& r = imageRect(win);
  const Common::Size current(r.w() / scale, r.h() / scale);

  if(current.w >= minSize.w && current.h >= minSize.h)
    return;

  Common::Size grown = current;
  const Common::Size& d = desktopSize();
  grown.clamp(minSize.w, d.w, minSize.h, d.h);

  win.backend->resizeWindow(Common::Size(grown.w * scale, grown.h * scale));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::handleResize(int width, int height)
{
  handleResize(myPrimaryWindow, width, height);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::handleResize(WindowState& win, int width, int height)
{
  // Only the launcher and debugger windows are user-resizable, and never in
  // fullscreen (see liveResize())
  if((win.bufferType != BufferType::Launcher &&
      win.bufferType != BufferType::Debugger) || win.backend->fullScreen())
    return;

  // The new window size becomes the new UI image/screen size
  win.imageSize = Common::Size(width, height);
  myVidModeHandler.setImageSize(win.imageSize);
  win.vidMode = myVidModeHandler.buildMode(
      myOSystem.settings(), false, myBezel->info());

  // The window already has its new size; refresh the backend's cached
  // dimensions so the blitters scale correctly, then reload all surfaces
  win.backend->refreshDimensions();
  resetSurfaces(win);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::liveResize(int width, int height)
{
  return liveResize(myPrimaryWindow, width, height);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::liveResize(WindowState& win, int width, int height)
{
  // The launcher, the debugger and its companion TIA window are the only
  // user-resizable windows, and all re-flow live; everything else resizes
  // immediately via handleResize()
  if(!isResizable(win.bufferType))
    return false;

  // Ignore resizes in fullscreen: they come from the window manager fitting the
  // window to the display (late, on macOS), and would maximize the UI
  if(win.backend->fullScreen())
    return false;

  win.pendingResize = Common::Size(width, height);
  win.liveResizePending = true;
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::applyLiveResize(WindowState& win)
{
  if(!win.liveResizePending)
    return false;

  win.liveResizePending = false;

  // Rebuild the video mode without reloading surfaces (each dialog re-flows its own),
  // and let the backend trade what it must to keep up with the drag until resizeSettled()
  win.backend->beginLiveResize();

  win.imageSize = win.pendingResize;
  myVidModeHandler.setImageSize(win.imageSize);
  win.vidMode = myVidModeHandler.buildMode(
      myOSystem.settings(), false, myBezel->info());
  win.backend->refreshDimensions();
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::resizeSettled()
{
  resizeSettled(myPrimaryWindow);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::resizeSettled(WindowState& win)
{
  win.backend->endLiveResize();

  // Restoring vsync disturbs the frame on screen, so redraw now rather than wait
  // for the next draw (seconds, in an idle debugger)
  update(win, UpdateMode::REDRAW);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::update(UpdateMode mode)
{
  update(myPrimaryWindow, mode);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::update(WindowState& win, UpdateMode mode)
{
  // Ignore re-entrant renders triggered by the SDL event-watch hook while a
  // backend is still building its renderer (see myInVideoMode).  The pending
  // frame is reissued once applyVideoMode() completes (win.pendingRender).
  if(myInVideoMode)
    return;

  // Onscreen messages are a special case and require different handling than
  // other objects; they aren't UI dialogs in the normal sense nor are they
  // TIA images, and they need to be rendered on top of everything
  // The logic is split in two pieces:
  //  - at the top of ::update(), to determine whether underlying dialogs
  //    need to be force-redrawn
  //  - at the bottom of ::update(), to actually draw them (this must come
  //    last, since they are always drawn on top of everything else).

  const bool forceRedraw = (mode == UpdateMode::REDRAW);
  bool redraw = forceRedraw;

  // Forced render without draw required if messages or dialogs were closed
  // Note: For dialogs only relevant when two or more dialogs were stacked
  // A dialog's tick() can request a render too (e.g. a tooltip appearing),
  // so the GUI states below check again after ticking
  bool rerender = (mode == UpdateMode::REDRAW || mode == UpdateMode::RERENDER
                   || win.pendingRender);
  win.pendingRender = false;

  // Show any messages enqueued from other threads (e.g. PlusROM/cart callbacks)
  myPrimaryWindow.msgHandler->drainPending();

  switch(myOSystem.eventHandler().state())
  {
    case EventHandlerState::NONE:
    case EventHandlerState::EMULATION:
      // Do nothing; emulation mode is handled separately (see below)
      return;

    case EventHandlerState::PAUSE:
    {
      // Show a pause message immediately and then every 7 seconds
      const bool shade = myOSystem.settings().getBool("pausedim");

      if(myPrimaryWindow.msgHandler->tickPause())
      {
        showTextMessage("Paused", MessagePosition::MiddleCenter);
        renderTIA(false, shade);
      }
      if(rerender)
        renderTIA(false, shade);
      break;  // EventHandlerState::PAUSE
    }

  #ifdef GUI_SUPPORT
    case EventHandlerState::OPTIONSMENU:
    case EventHandlerState::CMDMENU:
    case EventHandlerState::HIGHSCORESMENU:
    case EventHandlerState::PLUSROMSMENU:
    case EventHandlerState::OVERLAYMENU:
    {
      // All GUI menus that overlay the TIA image share one render path;
      // the active DialogContainer is tracked by EventHandler::overlay()
      DialogContainer& overlay = myOSystem.eventHandler().overlay();
      overlay.tick();
      rerender |= std::exchange(win.pendingRender, false);
      redraw |= overlay.needsRedraw();
      if(redraw)
      {
        renderTIA(true, true);
        overlay.draw(forceRedraw);
      }
      else if(rerender)
      {
        renderTIA(true, true);
        overlay.render();
      }
      break;  // GUI menu overlays
    }

    case EventHandlerState::TIMEMACHINE:
    {
      myOSystem.timeMachine().tick();
      rerender |= std::exchange(win.pendingRender, false);
      redraw |= myOSystem.timeMachine().needsRedraw();
      if(redraw)
      {
        renderTIA();
        myOSystem.timeMachine().draw(forceRedraw);
      }
      else if(rerender)
      {
        renderTIA();
        myOSystem.timeMachine().render();
      }
      break;  // EventHandlerState::TIMEMACHINE
    }

    case EventHandlerState::PLAYBACK:
    {
      static Int32 frames = 0;
      bool success = true;

      if(--frames <= 0)
      {
        RewindManager& r = myOSystem.state().rewindManager();
        const uInt64 prevCycles = r.getCurrentCycles();

        success = r.unwindStates(1);

        // Determine playback speed, the faster the more the states are apart
        const Int64 frameCycles = I64(76) * std::max<Int32>(myOSystem.console().tia().scanlinesLastFrame(), 240);
        const Int64 intervalFrames = r.getInterval() / frameCycles;
        const Int64 stateFrames = (r.getCurrentCycles() - prevCycles) / frameCycles;

        //frames = intervalFrames + std::sqrt(std::max(stateFrames - intervalFrames, 0));
        frames = std::round(std::sqrt(stateFrames));

        // Pause sound if saved states were removed or states are too far apart
        myOSystem.sound().pause(stateFrames > intervalFrames ||
            std::cmp_greater(frames, myOSystem.audioSettings().bufferSize() / 2 + 1));
      }
      redraw |= success;
      if(redraw)
        renderTIA(false);

      // Stop playback mode at the end of the state buffer
      // and switch to Time Machine or Pause mode
      if(!success)
      {
        frames = 0;
        myOSystem.sound().pause(true);
        myOSystem.eventHandler().enterMenuMode(EventHandlerState::TIMEMACHINE);
      }
      break;  // EventHandlerState::PLAYBACK
    }

    case EventHandlerState::LAUNCHER:
    {
      myOSystem.launcher().tick();
      rerender |= std::exchange(win.pendingRender, false);
      redraw |= myOSystem.launcher().needsRedraw();
      if(redraw)
        myOSystem.launcher().draw(forceRedraw);
      else if(rerender)
        myOSystem.launcher().render();
      break;  // EventHandlerState::LAUNCHER
    }
  #endif  // GUI_SUPPORT

  #ifdef DEBUGGER_SUPPORT
    case EventHandlerState::DEBUGGER:
    {
      myOSystem.debugger().tick();
      rerender |= std::exchange(win.pendingRender, false);
      redraw |= myOSystem.debugger().needsRedraw();
      if(redraw)
        myOSystem.debugger().draw(forceRedraw);
      else if(rerender)
        myOSystem.debugger().render();
      break;  // EventHandlerState::DEBUGGER
    }
  #endif  // DEBUGGER_SUPPORT
    default:
      break;
  }

  // Draw any pending messages
  // The logic here determines whether to draw the message
  // If the message is to be disabled, logic inside the draw method
  // indicates that, and then the code at the top of this method sees
  // the change and redraws everything
  if(win.msgHandler->isShown())
    redraw |= win.msgHandler->draw();

  // Push buffers to screen only when necessary
  if(redraw || rerender)
    win.backend->renderToScreen();
}

#ifdef GUI_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBInitStatus FrameBuffer::openSecondaryWindow(DialogContainer& container,
                                              string_view title, BufferType type,
                                              Common::Size size,
                                              Common::Size minSize)
{
  // Fullscreen and multiple windows don't mix (see toggleFullscreen())
  if(fullScreen())
  {
    showTextMessage("Not available in fullscreen mode");
    return FBInitStatus::FailNotSupported;
  }

  // First call for this container: give it its own window, kept (hidden, not
  // destroyed) across close/re-open, so a later call reuses it
  if(container.myWindow == &myPrimaryWindow)
  {
    WindowState& win = myWindows.emplace_back();
    win.backend = MediaFactory::createVideoBackend(myOSystem);
    win.msgHandler = std::make_unique<FBMessageHandler>(*this, myOSystem, win);
    win.backend->queryHardware(myFullscreenDisplays, myWindowedDisplays, myRenderers);
    container.myWindow = &win;
    win.container = &container;
  }
  WindowState& win = *container.myWindow;

  const FBInitStatus status = createDisplay(win, title, type, size);
  if(status == FBInitStatus::Success)
  {
    setWindowMinSize(win, minSize);

    container.reStack();
    win.backend->setWindowVisible(true);
    win.active = true;

    // The memory-view window redraws every emulation frame, so presenting it
    // must never block on vsync, which could stall the primary window's
    // pacing.  The TIA window redraws only when dirty, so keeps normal vsync.
    win.vsyncAlwaysOff = (type == BufferType::MemViewWindow);
    win.backend->setVSyncEnabled(!win.vsyncAlwaysOff);
  }

  return status;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::resizeSecondaryWindow(DialogContainer& container,
                                        int width, int height)
{
  if(container.myWindow == &myPrimaryWindow || !container.myWindow->active)
    return false;

  return liveResize(*container.myWindow, width, height) && container.applyResize();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::settleSecondaryWindow(DialogContainer& container)
{
  if(container.myWindow == &myPrimaryWindow || !container.myWindow->active)
    return;

  WindowState& win = *container.myWindow;

  win.backend->endLiveResize();
  // endLiveResize() just restored the backend's normal vsync setting; put
  // the always-off override back for a window that needs it
  if(win.vsyncAlwaysOff)
    win.backend->setVSyncEnabled(false);

  // Restoring vsync disturbs the frame already on screen, so put a correct one
  // up now; see resizeSettled()
  updateContainer(win, container, UpdateMode::RERENDER);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::renderSecondaryWindow(DialogContainer& container, UpdateMode mode)
{
  if(container.myWindow == &myPrimaryWindow || !container.myWindow->active)
    return;

  updateContainer(*container.myWindow, container, mode);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::closeSecondaryWindow(DialogContainer& container)
{
  if(container.myWindow == &myPrimaryWindow || !container.myWindow->active)
    return;

  // Keep the backend and surfaces alive for a fast re-open; just hide it
  container.myWindow->backend->setWindowVisible(false);
  container.myWindow->active = false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::destroySecondaryWindow(DialogContainer& container)
{
  // Surfaces are declared after the backend, so they go first
  std::erase_if(myWindows, [this, &container](const WindowState& win) {
    return &win != &myPrimaryWindow && win.container == &container;
  });
  container.myWindow = &myPrimaryWindow;
}
#endif  // GUI_SUPPORT

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::secondaryWindowOpen() const
{
  for(const WindowState& win: myWindows)
    if(&win != &myPrimaryWindow && win.active)
      return true;
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 FrameBuffer::primaryWindowId() const
{
  return myPrimaryWindow.backend->windowId();
}

#ifdef GUI_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::updateContainer(WindowState& win, DialogContainer& container, UpdateMode mode)
{
  const bool forceRedraw = (mode == UpdateMode::REDRAW);
  bool redraw = forceRedraw;

  // Tick first: it can request a render (e.g. a tooltip appearing, or a
  // widget that updated its own surfaces), which belongs in this frame
  container.tick();

  const bool rerender = (mode == UpdateMode::REDRAW || mode == UpdateMode::RERENDER
                         || win.pendingRender);
  win.pendingRender = false;

  redraw |= container.needsRedraw();
  if(redraw)
    container.draw(forceRedraw);
  else if(rerender)
    container.render();

  // Draw any pending messages, last, so they're on top (see update())
  if(win.msgHandler->isShown())
    redraw |= win.msgHandler->draw();

  if(redraw || rerender)
    win.backend->renderToScreen();
}
#endif  // GUI_SUPPORT

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::updateInEmulationMode(float framesPerSecond)
{
  updateInEmulationMode(myPrimaryWindow, framesPerSecond);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::updateInEmulationMode(WindowState& win, float framesPerSecond)
{
  // Update method that is specifically tailored to emulation mode
  //
  // We don't worry about selective rendering here; the rendering
  // always happens at the full framerate

  renderTIA();

  // Show any messages enqueued from the emulation worker thread (e.g. AR
  // Supercharger load notifications) before drawing them this frame
  myPrimaryWindow.msgHandler->drainPending();

  // Show frame statistics
  if(myPrimaryWindow.msgHandler->statsShown())
    myPrimaryWindow.msgHandler->drawStats(framesPerSecond);

  myPrimaryWindow.msgHandler->onEmulationFrame();

  // Draw any pending messages
  if(win.msgHandler->isShown())
    win.msgHandler->draw();

  // Push buffers to screen
  win.backend->renderToScreen();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::showTextMessage(string_view message,
                                  MessagePosition position, bool force) const
{
#ifdef GUI_SUPPORT
  myPrimaryWindow.msgHandler->showText(message, position, force);
#else
  if(myPrimaryWindow.backend && (force || myOSystem.settings().getBool("uimessages")))
    myPrimaryWindow.backend->showMessage(message);
#endif  // GUI_SUPPORT
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::showGaugeMessage(string_view message, string_view valueText,
                                   float value, float minValue, float maxValue) const
{
#ifdef GUI_SUPPORT
  myPrimaryWindow.msgHandler->showGauge(message, valueText, value, minValue, maxValue);
#else
  if(myPrimaryWindow.backend && (myOSystem.settings().getBool("uimessages")))
    myPrimaryWindow.backend->showGaugeMessage(message, valueText, value, minValue, maxValue);
#endif  // GUI_SUPPORT
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::messageShown() const
{
  return myPrimaryWindow.msgHandler->isShown();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleFrameStats(bool toggle)
{
  if(toggle)
    myPrimaryWindow.msgHandler->showStats(!myPrimaryWindow.msgHandler->statsEnabled());
  myOSystem.settings().setValue(
    myOSystem.settings().getBool("dev.settings") ? "dev.stats" : "plr.stats",
    myPrimaryWindow.msgHandler->statsEnabled());

  showTextMessage(std::format("Console info {}",
    myPrimaryWindow.msgHandler->statsEnabled() ? "enabled" : "disabled"));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::showFrameStats(bool enable) const
{
  myPrimaryWindow.msgHandler->showStats(enable);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::enableMessages(bool enable)
{
  myPrimaryWindow.msgHandler->enable(enable);
  if(!enable)
  {
    // Update immediately
    if(myOSystem.eventHandler().state() == EventHandlerState::EMULATION)
      renderTIA();
    else
      update();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setPauseDelay() const
{
  myPrimaryWindow.msgHandler->setPauseDelay();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
shared_ptr<FBSurface> FrameBuffer::allocateSurface(
    WindowState& win, int w, int h, ScalingInterpolation inter, const uInt32* data)
{
  win.surfaceList.push_back(win.backend->createSurface(w, h, inter, data));
  return win.surfaceList.back();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::deallocateSurface(WindowState& win, const shared_ptr<FBSurface>& surface)
{
  if(surface)
    win.surfaceList.remove(surface);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::resetSurfaces(WindowState& win)
{
  for(const auto& surface: win.surfaceList)
    surface->reload();

  update(win, UpdateMode::REDRAW); // force full update
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::renderTIA(bool doClear, bool shade)
{
  if(doClear)
    clear();  // TODO - test this: it may cause slowdowns on older systems

  myTIASurface->render(shade);
  if(myBezel)
    myBezel->render();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setTIAPalette(const PaletteArray& rgb_palette)
{
  // Hoist the shift values, as the surface format is constant
  const uInt32 rShift = std::countr_zero(rMask());
  const uInt32 gShift = std::countr_zero(gMask());
  const uInt32 bShift = std::countr_zero(bMask());
  const uInt32 aMask_ = aMask();  // fully transparent; no alpha in RGB palette

  // Create a TIA palette from the raw RGB data
  PaletteArray tia_palette = {0};
  for(int i = 0; i < 256; ++i)
  {
    const uInt32 rgb = rgb_palette[i];
    tia_palette[i] = aMask_
                   | (((rgb >> 16U) & 0xFFU) << rShift)
                   | (((rgb >>  8U) & 0xFFU) << gShift)
                   | (( rgb        & 0xFFU) << bShift);
  }

  if(myOSystem.rawStream())
    myOSystem.rawStream()->setPalette(rgb_palette);

  // Remember the TIA palette; place it at the beginning of the full palette
  std::copy_n(tia_palette.begin(), tia_palette.size(), myFullPalette.begin());

  // Let the TIA surface know about the new palette
  myTIASurface->setPalette(tia_palette, rgb_palette);

  // Since the UI palette shares the TIA palette, we need to update it too
  setUIPalette();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setUIPalette()
{
  const Settings& settings = myOSystem.settings();
  const string& key = settings.getBool("altuipalette") ? "uipalette2" : "uipalette";
  // Set palette for UI (upper area of full palette)
  const UIPaletteArray& ui_palette =
     (settings.getString(key) == "classic") ? ourClassicUIPalette :
     (settings.getString(key) == "light")   ? ourLightUIPalette :
     (settings.getString(key) == "dark")    ? ourDarkUIPalette :
      ourStandardUIPalette;

  // Hoist the shift values, as the surface format is constant
  const uInt32 rShift = std::countr_zero(rMask());
  const uInt32 gShift = std::countr_zero(gMask());
  const uInt32 bShift = std::countr_zero(bMask());
  const uInt32 aMask_ = aMask();

  for(auto i = 0UZ; i < ui_palette.size(); ++i)
  {
    const uInt32 rgb = ui_palette[i];
    myFullPalette[kColor + i] = aMask_
                              | (((rgb >> 16U) & 0xFFU) << rShift)
                              | (((rgb >>  8U) & 0xFFU) << gShift)
                              | (( rgb        & 0xFFU) << bShift);
  }
  setDisasmPalette();  // fills disasm slots and calls FBSurface::setPalette
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setDisasmPalette()
{
  const Settings& settings = myOSystem.settings();
  const string& key = settings.getBool("altuipalette") ? "uipalette2" : "uipalette";
  const string& name = settings.getString(key);
  const bool isDark = (name == "dark" || name == "classic");
  const DisasmPaletteArray& dp = isDark ? ourDarkDisasmPalette : ourStandardDisasmPalette;

  const uInt32 rShift = std::countr_zero(rMask());
  const uInt32 gShift = std::countr_zero(gMask());
  const uInt32 bShift = std::countr_zero(bMask());
  const uInt32 aMask_ = aMask();

  for(auto i = 0UZ; i < dp.size(); ++i)
  {
    const uInt32 rgb = dp[i];
    myFullPalette[kUINColors + i] = aMask_
                                  | (((rgb >> 16U) & 0xFFU) << rShift)
                                  | (((rgb >>  8U) & 0xFFU) << gShift)
                                  | (( rgb        & 0xFFU) << bShift);
  }
  FBSurface::setPalette(myFullPalette);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::stateChanged(EventHandlerState state)
{
  // Prevent removing state change messages (brand-new ones survive transitions)
  if(!myPrimaryWindow.msgHandler->msgJustShown())
    myPrimaryWindow.msgHandler->hide();
  update(); // update immediately
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string_view FrameBuffer::getDisplayKey(BufferType bufferType)
{
  // save current window's display and position
  switch(bufferType)
  {
    case BufferType::Launcher:
      return "launcherdisplay";

    case BufferType::Emulator:
      return "display";

    #ifdef DEBUGGER_SUPPORT
    case BufferType::Debugger:
      return "dbg.display";

    case BufferType::TiaWindow:
      return "tiawindow.display";

    case BufferType::MemViewWindow:
      return "memview.display";
    #endif

    default:
      return "";
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string_view FrameBuffer::getPositionKey(BufferType bufferType)
{
  // save current window's display and position
  switch(bufferType)
  {
    case BufferType::Launcher:
      return "launcherpos";

    case BufferType::Emulator:
      return  "windowedpos";

    #ifdef DEBUGGER_SUPPORT
    case BufferType::Debugger:
      return "dbg.pos";

    case BufferType::TiaWindow:
      return "tiawindow.pos";

    case BufferType::MemViewWindow:
      return "memview.pos";
    #endif

    default:
      return "";
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::savePosition(const FBBackend& backend, BufferType type) const
{
  myOSystem.settings().setValue(
    getDisplayKey(type), backend.getCurrentDisplayID());
  if(backend.isCurrentWindowPositioned())
    myOSystem.settings().setValue(
      getPositionKey(type), backend.getCurrentWindowPos());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::saveCurrentWindowPosition(const WindowState& win) const
{
  if(win.backend)
    savePosition(*win.backend, win.bufferType);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::saveWindowPosition(uInt32 windowId) const
{
  // Each window keeps its own position/display keys
  for(const WindowState& win: myWindows)
    if(win.backend && win.backend->windowId() == windowId)
    {
      saveCurrentWindowPosition(win);
      return;
    }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::handlePixelSizeChanged(uInt32 windowId)
{
  for(WindowState& win: myWindows)
  {
    if(!win.backend || win.backend->windowId() != windowId)
      continue;

    if(!win.backend->refreshPixelDensity())
      return;

    // Reloading rebuilds each surface's blitter at the new scale
    if(&win == &myPrimaryWindow)
    {
      resetSurfaces(win);
      return;
    }

    // update() only draws the primary window; a secondary window draws its
    // own container (skipped while it is hidden)
    for(const auto& surface: win.surfaceList)
      surface->reload();
  #ifdef GUI_SUPPORT
    if(win.container)
      renderSecondaryWindow(*win.container, UpdateMode::REDRAW);
  #endif
    return;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::saveConfig(Settings& settings) const
{
  // Save the last windowed position and display of every window on shutdown
  // (a hidden secondary window keeps its backend alive, so it needs saving too)
  for(const WindowState& win: myWindows)
    saveCurrentWindowPosition(win);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setFullscreen(WindowState& win, bool enable)
{
#ifdef WINDOWED_SUPPORT
  // Switching between fullscreen and windowed modes will invariably mean
  // that the 'window' resolution changes.  Currently, dialogs are not
  // able to resize themselves when they are actively being shown
  // (they would have to be closed and then re-opened, etc).
  // For now, we simply disallow screen switches in such modes
  switch(myOSystem.eventHandler().state())
  {
    case EventHandlerState::EMULATION:
    case EventHandlerState::PAUSE:
      break; // continue with processing (aka, allow a mode switch)
    case EventHandlerState::DEBUGGER:
    case EventHandlerState::LAUNCHER:
    #ifdef GUI_SUPPORT
      if(myOSystem.eventHandler().overlay().baseDialogIsActive())
        break; // allow a mode switch when there is only one dialog
    #endif
      [[fallthrough]];
    default:
      return;
  }

  myOSystem.settings().setValue("fullscreen", enable);
  saveCurrentWindowPosition(win);
  applyVideoMode(win);
#endif  // WINDOWED_SUPPORT
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleFullscreen(bool toggle)
{
  toggleFullscreen(myPrimaryWindow, toggle);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleFullscreen(WindowState& win, bool toggle)
{
  const EventHandlerState state = myOSystem.eventHandler().state();

  switch(state)
  {
    case EventHandlerState::LAUNCHER:
    case EventHandlerState::EMULATION:
    case EventHandlerState::PAUSE:
    case EventHandlerState::DEBUGGER:
    {
      const bool isFullscreen = toggle ? !fullScreen() : fullScreen();

      // Fullscreen and multiple windows don't mix (see also
      // openSecondaryWindow())
      if(isFullscreen && secondaryWindowOpen())
      {
        showTextMessage("Fullscreen not available while other windows are open");
        break;
      }
      setFullscreen(win, isFullscreen);

      if(state != EventHandlerState::LAUNCHER)
      {
        const string_view state_str = isFullscreen ? "enabled" : "disabled";

        if(state != EventHandlerState::DEBUGGER)
        {
          const string msg = isFullscreen
            ? std::format("Fullscreen {} ({} Hz, Zoom {}%)",
                state_str, win.backend->refreshRate(),
                I32(round(win.vidMode.zoom * 100)))
            : std::format("Fullscreen {} (Zoom {}%)",
                state_str,
                I32(round(win.vidMode.zoom * 100)));
          showTextMessage(msg);
        }
        else
          showTextMessage(std::format("Fullscreen {}", state_str));
      }
      break;
    }
    default:
      break;
  }
}

#ifdef ADAPTABLE_REFRESH_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleAdaptRefresh(bool toggle)
{
  toggleAdaptRefresh(myPrimaryWindow, toggle);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleAdaptRefresh(WindowState& win, bool toggle)
{
  bool isAdaptRefresh = myOSystem.settings().getInt("tia.fs_refresh");

  if(toggle)
    isAdaptRefresh = !isAdaptRefresh;

  if(win.bufferType == BufferType::Emulator)
  {
    if(toggle)
    {
      myOSystem.settings().setValue("tia.fs_refresh", isAdaptRefresh);
      // issue a complete framebuffer re-initialization
      myOSystem.createFrameBuffer();
    }

    showTextMessage(std::format("Adapt refresh rate {} ({} Hz)",
      isAdaptRefresh ? "enabled" : "disabled",
      win.backend->refreshRate()));
  }
}
#endif  // ADAPTABLE_REFRESH_SUPPORT

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::changeOverscan(int direction)
{
  if(fullScreen())
  {
    const int oldOverscan = myOSystem.settings().getInt("tia.fs_overscan");
    const int overscan = BSPF::clamp(oldOverscan + direction, 0, 10);

    if(overscan != oldOverscan)
    {
      myOSystem.settings().setValue("tia.fs_overscan", overscan);

      // issue a complete framebuffer re-initialization
      myOSystem.createFrameBuffer();
    }

    const string val = overscan
      ? std::format("{}{}{}", overscan > 0 ? "+" : "", overscan, "%")
      : "Off";
    myOSystem.frameBuffer().showGaugeMessage("Overscan", val, overscan, 0, 10);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::switchVideoMode(int direction)
{
  switchVideoMode(myPrimaryWindow, direction);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::switchVideoMode(WindowState& win, int direction)
{
  // Only applicable when in TIA/emulation mode
  if(!inTIAMode(win))
    return;

  if(!fullScreen())
  {
    // Windowed TIA modes support variable zoom levels
    auto zoom = DBL(myOSystem.settings().getFloat("tia.zoom"));
    if(direction == +1)       zoom += ZOOM_STEPS;
    else if(direction == -1)  zoom -= ZOOM_STEPS;

    // Make sure the level is within the allowable desktop size
    zoom = BSPF::clampw(zoom, supportedTIAMinZoom(), supportedTIAMaxZoom());
    myOSystem.settings().setValue("tia.zoom", zoom);
  }
  else
  {
    // In fullscreen mode, there are only two modes, so direction
    // is irrelevant
    if(direction == +1 || direction == -1)
    {
      const bool stretch = myOSystem.settings().getBool("tia.fs_stretch");
      myOSystem.settings().setValue("tia.fs_stretch", !stretch);
    }
  }

  saveCurrentWindowPosition(win);
  if(!direction || applyVideoMode(win) == FBInitStatus::Success)
  {
    if(fullScreen())
      showTextMessage(win.vidMode.description);
    else
      showGaugeMessage("Zoom", win.vidMode.description,
                       FLT(win.vidMode.zoom),
                       FLT(supportedTIAMinZoom()),
                       FLT(supportedTIAMaxZoom()));
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleBezel(bool toggle)
{
  toggleBezel(myPrimaryWindow, toggle);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleBezel(WindowState& win, bool toggle)
{
  bool enabled = myOSystem.settings().getBool("bezel.show");

  if(toggle && win.bufferType == BufferType::Emulator)
  {
    if(!fullScreen() && !myOSystem.settings().getBool("bezel.windowed"))
    {
      myOSystem.frameBuffer().showTextMessage("Bezels in windowed mode are not enabled");
      return;
    }
    else
    {
      enabled = !enabled;
      myOSystem.settings().setValue("bezel.show", enabled);
      if(!myBezel->load() && enabled)
      {
        myOSystem.settings().setValue("bezel.show", !enabled);
        return;
      }
      else
      {
        // Determine possible TIA windowed zoom levels
        const auto currentTIAZoom = DBL(myOSystem.settings().getFloat("tia.zoom"));
        myOSystem.settings().setValue("tia.zoom",
          BSPF::clamp(currentTIAZoom, supportedTIAMinZoom(), supportedTIAMaxZoom()));

        saveCurrentWindowPosition(win);
        applyVideoMode(win);
      }
    }
  }
  myOSystem.frameBuffer().showTextMessage(enabled ? "Bezel enabled" : "Bezel disabled");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
DialogContainer* FrameBuffer::containerForWindowId(uInt32 id) const
{
  if(id == 0)
    return nullptr;

  for(const WindowState& win: myWindows)
    if(&win != &myPrimaryWindow && win.active && win.backend && windowId(win) == id)
      return win.container;

  return nullptr;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::inTIAMode(const WindowState& win) const
{
  return &win == &myPrimaryWindow && myOSystem.eventHandler().inTIAMode();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBInitStatus FrameBuffer::applyVideoMode(WindowState& win)
{
  // Update display size, in case windowed/fullscreen mode has changed
  const Settings& s = myOSystem.settings();
  const int ID = displayId(win); // TODO SDL 3:

  if(s.getBool("fullscreen"))
    myVidModeHandler.setDisplaySize(myFullscreenDisplays[ID], true);
  else
    myVidModeHandler.setDisplaySize(myAbsDesktopSize[ID], false);

  const bool tiaMode = inTIAMode(win);

#ifdef IMAGE_SUPPORT
  if(tiaMode)
    myBezel->load();
#endif

  // Build the new mode based on current settings, from this window's own
  // image size (another window may have set the handler's since)
  myVidModeHandler.setImageSize(win.imageSize);
  const VideoModeHandler::Mode& mode
    = myVidModeHandler.buildMode(s, tiaMode, myBezel->info());
  if(mode.imageR.size() > mode.screenS)
    return FBInitStatus::FailTooLarge;

  // Changing the video mode can take some time, during which the last
  // sound played may get 'stuck'
  // So we pause the sound until the operation completes
  const bool oldPauseState = myOSystem.sound().pause(true);
  FBInitStatus status = FBInitStatus::FailNotSupported;

  // Guard against the SDL event-watch hook re-entering update() while the
  // backend pumps events from inside window/renderer creation (see
  // myInVideoMode); critical for the companion TIA window whose renderer does
  // not exist yet at this point
  myInVideoMode = true;
  const bool modeApplied = win.backend->setVideoMode(mode,
      myOSystem.settings().getInt(getDisplayKey(win.bufferType)),
      myOSystem.settings().getPoint(getPositionKey(win.bufferType)));
  myInVideoMode = false;

  if(modeApplied)
  {
    win.vidMode = mode;
    status = FBInitStatus::Success;

    // A completed mode change supersedes any in-progress interactive resize, so
    // a size still pending from the previous mode (launcher/debugger) can't
    // leak into this one
    win.liveResizePending = false;

    // Going windowed, setVideoMode() cleared the window's minimum; the owner
    // only sets it when it takes the window (createDisplay()), so put it back
    if(!mode.fullscreen && win.minSize.valid())
      win.backend->setWindowMinSize(win.minSize);

    // Did we get the requested fullscreen state?
    myOSystem.settings().setValue("fullscreen", fullScreen());

    // Inform TIA surface about new mode, and update TIA settings
    if(tiaMode)
    {
      myTIASurface->initialize(myOSystem.console(), win.vidMode);
      if(fullScreen())
        myOSystem.settings().setValue("tia.fs_stretch",
          win.vidMode.stretch == VideoModeHandler::Mode::Stretch::Fill);
      else
        myOSystem.settings().setValue("tia.zoom", win.vidMode.zoom);

      myBezel->apply();
    }

    resetSurfaces(win);
    setCursorState(win);

  #ifdef GUI_SUPPORT
    fitDialogFont(win);
  #endif

    win.pendingRender = true;
  }
  else
    Logger::error("ERROR: Couldn't initialize video subsystem");

  // Restore sound settings
  myOSystem.sound().pause(oldPauseState);

  return status;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double FrameBuffer::maxWindowZoom() const
{
  const uInt32 display = displayId(myPrimaryWindow, BufferType::Emulator);
  double multiplier = 1;

  for(;;)
  {
    // Figure out the zoomed size of the window (incl. the bezel)
    const uInt32 width  = DBL(TIAConstants::viewableWidth)  * myBezel->ratioW() * multiplier;
    const uInt32 height = DBL(TIAConstants::viewableHeight) * myBezel->ratioH() * multiplier;

    if((width > myAbsDesktopSize.at(display).w) ||
       (height > myAbsDesktopSize.at(display).h))
      break;

    multiplier += ZOOM_STEPS;
  }
  return multiplier > 1 ? multiplier - ZOOM_STEPS : 1;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setCursorState()
{
  setCursorState(myPrimaryWindow);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::setCursorState(WindowState& win)
{
  myGrabMouse = myOSystem.settings().getBool("grabmouse");
  // Always grab mouse in emulation (if enabled) and emulating a controller
  // that always uses the mouse
  const bool emulation =
      myOSystem.eventHandler().state() == EventHandlerState::EMULATION;
  const bool usesLightgun = emulation && myOSystem.hasConsole() ?
    myOSystem.console().leftController().type() == Controller::Type::Lightgun ||
    myOSystem.console().rightController().type() == Controller::Type::Lightgun : false;
  // Show/hide cursor in UI/emulation mode based on 'cursor' setting
  uInt32 cursor = myOSystem.settings().getInt("cursor");

  // Always enable cursor in lightgun games
  if (usesLightgun && !myGrabMouse)
    cursor |= 1U;  // +Emulation

  // The cursor is application-wide, and a secondary window always shows it
  // while the pointer is inside, whatever state the main window is in
  if(containerForWindowId(myOSystem.eventHandler().currentWindowId()) != nullptr)
    cursor = 3U;

  switch(cursor)
  {
    case 0:                   // -UI, -Emulation
      showCursor(false);
      break;
    case 1:
      showCursor(emulation);  // -UI, +Emulation
      break;
    case 2:                   // +UI, -Emulation
      showCursor(!emulation);
      break;
    case 3:
      showCursor(true);       // +UI, +Emulation
      break;
    default:
      break;
  }

  myGrabMouse &= grabMouseAllowed();
  win.backend->grabMouse(myGrabMouse);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::enableTextEvents(bool enable)
{
  enableTextEvents(myPrimaryWindow, enable);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::enableTextEvents(WindowState& win, bool enable)
{
  win.backend->enableTextEvents(enable);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::grabMouseAllowed()
{
  // Allow grabbing mouse in emulation (if enabled) and emulating a controller
  // that always uses the mouse
  const bool emulation =
    myOSystem.eventHandler().state() == EventHandlerState::EMULATION;
  const bool analog = myOSystem.hasConsole() ?
    (myOSystem.console().leftController().usesMouse() ||
     myOSystem.console().rightController().usesMouse()) : false;
  const bool usesLightgun = emulation && myOSystem.hasConsole() ?
    myOSystem.console().leftController().type() == Controller::Type::Lightgun ||
    myOSystem.console().rightController().type() == Controller::Type::Lightgun : false;
  const bool alwaysUseMouse = BSPF::equalsIgnoreCase("always", myOSystem.settings().getString("usemouse"));

  // Disable grab while cursor is shown in emulation
  const bool cursorHidden = !(U32(myOSystem.settings().getInt("cursor")) & 1U);

  return emulation && (analog || usesLightgun || alwaysUseMouse) && cursorHidden;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::enableGrabMouse(bool enable)
{
  myGrabMouse = enable;
  setCursorState();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FrameBuffer::toggleGrabMouse(bool toggle)
{
  bool oldState = myGrabMouse = myOSystem.settings().getBool("grabmouse");

  if(toggle)
  {
    if(grabMouseAllowed())
    {
      myGrabMouse = !myGrabMouse;
      myOSystem.settings().setValue("grabmouse", myGrabMouse);
      setCursorState();
    }
  }
  else
    oldState = !myGrabMouse; // display current state

  myOSystem.frameBuffer().showTextMessage(oldState != myGrabMouse ? myGrabMouse
                                          ? "Grab mouse enabled" : "Grab mouse disabled"
                                          : "Grab mouse not allowed");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::updateTheme()
{
  return updateTheme(myPrimaryWindow);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FrameBuffer::updateTheme(WindowState& win)
{
  if(myOSystem.settings().getBool("autouipalette"))
  {
    const bool darkTheme = myOSystem.settings().getBool("altuipalette");

    if((win.backend->isLightTheme() && darkTheme) ||
       (win.backend->isDarkTheme() && !darkTheme))
    {
      myOSystem.settings().setValue("altuipalette", !darkTheme);
      return true;
    }
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
/*
  Palette is defined as follows:
    *** Base colors ***
    kColor            Normal foreground color (non-text)
    kBGColor          Normal background color (non-text)
    kBGColorLo        Disabled background color dark (non-text)
    kBGColorHi        Disabled background color light (non-text)
    kShadowColor      Item is disabled (unused)
    *** Text colors ***
    kTextColor        Normal text color
    kTextColorHi      Highlighted text color
    kTextColorEm      Emphasized text color
    kTextColorInv     Color for selected text
    kTextColorLink    Color for links
    *** UI elements (dialog and widgets) ***
    kDlgColor         Dialog background
    kWidColor         Widget background
    kWidColorHi       Widget highlight color
    kWidFrameColor    Border for currently selected widget
    *** Button colors ***
    kBtnColor         Normal button background
    kBtnColorHi       Highlighted button background
    kBtnBorderColor,
    kBtnBorderColorHi,
    kBtnTextColor     Normal button font color
    kBtnTextColorHi   Highlighted button font color
    *** Checkbox colors ***
    kCheckColor       Color of 'X' in checkbox
    *** Scrollbar colors ***
    kScrollColor      Normal scrollbar color
    kScrollColorHi    Highlighted scrollbar color
    *** Debugger colors ***
    kDbgChangedColor      Background color for changed cells
    kDbgChangedTextColor  Text color for changed cells
    kDbgColorHi           Highlighted color in debugger data cells
    kDbgColorRed          Red color in debugger
    *** Slider colors ***
    kSliderColor          Enabled slider
    kSliderColorHi        Focussed slider
    kSliderBGColor        Enabled slider background
    kSliderBGColorHi      Focussed slider background
    kSliderBGColorLo      Disabled slider background
    *** Other colors ***
    kColorInfo            TIA output position color
    kColorTitleBar        Title bar color
    kColorTitleText       Title text color
*/
UIPaletteArray FrameBuffer::ourStandardUIPalette = {
  { 0x686868, 0x000000, 0xa38c61, 0xdccfa5, 0x404040,           // base
    0x000000, 0xac3410, 0x9f0000, 0xf0f0cf, 0xac3410,           // text
    0xc9af7c, 0xf0f0cf, 0xd55941, 0xc80000,                     // UI elements
    0xac3410, 0xd55941, 0x686868, 0xdccfa5, 0xf0f0cf, 0xf0f0cf, // buttons
    0xac3410,                                                   // checkbox
    0xac3410, 0xd55941,                                         // scrollbar
    0xc80000, 0xffff80, 0xc8c8ff, 0xc80000,                     // debugger
    0xac3410, 0xd55941, 0xdccfa5, 0xf0f0cf, 0xa38c61,           // slider
    0xffffff, 0xac3410, 0xf0f0cf                                // other
  }
};

UIPaletteArray FrameBuffer::ourClassicUIPalette = {
  { 0x686868, 0x000000, 0x404040, 0x404040, 0x404040,           // base
    0x20a020, 0x00ff00, 0xc80000, 0x000000, 0x00ff00,           // text
    0x000000, 0x000000, 0x00ff00, 0xc80000,                     // UI elements
    0x000000, 0x000000, 0x686868, 0x00ff00, 0x20a020, 0x00ff00, // buttons
    0x20a020,                                                   // checkbox
    0x20a020, 0x00ff00,                                         // scrollbar
    0xc80000, 0x00ff00, 0xc8c8ff, 0xc80000,                     // debugger
    0x20a020, 0x00ff00, 0x404040, 0x686868, 0x404040,           // slider
    0x00ff00, 0x20a020, 0x000000                                // other
  }
};

UIPaletteArray FrameBuffer::ourLightUIPalette = {
  { 0x808080, 0x000000, 0xc0c0c0, 0xe1e1e1, 0x333333,           // base
    0x000000, 0xBDDEF9, 0x0078d7, 0x000000, 0x005aa1,           // text
    0xf0f0f0, 0xffffff, 0x0078d7, 0x0f0f0f,                     // UI elements
    0xe1e1e1, 0xe5f1fb, 0x808080, 0x0078d7, 0x000000, 0x000000, // buttons
    0x333333,                                                   // checkbox
    0xc0c0c0, 0x808080,                                         // scrollbar
    0xffc0c0, 0x000000, 0xe00000, 0xc00000,                     // debugger
    0x333333, 0x0078d7, 0xc0c0c0, 0xffffff, 0xc0c0c0,           // slider 0xBDDEF9| 0xe1e1e1 | 0xffffff
    0xffffff, 0x333333, 0xf0f0f0                                // other
  }
};

UIPaletteArray FrameBuffer::ourDarkUIPalette = {
  { 0x646464, 0xc0c0c0, 0x3c3c3c, 0x282828, 0x989898,           // base
    0xc0c0c0, 0x1567a5, 0x0064b7, 0xc0c0c0, 0x1d92e0,           // text
    0x202020, 0x000000, 0x0059a3, 0xb0b0b0,                     // UI elements
    0x282828, 0x00467f, 0x646464, 0x0059a3, 0xc0c0c0, 0xc0c0c0, // buttons
    0x989898,                                                   // checkbox
    0x3c3c3c, 0x646464,                                         // scrollbar
    0x7f2020, 0xc0c0c0, 0xe00000, 0xc00000,                     // debugger
    0x989898, 0x0059a3, 0x3c3c3c, 0x000000, 0x3c3c3c,           // slider
    0x000000, 0x404040, 0xc0c0c0                                // other
  }
};

// Disassembly palettes, in kDisasmBlack..kDisasmWhite entry order
// "standard": muted shades readable on light UI backgrounds (Standard, Light)
DisasmPaletteArray FrameBuffer::ourStandardDisasmPalette = {{
  0x202020,  // Black
  0xbb1100,  // Red
  0xcc5500,  // Orange
  0xaa7700,  // Yellow  (amber)
  0x558800,  // Lime
  0x226600,  // Green
  0x006666,  // Teal
  0x007799,  // Cyan
  0x2255cc,  // Blue
  0x333399,  // Indigo
  0x6633aa,  // Violet
  0x882288,  // Magenta
  0xaa2266,  // Pink
  0x774422,  // Brown
  0x666666,  // Gray
  0xf0f0f0,  // White
}};
// "dark": vivid shades readable on dark UI backgrounds (Classic, Dark)
DisasmPaletteArray FrameBuffer::ourDarkDisasmPalette = {{
  0x101010,  // Black
  0xff6060,  // Red
  0xff9944,  // Orange
  0xffdd00,  // Yellow
  0xaaff44,  // Lime
  0x44dd44,  // Green
  0x22ddbb,  // Teal
  0x44ddff,  // Cyan
  0x6699ff,  // Blue
  0x8888ff,  // Indigo
  0xbb77ff,  // Violet
  0xff66ff,  // Magenta
  0xff66aa,  // Pink
  0xcc8855,  // Brown
  0xaaaaaa,  // Gray
  0xffffff,  // White
}};
