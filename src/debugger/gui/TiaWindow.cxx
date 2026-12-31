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

#include "OSystem.hxx"
#include "Debugger.hxx"
#include "FrameBuffer.hxx"
#include "Settings.hxx"
#include "TIAConstants.hxx"
#include "TiaWindowDialog.hxx"
#include "TiaWindow.hxx"

namespace {
  // Border 'chrome' around the image: dialog (2px) + widget (1px) borders, so it
  // is never squeezed; room for on-screen controls will be added here later
  constexpr uInt32 CHROME = 2 * (2 + 1);

  // The window size that shows the ENTIRE TIA output buffer at the given zoom,
  // for the highest possible frame (hence any NTSC/PAL/custom layout).  The buffer
  // is frameBufferWidth x frameBufferHeight 'narrow' pixels (160 x 320);
  // horizontally the narrow pixels are always doubled for the correct aspect
  constexpr Common::Size zoomedSize(uInt32 zoom)
  {
    return Common::Size(TIAConstants::frameBufferWidth  * 2 * zoom + CHROME,
                        TIAConstants::frameBufferHeight     * zoom + CHROME);
  }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::Size TiaWindow::minSize()
{
  // At 1x; TiaDisplayWidget scales its image to fit whatever area it is given,
  // so there is nothing to clip below this
  return zoomedSize(1);  // 326 x 326
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::Size TiaWindow::defaultSize()
{
  // At 2x, with no downscaling; TiaDisplayWidget renders at 2x here
  return zoomedSize(2);  // 646 x 646
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
TiaWindow::TiaWindow(OSystem& osystem)
  : DialogContainer(osystem)
{
  // The window opens at whatever size it was last dragged to, within bounds
  const Common::Size& d = myOSystem.frameBuffer().desktopSize(BufferType::TiaWindow);
  const Common::Size& m = minSize();

  mySize = myOSystem.settings().getSize("tiawindow.res");
  mySize.clamp(m.w, d.w, m.h, d.h);

  myBaseDialog = std::make_unique<TiaWindowDialog>(myOSystem, *this,
                                                   I32(mySize.w),
                                                   I32(mySize.h));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
TiaWindow::~TiaWindow() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool TiaWindow::applyResize()
{
  FrameBuffer& fb = myOSystem.frameBuffer();

  // Nothing to do unless a new size is pending
  if(!fb.applyLiveResize(window()))
    return false;

  // Derive the new (logical) size from the updated window.  Unlike the debugger
  // this is not throttled: the window holds a single scale-to-fit image, so a
  // re-flow is cheap, and applying every event means the drag always ends on
  // the size the user released at
  const uInt32 scale = fb.hidpiScaleFactor(window());
  const Common::Rect& r = FrameBuffer::imageRect(window());
  const Common::Size& m = minSize();

  // Follow the window, even past the desktop it opened on (when dragged across
  // monitors); only the minimum applies
  mySize = Common::Size(std::max(r.w() / scale, m.w),
                        std::max(r.h() / scale, m.h));

  myOSystem.settings().setValue("tiawindow.res", mySize);
  relayout();
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TiaWindow::handleWindowResized(int width, int height)
{
  myOSystem.debugger().resizeTiaWindow(width, height);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TiaWindow::handleWindowClose()
{
  // Only reached while open, so this closes it and remembers the choice
  myOSystem.debugger().toggleTiaWindow();
}
