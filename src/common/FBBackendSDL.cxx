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

#include <cmath>
#include <climits>

#include "bspf.hxx"
#include "Logger.hxx"

#include "Console.hxx"
#include "OSystem.hxx"
#include "Settings.hxx"

#include "ThreadDebugging.hxx"
#include "Television.hxx"
#include "TVGeometry.hxx"
#include "FBSurfaceSDL.hxx"
#include "FBBackendSDL.hxx"

#ifndef BSPF_MACOS
  #include "stella_icon.hxx"
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBBackendSDL::FBBackendSDL(OSystem& osystem)
  : myOSystem{osystem}
{
  ASSERT_MAIN_THREAD;

  // Initialize SDL context
  SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "unaware");
  // X11 _NET_WM_SYNC_REQUEST: the WM waits for our frame before advancing an
  // interactive resize, so a left/top edge drag cannot outrun the contents.
  // Named literally, since SDL_HINT_VIDEO_X11_ENABLE_XSYNC_EXT only exists
  // from SDL 3.4.10
  SDL_SetHint("SDL_VIDEO_X11_ENABLE_XSYNC_EXT", "1");
  if(!SDL_InitSubSystem(SDL_INIT_VIDEO))
  {
    throw std::runtime_error(
      std::format("ERROR: Couldn't initialize SDL: {}", SDL_GetError()));
  }
  Logger::debug("FBBackendSDL::FBBackendSDL SDL_Init()");

  // Resolve the live-resize facts now: this runs before any other subsystem
  // (see the note in OSystem::create), and X11 and Wayland disagree
  LiveResize::initialize(SDL_GetCurrentVideoDriver());
  Logger::info(LiveResize::describe());

  // We need a pixel format for palette value calculations
  // It's done this way (vs directly accessing a FBSurfaceSDL object)
  // since the structure may be needed before any FBSurface's have
  // been created
  myPixelFormat = SDL_GetPixelFormatDetails(SDL_PIXELFORMAT_ARGB8888);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
FBBackendSDL::~FBBackendSDL()
{
  ASSERT_MAIN_THREAD;

  freeGeometryTarget();
  if(myRenderer)
    SDL_DestroyRenderer(myRenderer);
  if(myWindow)
  {
    SDL_SetWindowFullscreen(myWindow, false); // on some systems, a crash occurs
                                              // when destroying fullscreen window
    SDL_DestroyWindow(myWindow);
  }
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::queryHardware(std::unordered_map<uInt32, Common::Size>& fullscreenRes,
                                 std::unordered_map<uInt32, Common::Size>& windowedRes,
                                 VariantList& renderers)
{
  ASSERT_MAIN_THREAD;

  // Get number of displays (for most systems, this will be '1')
  int count = 0;
  SDL_DisplayID* displays = SDL_GetDisplays(&count);
  if(!displays || count == 0)
    return;
  myNumDisplays = static_cast<uInt32>(count);

  // Get the maximum fullscreen and windowed desktop resolutions
  for(uInt32 i = 0; i < myNumDisplays; ++i)
  {
    // Fullscreen mode
    const SDL_DisplayMode* display = SDL_GetDesktopDisplayMode(displays[i]);
    SDL_Rect bounds;
    SDL_GetDisplayBounds(displays[i], &bounds);
    fullscreenRes.try_emplace(displays[i], bounds.w, bounds.h);

    // Windowed mode
    SDL_Rect r{};
    if(SDL_GetDisplayUsableBounds(displays[i], &r))
      windowedRes.try_emplace(displays[i], r.w, r.h);

    constexpr float epsilon = 0.001F;
    int numModes = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(displays[i], &numModes);

    string log = std::format("Supported video modes ({}) for display {} ({}):",
                             numModes, i, SDL_GetDisplayName(displays[i]));
    string lastRes;

    for(const auto* mode: std::span(modes, numModes))
    {
      string res = std::format("{:4}x{:4}", mode->w, mode->h);

      if(lastRes != res)
      {
        Logger::debug(log);
        lastRes = res;
        log = std::format("  {}: ", res);
      }

      const bool isDesktopMode =
        mode->w == bounds.w &&
        mode->h == bounds.h &&
        display != nullptr &&
        std::fabs(mode->refresh_rate - display->refresh_rate) < epsilon;
      log += std::format("{:>7}{}", std::format("{}Hz", mode->refresh_rate),
                         isDesktopMode ? "* " : "  ");
    }
    Logger::debug(log);
    SDL_free(static_cast<void*>(modes));
  }
  SDL_free(displays);

  struct RenderName
  {
    string_view sdlName;
    string_view stellaName;
  };
  // Create name map for all currently known SDL renderers
  static constexpr std::array<RenderName, 10> RENDERER_NAMES = {{
    { "direct3d",   "Direct3D"    },
    { "direct3d11", "Direct3D 11" },
    { "direct3d12", "Direct3D 12" },
    { "opengl",     "OpenGL"      },
    { "opengles",   "OpenGL ES"   },
    { "opengles2",  "OpenGL ES 2" },
    { "metal",      "Metal"       },
    { "vulkan",     "Vulkan"      },
    { "gpu",        "GPU"         },
    { "software",   "Software"    }
  }};

  VarList::push_back(renderers, "Auto", "auto");

  const int numDrivers = SDL_GetNumRenderDrivers();
  for(int i = 0; i < numDrivers; ++i)
  {
    const char* const rendername = SDL_GetRenderDriver(i);
    if(rendername)
    {
      // Map SDL names into nicer Stella names (if available)
      bool found = false;
      for(const auto& render: RENDERER_NAMES)
      {
        if(render.sdlName == rendername)
        {
          VarList::push_back(renderers, render.stellaName, rendername);
          found = true;
          break;
        }
      }
      if(!found)
        VarList::push_back(renderers, rendername, rendername);
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::isCurrentWindowPositioned() const
{
  ASSERT_MAIN_THREAD;

  return myWindow && !fullScreen() && !myCenter;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::Point FBBackendSDL::getCurrentWindowPos() const
{
  ASSERT_MAIN_THREAD;

  Common::Point pos;
  SDL_GetWindowPosition(myWindow, &pos.x, &pos.y);

  return pos;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 FBBackendSDL::getCurrentDisplayID() const
{
  ASSERT_MAIN_THREAD;

  return SDL_GetDisplayForWindow(myWindow);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::setVideoMode(const VideoModeHandler::Mode& mode,
                                uInt32 winIdx, const Common::Point& winPos)
{
  ASSERT_MAIN_THREAD;

  // If not initialized by this point, then immediately fail
  if(SDL_WasInit(SDL_INIT_VIDEO) == 0)
    return false;

  SDL_DisplayID* displayIds = SDL_GetDisplays(nullptr);
  const SDL_DisplayID displayId = winIdx;
  int posX = 0, posY = 0;

  myCenter = myOSystem.settings().getBool("center");
  if(myCenter)
    posX = posY = SDL_WINDOWPOS_CENTERED_DISPLAY(displayId);
  else
  {
    posX = winPos.x;
    posY = winPos.y;

    // Make sure the window is at least partially visibile
    if(displayIds)
    {
      int x0 = INT_MAX, y0 = INT_MAX, x1 = 0, y1 = 0;

      for(int i = myNumDisplays - 1; i >= 0; --i)
      {
        SDL_Rect rect;

        if(SDL_GetDisplayUsableBounds(displayIds[i], &rect))
        {
          x0 = std::min(x0, rect.x);
          y0 = std::min(y0, rect.y);
          x1 = std::max(x1, rect.x + rect.w);
          y1 = std::max(y1, rect.y + rect.h);
        }
      }
      posX = BSPF::clamp(posX, x0 - static_cast<Int32>(mode.screenS.w) + 50, x1 - 50);
      posY = BSPF::clamp(posY, y0 + 50, y1 - 50);
    }
  }

#ifdef ADAPTABLE_REFRESH_SUPPORT
  SDL_DisplayMode adaptedSdlMode{};
  const int gameRefreshRate =
      myOSystem.hasConsole() ? myOSystem.console().gameRefreshRate() : 0;
  const bool shouldAdapt = mode.fullscreen
    && myOSystem.settings().getBool("tia.fs_refresh")
    && gameRefreshRate
    // take care of 59.94 Hz
    && refreshRate() % gameRefreshRate != 0
    && refreshRate() % (gameRefreshRate - 1) != 0;
  const bool adaptRefresh = shouldAdapt &&
      adaptRefreshRate(displayId, adaptedSdlMode);
#else
  const bool adaptRefresh = false;
#endif

  // The window only needs to be recreated when the fullscreen state actually
  // toggles (windowed <-> fullscreen), the target display changes, or the
  // refresh rate is being adapted
  if(myWindow)
  {
    const uInt32 d = getCurrentDisplayID();
    const bool wasFullscreen =
        (SDL_GetWindowFlags(myWindow) & SDL_WINDOW_FULLSCREEN) != 0;

    if(d != displayId || adaptRefresh || mode.fullscreen != wasFullscreen)
    {
      // Renderer has to be destroyed *before* the window gets destroyed to avoid memory leaks
      SDL_DestroyRenderer(myRenderer);
      myRenderer = nullptr;
      SDL_DestroyWindow(myWindow);
      myWindow = nullptr;
    }
  }

  if(myWindow)
  {
    // Reuse the existing window.  In windowed mode resize it to the new mode's
    // size (clearing any minimum left over from a resizable launcher/debugger
    // mode first, so a smaller mode can shrink to fit; the window's owner
    // re-applies its own minimum afterwards).  In fullscreen the window already
    // spans the display and the fullscreen block below keeps it there, so we
    // leave its size/position alone and let the src/dst rects resize the image.
    SDL_SetWindowTitle(myWindow, myScreenTitle.c_str());
    if(!mode.fullscreen)
    {
      SDL_SetWindowMinimumSize(myWindow, 0, 0);
      SDL_SetWindowSize(myWindow, mode.screenS.w, mode.screenS.h);
      SDL_SetWindowPosition(myWindow, posX, posY);
      SDL_SyncWindow(myWindow);
    }
  }
  else
  {
    // Windowed wants redirecting, so the compositor honours our frame-sync
    // acks; fullscreen keeps the bypass and the WM can scan out directly
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR,
                mode.fullscreen ? "1" : "0");

    // Re-create with new properties
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
                          myScreenTitle.c_str());
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, posX);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, posY);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER,
                          mode.screenS.w);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER,
                          mode.screenS.h);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN,
                           true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN,
                           mode.fullscreen);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);

    myWindow = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if(myWindow == nullptr)
    {
      Logger::error(std::format("ERROR: Unable to open SDL window: {}",
                                SDL_GetError()));
      SDL_free(displayIds);
      return false;
    }

    enableTextEvents(myTextEventsEnabled);
    setWindowIcon();
  }

#ifdef ADAPTABLE_REFRESH_SUPPORT
  if(adaptRefresh)
  {
    // Switch to mode for adapted refresh rate
    if(!SDL_SetWindowFullscreenMode(myWindow, &adaptedSdlMode))
    {
      Logger::error("ERROR: Display refresh rate change failed");
    }
    else
    {
      Logger::info(std::format("Display refresh rate changed to {} Hz ({}x{})",
        adaptedSdlMode.refresh_rate, adaptedSdlMode.w, adaptedSdlMode.h));
    }
  }
  else
#endif
  if(mode.fullscreen)
  {
    SDL_Rect r;
    SDL_GetDisplayBounds(displayId, &r);

    // Ensure the window fits entirely inside the target monitor.
    // This prevents SDL from assigning fullscreen to the wrong display.
    SDL_SetWindowSize(myWindow, r.w, r.h);
    // Place the window exactly at the top-left corner of the target monitor.
    // This guarantees the window lies fully inside that monitor.
    SDL_SetWindowPosition(myWindow, r.x, r.y);
    // Activate fullscreen on that monitor.
    // In SDL3 this is borderless fullscreen unless you set a specific mode.
    SDL_SetWindowFullscreenMode(myWindow, nullptr);
    SDL_SetWindowFullscreen(myWindow, true);
  }

  const bool result = createRenderer();  // NOLINT(readability-misleading-indentation)
  if(result)
  {
    // Cache before SDL_ShowWindow: showing the window causes SDL to process
    // X11 _NET_WM_STATE notifications that incorrectly reset the fullscreen flag.
    myIsFullscreen = SDL_GetWindowFlags(myWindow) & SDL_WINDOW_FULLSCREEN;
    SDL_ShowWindow(myWindow);
    SDL_RaiseWindow(myWindow);
    SDL_RenderPresent(myRenderer);  // commit initial blank frame for Wayland
  }

  SDL_free(displayIds);
  return result;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::adaptRefreshRate(SDL_DisplayID displayId,
                                    SDL_DisplayMode& adaptedSdlMode)
{
  ASSERT_MAIN_THREAD;

  const SDL_DisplayMode* sdlMode = SDL_GetCurrentDisplayMode(displayId);

  if(sdlMode == nullptr)
  {
    Logger::error("ERROR: Display mode could not be retrieved");
    return false;
  }

  const int currentRefreshRate = sdlMode->refresh_rate;
  const int wantedRefreshRate =
      myOSystem.hasConsole() ? myOSystem.console().gameRefreshRate() : 0;
  // Take care of rounded refresh rates (e.g. 59.94 Hz)
  const float factor = std::min(
      static_cast<float>(currentRefreshRate) / wantedRefreshRate,
      static_cast<float>(currentRefreshRate) / (wantedRefreshRate - 1));
  // Calculate difference taking care of integer factors (e.g. 100/120)
  float bestDiff = std::abs(factor - std::round(factor)) / factor;
  int numModes = 0;
  bool adapt = false;

  // Display refresh rate should be an integer factor of the game's refresh rate
  // Now find the display mode whose refresh rate is closest to an integer
  // multiple of the target refresh rate. If two modes have the same error, the
  // one matching the current resolution is preferred.
  const float epsilon = 0.001F;  // floating point rounding tolerance
  bool bestSameRes = false;
  SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(displayId, &numModes);

  for(const auto* m: std::span(modes, numModes))
  {
    // Determine nearest integer multiple of desired wantedRefreshRate
    const float nearestInt = std::round(m->refresh_rate / wantedRefreshRate);
    // Compute ideal rate for multiple
    const float ideal = nearestInt * wantedRefreshRate;
    // diff = delta betweem actual rate and ideal multiple
    const float diff = std::fabs(m->refresh_rate - ideal) / ideal;
    // Check if mode is same as current resolution
    const bool sameRes = (m->w == sdlMode->w && m->h == sdlMode->h);
    // 1. Prefer smaller error
    // 2. If error is equal (within epsilon), prefer same resolution
    if (diff < bestDiff - epsilon ||
        (std::fabs(diff - bestDiff) < epsilon &&
        sameRes && !bestSameRes))
    {
      bestDiff = diff;
      bestSameRes = sameRes;
      adaptedSdlMode = *m;
      adapt = true;
    }
  }
  SDL_free(static_cast<void*>(modes));

  // Only change if the display supports a better refresh rate
  return adapt;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::createRenderer()
{
  ASSERT_MAIN_THREAD;

  // A mode change ends any interactive resize, so whatever the drag traded away
  // must not outlive it.  Restoring here also keeps a still-suspended renderer
  // from reading as a vsync mismatch below and forcing a needless recreation
  endLiveResize();

  // A new renderer is only created when necessary:
  // - no renderer existing
  // - different renderer name
  // - different renderer vsync
  const bool enableVSync = vsyncWanted();
  const string& video = myOSystem.settings().getString("video");
  // An empty or "auto" preference defers to the platform, which may still have
  // nothing to say -- an empty request lets SDL choose
  const string request =
      (video.empty() || video == "auto") ? autoRenderer() : video;

  bool recreate = myRenderer == nullptr;
  if(myRenderer)
  {
    // With no request, whatever SDL already gave us satisfies the preference
    recreate = recreate ||
        (!request.empty() && request != SDL_GetRendererName(myRenderer));

    const SDL_PropertiesID props = SDL_GetRendererProperties(myRenderer);
    const bool currentVSync = SDL_GetNumberProperty(props,
        SDL_PROP_RENDERER_VSYNC_NUMBER, 0) != 0;
    recreate = recreate || currentVSync != enableVSync;
  }

  if(recreate)
  {
    // The offscreen target belongs to the renderer about to go away
    freeGeometryTarget();
    if(myRenderer)
      SDL_DestroyRenderer(myRenderer);

    // Re-create with new properties
    const SDL_PropertiesID props = SDL_CreateProperties();
    if(!request.empty())
      SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING,
                            request.c_str());
    SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_PRESENT_VSYNC_NUMBER,
                          enableVSync ? 1 : 0);
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER,
                           myWindow);

    myRenderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);

    if(myRenderer == nullptr)
    {
      Logger::error(std::format("ERROR: Unable to create SDL renderer: {}",
                                SDL_GetError()));
      return false;
    }

    detectFeatures();
  }

  // Refresh the cached window/render dimensions on every mode change;
  // scaleX()/scaleY() rely on these being current
  determineDimensions();
  clear();

  // Record what SDL actually gave us, which the preference does not say when
  // it is "auto".  Temporary: persisting it would pin the renderer, defeating
  // auto-detection on later runs.
  const char* const detectedvideo = SDL_GetRendererName(myRenderer);
  if(detectedvideo)
    myOSystem.settings().setValue("video.detected", detectedvideo, false);

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::setWindowResizable(bool resizable)
{
  ASSERT_MAIN_THREAD;

  if(myWindow == nullptr)
    return;

  SDL_SetWindowResizable(myWindow, resizable);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::setWindowMinSize(const Common::Size& minSize)
{
  ASSERT_MAIN_THREAD;

  if(myWindow)
    SDL_SetWindowMinimumSize(myWindow,
        static_cast<int>(minSize.w), static_cast<int>(minSize.h));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::resizeWindow(const Common::Size& size)
{
  ASSERT_MAIN_THREAD;

  if(myWindow)
  {
    SDL_SetWindowSize(myWindow, static_cast<int>(size.w), static_cast<int>(size.h));
    // Block until the window manager has actually applied the new size, the
    // same way the video-mode reuse-path above does -- so the resize event
    // we rely on to re-flow (see EventHandler::handleSystemEvent) reports the
    // real, settled size rather than racing an async X11/Wayland compositor
    SDL_SyncWindow(myWindow);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::refreshDimensions()
{
  determineDimensions();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string FBBackendSDL::autoRenderer()
{
#ifdef BSPF_WINDOWS
  // SDL3 would pick Direct3D 11, whose flip-model swapchain leaves the edge
  // opposite a dragged left/top edge uncovered during an interactive resize.
  // D3D9 has no such gap and costs the same during emulation, so prefer it
  // until SDL fixes D3D11
  return "direct3d";
#else
  return "";
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::vsyncWanted() const
{
  return myOSystem.settings().getBool("vsync") &&
        !myOSystem.settings().getBool("turbo");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::beginLiveResize()
{
  ASSERT_MAIN_THREAD;

  // With vsync the present blocks for a whole refresh -- measured 16.6ms per
  // dragged frame against 0.95ms without -- which spends the step's entire
  // budget waiting.  Where the ack rides on the present that also halves the
  // drag rate; elsewhere it merely delays our own next frame, which still shows
  // once a window draws enough to fill the interval.  So: everywhere
  if(!LiveResize::suspendsVsync())
    return;

  if(myRenderer && !myVSyncSuspended)
  {
    myVSyncSuspended = true;
    SDL_SetRenderVSync(myRenderer, SDL_RENDERER_VSYNC_DISABLED);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::endLiveResize()
{
  ASSERT_MAIN_THREAD;

  if(!myVSyncSuspended)
    return;

  // Clear the flag whether or not there is a renderer to restore: a stale one
  // would make the next beginLiveResize() think the drag is already suspended
  // and leave vsync on for it
  myVSyncSuspended = false;

  if(myRenderer)
    SDL_SetRenderVSync(myRenderer,
        vsyncWanted() ? 1 : SDL_RENDERER_VSYNC_DISABLED);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 FBBackendSDL::windowId() const
{
  return myWindow ? SDL_GetWindowID(myWindow) : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::setWindowVisible(bool visible)
{
  ASSERT_MAIN_THREAD;

  if(myWindow == nullptr)
    return;

  if(visible)
    SDL_ShowWindow(myWindow);
  else
    SDL_HideWindow(myWindow);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::setTitle(string_view title)
{
  ASSERT_MAIN_THREAD;

  myScreenTitle = title;

  if(myWindow)
    SDL_SetWindowTitle(myWindow, myScreenTitle.c_str());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string FBBackendSDL::about() const
{
  ASSERT_MAIN_THREAD;

  string out = std::format("Video system: {}\n", SDL_GetCurrentVideoDriver());

  const SDL_PropertiesID props = SDL_GetRendererProperties(myRenderer);
  if(props != 0)
  {
    out += std::format("  Renderer: {}\n",
      SDL_GetStringProperty(props, SDL_PROP_RENDERER_NAME_STRING, ""));

    const uInt64 maxTexSize =
      SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    if(maxTexSize > 0)
      out += std::format("  Max texture: {}x{}\n", maxTexSize, maxTexSize);

    const bool usingVSync =
      SDL_GetNumberProperty(props, SDL_PROP_RENDERER_VSYNC_NUMBER, 0) != 0;
    out += std::format("  VSync: {}\n", usingVSync ? "enabled" : "disabled");
  }

  return out;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::showCursor(bool show)
{
  ASSERT_MAIN_THREAD;

  if(show) SDL_ShowCursor();
  else     SDL_HideCursor();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::grabMouse(bool grab)
{
  ASSERT_MAIN_THREAD;

  SDL_SetWindowMouseGrab(myWindow, grab);
  SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, grab ? "1" : "0");
  SDL_SetWindowRelativeMouseMode(myWindow, grab);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::enableTextEvents(bool enable)
{
  ASSERT_MAIN_THREAD;

  if(enable)
    SDL_StartTextInput(myWindow);
  else
    SDL_StopTextInput(myWindow);

  // myWindows can still be null, so we remember the state and set again when
  // the window is created
  myTextEventsEnabled = enable;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::fullScreen() const
{
  ASSERT_MAIN_THREAD;

#ifdef WINDOWED_SUPPORT
  return myIsFullscreen;
#else
  return true;
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int FBBackendSDL::refreshRate() const
{
  ASSERT_MAIN_THREAD;

  const SDL_DisplayID displayID = getCurrentDisplayID();
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displayID);

  if(mode)
    return mode->refresh_rate;

  if(myWindow != nullptr)
    Logger::error("Could not retrieve current display mode");

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::renderToScreen()
{
  ASSERT_MAIN_THREAD;

  // Show all changes made to the renderer
  SDL_RenderPresent(myRenderer);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::createGeometryTarget()
{
  ASSERT_MAIN_THREAD;

  // This runs every frame the tube is curved, so the common case -- nothing
  // about the renderer output has changed -- is nothing but this compare
  if(myGeometryTarget && myGeometryTargetW == myRenderW &&
     myGeometryTargetH == myRenderH * myGeometryScaleY)
    return true;

  // The renderer's own limit caps how much we can supersample; on a large
  // display the doubled height can be what pushes it over.  The limit is
  // cached at renderer creation (see detectFeatures), since it can only
  // change when the renderer itself does.
  int scaleY = SUPERSAMPLE_Y;
  if(myMaxTextureSize > 0)
  {
    if(std::cmp_greater(myRenderW, myMaxTextureSize))
      return false;
    while(scaleY > 1 && std::cmp_greater(myRenderH * scaleY, myMaxTextureSize))
      --scaleY;
  }

  const int width = myRenderW, height = myRenderH * scaleY;
  if(width <= 0 || height <= 0)
    return false;

  freeGeometryTarget();

  myGeometryTarget = SDL_CreateTexture(myRenderer, myPixelFormat->format,
      SDL_TEXTUREACCESS_TARGET, width, height);
  if(myGeometryTarget == nullptr)
  {
    Logger::error(std::format(
        "ERROR: Unable to create curvature render target: {}", SDL_GetError()));
    return false;
  }

  // The composite is minified by the warp, so it must be filtered; nearest
  // sampling here would undo the supersampling the target exists for
  SDL_SetTextureScaleMode(myGeometryTarget, SDL_SCALEMODE_LINEAR);
  SDL_SetTextureBlendMode(myGeometryTarget, SDL_BLENDMODE_NONE);

  myGeometryTargetW = width;
  myGeometryTargetH = height;
  myGeometryScaleY = scaleY;
  myGeometryMeshValid = false;

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::freeGeometryTarget()
{
  ASSERT_MAIN_THREAD;

  if(myGeometryTarget)
  {
    SDL_DestroyTexture(myGeometryTarget);
    myGeometryTarget = nullptr;
  }
  myGeometryTargetW = myGeometryTargetH = 0;
  myGeometryMeshValid = false;
  myGeometryPassActive = false;

  // The mesh is only meaningful alongside the target, so release it too
  myGeometryVertices.clear();  myGeometryVertices.shrink_to_fit();
  myGeometryIndices.clear();   myGeometryIndices.shrink_to_fit();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::updateGeometryMesh(const TVGeometry& geometry,
                                      const Common::Rect& dst)
{
  if(myGeometryMeshValid && myGeometryGeneration == geometry.generation())
    return;

  myGeometryGeneration = geometry.generation();
  myGeometryMeshValid = true;

  // The mesh samples the image rectangle out of a target that covers the
  // whole renderer.  Drawing used a vertical scale of myGeometryScaleY into a
  // target that is taller by exactly that factor, so it cancels and the
  // texture coordinates are just the rectangle normalised by the output size.
  const float scaleU = 1.F / static_cast<float>(myRenderW),
              scaleV = 1.F / static_cast<float>(myRenderH);
  const float left = static_cast<float>(dst.x()),
              top = static_cast<float>(dst.y()),
              width = static_cast<float>(dst.w()),
              height = static_cast<float>(dst.h());

  myGeometryVertices.clear();
  myGeometryVertices.reserve(geometry.vertices().size());
  for(const auto& vertex: geometry.vertices())
    myGeometryVertices.push_back(SDL_Vertex{
      .position = { .x = vertex.x, .y = vertex.y },
      .color = { .r = vertex.shade, .g = vertex.shade,
                 .b = vertex.shade, .a = 1.F },
      .tex_coord = { .x = (left + vertex.u * width) * scaleU,
                     .y = (top + vertex.v * height) * scaleV }
    });

  myGeometryIndices.assign(geometry.indices().begin(), geometry.indices().end());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::beginGeometryPass(TVGeometry& geometry)
{
  ASSERT_MAIN_THREAD;

  if(myRenderer == nullptr || !myRenderTargetSupport || !geometry.enabled())
  {
    // Curvature can be switched off while running, so give the offscreen
    // target back instead of holding it for the rest of the session
    if(myGeometryTarget)
      freeGeometryTarget();
    return false;
  }

  const Common::Rect& imageR = myOSystem.frameBuffer().imageRect();
  const Common::Rect dst(
    Common::Point(scaleX(imageR.x()), scaleY(imageR.y())),
    scaleX(imageR.w()), scaleY(imageR.h())
  );
  if(dst.w() == 0 || dst.h() == 0)
    return false;

  if(!createGeometryTarget())
    return false;

  geometry.build(dst);
  updateGeometryMesh(geometry, dst);
  if(myGeometryIndices.empty())
    return false;

  myGeometryRect = dst;
  myGeometryPassActive = true;

  SDL_SetRenderTarget(myRenderer, myGeometryTarget);
  SDL_SetRenderDrawColor(myRenderer, 0, 0, 0, 255);
  SDL_RenderClear(myRenderer);

  // Everything drawn from here on uses ordinary renderer coordinates; the
  // scale is what lands it in the taller target
  SDL_SetRenderScale(myRenderer, 1.F, static_cast<float>(myGeometryScaleY));

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::endGeometryPass()
{
  ASSERT_MAIN_THREAD;

  if(!myGeometryPassActive)
    return;

  myGeometryPassActive = false;

  SDL_SetRenderScale(myRenderer, 1.F, 1.F);
  SDL_SetRenderTarget(myRenderer, nullptr);

  // The mesh does not reach the corners of the image rectangle, and callers
  // are free to skip clearing the screen; without this the corners would show
  // whatever the back buffer happened to hold
  const SDL_FRect frame{
    .x = static_cast<float>(myGeometryRect.x()),
    .y = static_cast<float>(myGeometryRect.y()),
    .w = static_cast<float>(myGeometryRect.w()),
    .h = static_cast<float>(myGeometryRect.h())
  };
  SDL_SetRenderDrawColor(myRenderer, 0, 0, 0, 255);
  SDL_RenderFillRect(myRenderer, &frame);

#if SDL_VERSION_ATLEAST(3, 4, 0)
  // Clamp so that the edges of the image do not pick up the surrounding
  // black, or wrap to the opposite edge, where the mesh samples near them
  SDL_SetRenderTextureAddressMode(myRenderer,
      SDL_TEXTURE_ADDRESS_CLAMP, SDL_TEXTURE_ADDRESS_CLAMP);
#endif

  SDL_RenderGeometry(myRenderer, myGeometryTarget,
      myGeometryVertices.data(), static_cast<int>(myGeometryVertices.size()),
      myGeometryIndices.data(), static_cast<int>(myGeometryIndices.size()));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::setWindowIcon()
{
#ifndef BSPF_MACOS
  ASSERT_MAIN_THREAD;

  SDL_Surface* surface =
    SDL_CreateSurfaceFrom(32, 32, pixelFormat().format, stella_icon, 32 * 4);
  SDL_SetWindowIcon(myWindow, surface);
  SDL_DestroySurface(surface);
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
unique_ptr<FBSurface> FBBackendSDL::createSurface(
  uInt32 w,
  uInt32 h,
  ScalingInterpolation inter,
  const uInt32* data
)
{
  unique_ptr<FBSurface> s = std::make_unique<FBSurfaceSDL>
    (*this, w, h, inter, data);
  s->setBlendLevel(100);  // by default, disable shading (use full alpha)

  return s;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
const FBSurface& FBBackendSDL::compositedSurface()
{
  ASSERT_MAIN_THREAD;

  const FrameBuffer& fb = myOSystem.frameBuffer();
  const Common::Rect& rectUnscaled = fb.imageRect();
  const Common::Rect rect(
    Common::Point(fb.scaleX(rectUnscaled.x()), fb.scaleY(rectUnscaled.y())),
    fb.scaleX(rectUnscaled.w()), fb.scaleY(rectUnscaled.h())
  );

  const SDL_Rect surfaceRect = ToSDLRect(rect);
  SDL_Surface* sdlSurface = SDL_RenderReadPixels(myRenderer, &surfaceRect);
  if(!sdlSurface)
    throw(std::runtime_error(std::format("Snapshot failed: {}", SDL_GetError())));

  // Only convert when the readback format differs from the backend format;
  // converting identical formats would just copy the full window image
  if(sdlSurface->format != myPixelFormat->format)
  {
    SDL_Surface* converted = SDL_ConvertSurface(sdlSurface, myPixelFormat->format);
    SDL_DestroySurface(sdlSurface);

    if(!converted)
      throw(std::runtime_error(std::format("Snapshot failed: {}", SDL_GetError())));
    sdlSurface = converted;
  }

  // SDL3's OpenGL renderer converts sRGB textures to linear space for blending,
  // and SDL_RenderReadPixels returns these linear values. For phosphor mode,
  // the averaged pixel values go through this conversion and come back darker.
  // Apply sRGB gamma correction to restore correct brightness.
  // NOTE: this correction may need revisiting for other renderers (e.g. Metal).
  if(fb.television().phosphorEnabled())
  {
    static const std::array<uInt8, 256> gammaLUT = [] {
      std::array<uInt8, 256> lut{};
      for(int i = 0; i < 256; ++i)
        lut[i] = static_cast<uInt8>(
          std::lround(std::pow(i / 255.0, 1.0 / 1.35) * 255.0));
      return lut;
    }();

    const uInt32 rShift = std::countr_zero(rMask());
    const uInt32 gShift = std::countr_zero(gMask());
    const uInt32 bShift = std::countr_zero(bMask());
    const uInt32 aMask_ = aMask();

    // Pre-shift the gamma values into per-channel position, so the pixel
    // loop needs only byte-indexed lookups and ORs; building the tables is
    // trivial next to the full-window pass (measured 1.47x on the loop)
    std::array<uInt32, 256> lutR, lutG, lutB;  // NOLINT(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
    for(uInt32 i = 0; i < 256; ++i)
    {
      lutR[i] = static_cast<uInt32>(gammaLUT[i]) << rShift;
      lutG[i] = static_cast<uInt32>(gammaLUT[i]) << gShift;
      lutB[i] = static_cast<uInt32>(gammaLUT[i]) << bShift;
    }
    const uInt32 rByte = rShift / 8, gByte = gShift / 8, bByte = bShift / 8;

    const auto w = static_cast<uInt32>(surfaceRect.w);
    const auto h = static_cast<uInt32>(surfaceRect.h);
    const uInt32 pitch = sdlSurface->pitch / sizeof(uInt32);
    auto* pixels = static_cast<uInt32*>(sdlSurface->pixels);

    auto* row = pixels;
    for(uInt32 y = 0; y < h; ++y, row += pitch)
    {
      const auto* rowBytes = reinterpret_cast<const uInt8*>(row);
      for(uInt32 x = 0; x < w; ++x, rowBytes += 4)
        row[x] = aMask_ | lutR[rowBytes[rByte]] | lutG[rowBytes[gByte]]
                        | lutB[rowBytes[bByte]];
    }
  }
  myCompositedSurface = std::make_unique<FBSurfaceSDL>
    (*this, sdlSurface, ScalingInterpolation::none);

  return *myCompositedSurface;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::clear()
{
  ASSERT_MAIN_THREAD;

  SDL_SetRenderDrawColor(myRenderer, 0, 0, 0, 255);
  SDL_RenderClear(myRenderer);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::flush()
{
  ASSERT_MAIN_THREAD;

  SDL_FlushRenderer(myRenderer);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::detectFeatures()
{
  myRenderTargetSupport = detectRenderTargetSupport();

  if(myRenderer && !myRenderTargetSupport)
    Logger::info("Render targets are not supported --- QIS not available");

  // Cache the maximum texture size; it only changes with the renderer, and
  // createGeometryTarget() would otherwise have to ask for it every frame
  myMaxTextureSize = 0;
  if(myRenderer)
  {
    const SDL_PropertiesID props = SDL_GetRendererProperties(myRenderer);
    if(props != 0)
      myMaxTextureSize = SDL_GetNumberProperty(props,
          SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool FBBackendSDL::detectRenderTargetSupport()
{
  ASSERT_MAIN_THREAD;

  if(myRenderer == nullptr)
    return false;

  // All texture modes except software support render targets
  const char* const detectedvideo = SDL_GetRendererName(myRenderer);
  return detectedvideo && !BSPF::equalsIgnoreCase(detectedvideo, "software");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void FBBackendSDL::determineDimensions()
{
  ASSERT_MAIN_THREAD;

  SDL_GetWindowSize(myWindow, &myWindowW, &myWindowH);

  if(myRenderer == nullptr)
  {
    myRenderW = myWindowW;
    myRenderH = myWindowH;
  }
  else
    // Deliberately not SDL_GetCurrentRenderOutputSize(): while a window is
    // dragged on macOS that reports the size from the *previous* event, so
    // scaleX()/scaleY() would divide the new window size by a stale one and
    // draw every surface at the wrong scale.  The window's pixel size is
    // always current, and with no logical presentation it is what the
    // renderer outputs anyway.
    SDL_GetWindowSizeInPixels(myWindow, &myRenderW, &myRenderH);
}
