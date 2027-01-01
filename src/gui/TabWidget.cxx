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

#include "bspf.hxx"
#include "Dialog.hxx"
#include "FBSurface.hxx"
#include "Font.hxx"
#include "GuiObject.hxx"
#include "Widget.hxx"
#include "TabPaneWidget.hxx"
#include "TabWidget.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
TabWidget::TabWidget(GuiObject* boss, const GUI::Font& font)
  : Widget(boss, font),
    CommandSender(boss),
    _tabHeight{font.getLineHeight() + 4}
{
  _id = 0;  // For dialogs with multiple tab widgets, they should specifically
            // call ::setID to differentiate among them
  _flags = Widget::Flag::Enabled | Widget::Flag::ClearBG;
  _bgcolor = kDlgColor;
  _bgcolorhi = kDlgColor;
  _textcolor = kTextColor;
  _textcolorhi = kTextColor;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int TabWidget::getChildY() const
{
  return getAbsY() + _tabHeight;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int TabWidget::addTab(string_view title, int tabWidth)
{
  // Add a new tab page.  AUTO_WIDTH tabs size to their title (recomputed from
  // the font in updateTabSizes()); NO_WIDTH tabs share the common _tabWidth.
  const bool autoWidth = tabWidth == AUTO_WIDTH;
  _tabs.emplace_back(title, autoWidth ? NO_WIDTH : tabWidth, autoWidth);

  updateTabSizes();

  // Activate the new tab
  setActiveTab(I32(_tabs.size()) - 1);

  return _activeTab;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::updateTabSizes()
{
  // Tab-bar height and the AUTO-width tabs' widths follow the current font
  _tabHeight = tabBarHeight();

  // A common width is shared by the NO_WIDTH tabs (its floor is kTabMinWidth);
  // AUTO/fixed tabs contribute their own width to the fixed total
  int fixedWidth = 0, fixedTabs = 0, sharedWidth = kTabMinWidth;
  for(auto& tab: _tabs)
  {
    if(tab.autoWidth)
      tab.tabWidth = _font.getStringWidth(tab.title) + 2 * kTabPadding;

    if(tab.tabWidth != NO_WIDTH)
    {
      fixedWidth += tab.tabWidth;
      ++fixedTabs;
    }
    else
      sharedWidth = std::max(sharedWidth,
                             _font.getStringWidth(tab.title) + 2 * kTabPadding);
  }

  // Clamp the shared width so all the NO_WIDTH tabs still fit the current width
  _tabWidth = sharedWidth;
  const int varTabs = I32(_tabs.size()) - fixedTabs;
  if(varTabs > 0)
  {
    const int maxWidth =
        (_w - kTabLeftOffset - fixedWidth) / varTabs - kTabLeftOffset;
    _tabWidth = std::min(_tabWidth, maxWidth);
  }

  // The content area changed; re-laying the tabs out is our job, not the dialogs'
  layoutTabs();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::refreshFont()
{
  Widget::refreshFont();

  // A recursion over _children reaches only the active tab, so refresh the hidden
  // tabs' widgets directly; this only updates cached metrics, so is safe while hidden
  for(int i = 0; std::cmp_less(i, _tabs.size()); ++i)
    if(i != _activeTab)
      refreshFontInList(_tabs[i].children);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int TabWidget::getMaxContentHeight() const
{
  int maxHeight = 0;

  // What each tab's content ASKS to be, not where it happens to sit: a widget
  // that owns a layout tree answers from the tree, so this holds before anything
  // has been laid out.  Content that simply fills reports 0 (see naturalSize)
  for(const auto& tab: _tabs)
    if(tab.parentWidget != nullptr)
      maxHeight = std::max(maxHeight,
                           I32(tab.parentWidget->naturalSize().h));

  return maxHeight;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::setActiveTab(int tabID, bool show)
{
  assert(0 <= tabID && std::cmp_less(tabID, _tabs.size()));

  if(_activeTab != -1)
  {
    // Exchange the widget lists, and switch to the new tab
    _tabs[_activeTab].children = std::move(_children);
  }

  if(_activeTab != tabID)
    setDirty();

  _activeTab = tabID;
  _children = std::move(_tabs[tabID].children);

  // As a container, lay the newly-active content out to the current size
  layoutContent(_activeTab);

  // Let parent know about the tab change
  if(show)
    sendCommand(Cmd::TabChanged, _activeTab, _id);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::layoutTabs()
{
  for(int i = 0; std::cmp_less(i, _tabs.size()); ++i)
  {
    // A pane can (and must) be laid out while hidden, as loadConfig() feeds every tab;
    // other content must not, or a child it creates lazily joins the active tab
    if(i == _activeTab || _tabs[i].isPane)
      layoutContent(i);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::layoutContent(int tabID)
{
  if(tabID < 0)
    return;

  // A tab's content is registered right after the tab is added, so there is
  // none yet while addTab() activates the tab it just created
  Widget* content = _tabs[tabID].parentWidget;
  if(content == nullptr)
    return;

  // Size the content to fill the area below the tab bar, inset by a small frame
  // border.  Skip while the tab widget is still at its placeholder size (a
  // negative content area would drive content widgets into degenerate states);
  // the owning dialog's layout() sizes us, then re-drives this via
  // updateTabSizes()
  const int w = _w - 2 * CONTENT_BORDER,
            h = _h - _tabHeight - 2 * CONTENT_BORDER;
  if(w <= 0 || h <= 0)
    return;

  content->setArea(CONTENT_BORDER, CONTENT_BORDER, w, h);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Common::Size TabWidget::naturalSize() const
{
  int contentW = 0, contentH = 0;

  // Ask every tab; content that fills an axis must override naturalSize() to report 0
  // for it, since the default reports whatever size it was last given
  for(const auto& tab: _tabs)
    if(tab.parentWidget != nullptr)
    {
      const Common::Size natural = tab.parentWidget->naturalSize();
      contentW = std::max(contentW, I32(natural.w));
      contentH = std::max(contentH, I32(natural.h));
    }

  // Take the bar height from the font: a live font change leaves _tabHeight stale
  // until updateTabSizes(), and a dialog's layout() asks us before then
  return Common::Size(contentW + 2 * CONTENT_BORDER,
                      contentH + tabBarHeight() + 2 * CONTENT_BORDER);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::enableTab(int tabID, bool enable)
{
  assert(0 <= tabID && std::cmp_less(tabID, _tabs.size()));

  _tabs[tabID].enabled = enable;
  // Note: We do not have to disable the widgets because the tab is disabled
  //   and therefore cannot be selected.
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::updateActiveTab()
{
  if(_activeTab < 0)
    return;

  if(_tabs[_activeTab].parentWidget)
    _tabs[_activeTab].parentWidget->loadConfig();

  // Redraw focused areas
  _boss->redrawFocus(); // TJ: Does nothing!
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::activateTabs()
{
  for(uInt32 i = 0; i <_tabs.size(); ++i)
    sendCommand(Cmd::TabChanged, i-1, _id);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::cycleTab(int direction)
{
  int tabID = _activeTab;

  // Don't do anything if no tabs have been defined
  if(tabID == -1)
    return;

  if(direction == -1)  // Go to the previous tab, wrap around at beginning
  {
    do {
      tabID--;
      if(tabID == -1)
        tabID = I32(_tabs.size()) - 1;
    } while(!_tabs[tabID].enabled);
  }
  else if(direction == 1)  // Go to the next tab, wrap around at end
  {
    do {
      tabID++;
      if(std::cmp_equal(tabID, _tabs.size()))
        tabID = 0;
    } while(!_tabs[tabID].enabled);
  }

  // Finally, select the active tab
  setActiveTab(tabID, true);
  updateActiveTab();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::setParentWidget(int tabID, Widget* parent)
{
  assert(0 <= tabID && std::cmp_less(tabID, _tabs.size()));
  _tabs[tabID].parentWidget = parent;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::setPaneWidget(int tabID, TabPaneWidget* pane)
{
  setParentWidget(tabID, pane);
  // A pane owns the tab's controls, so it can also be laid out while hidden
  _tabs[tabID].isPane = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::clearTab(int tabID)
{
  assert(0 <= tabID && std::cmp_less(tabID, _tabs.size()));

  Tab& tab = _tabs[tabID];
  tab.parentWidget = nullptr;
  tab.isPane = false;
  (tabID == _activeTab ? _children : tab.children).clear();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Widget* TabWidget::parentWidget(int tabID)
{
  assert(0 <= tabID && std::cmp_less(tabID, _tabs.size()));

  return _tabs[tabID].parentWidget;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::handleMouseDown(int x, int y, MouseButton b, int clickCount)
{
  assert(y < _tabHeight);

  // Determine which tab was clicked
  int tabID = -1;
  x -= kTabLeftOffset;

  for(int i = 0; std::cmp_less(i, _tabs.size()); ++i)
  {
    const int tabWidth = _tabs[i].tabWidth ? _tabs[i].tabWidth : _tabWidth;
    if(x >= 0 && x < tabWidth)
    {
      tabID = i;
      break;
    }
    x -= (tabWidth + kTabSpacing);
  }

  // If a tab was clicked, switch to that pane
  if(tabID >= 0 && _tabs[tabID].enabled)
  {
    setActiveTab(tabID, true);
    updateActiveTab();
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::handleCommand(CommandSender* sender, GuiCmd::Code cmd,
                              int data, int id)
{
  // Command is not inspected; simply forward it to the caller
  sendCommand(cmd, data, _id);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool TabWidget::handleEvent(Event::Type event)
{
  bool handled = false;

  switch(event)
  {
    case Event::UIRight:
    case Event::UIPgDown:
      cycleTab(1);
      handled = true;
      break;
    case Event::UILeft:
    case Event::UIPgUp:
      cycleTab(-1);
      handled = true;
      break;
    default:
      break;
  }
  return handled;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::loadConfig()
{
  if(_firstTime)
  {
    setActiveTab(_activeTab, true);
    _firstTime = false;
  }

  updateActiveTab();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void TabWidget::drawWidget(bool hilite)
{
  // The tab widget is strange in that it acts as both a widget (obviously)
  // and a dialog (it contains other widgets).  Because of the latter,
  // it must assume responsibility for refreshing all its children.

  if(isDirty())
  {
    FBSurface& s = dialog().surface();

    // Iterate over all tabs and draw them
    int x = _x + kTabLeftOffset;
    for(int i = 0; std::cmp_less(i, _tabs.size()); ++i)
    {
      const int tabWidth = _tabs[i].tabWidth ? _tabs[i].tabWidth : _tabWidth;
      const ColorId fontcolor = _tabs[i].enabled ? kTextColor : kColor;
      const int yOffset = (i == _activeTab) ? 0 : 1;
      s.fillRect(x, _y + 1, tabWidth, _tabHeight - 1,
                 (i == _activeTab)
                 ? kDlgColor : kBGColorHi); // ? kWidColor : kDlgColor
      s.drawString(_font, _tabs[i].title, x + kTabPadding + yOffset,
                   _y + yOffset + (_tabHeight - _lineHeight - 1),
                   tabWidth - 2 * kTabPadding, fontcolor, TextAlign::Center);
      if(i == _activeTab)
      {
        s.hLine(x, _y, x + tabWidth - 1, kWidColor);
        s.vLine(x + tabWidth, _y + 1, _y + _tabHeight - 1, kBGColorLo);
      }
      else
        s.hLine(x, _y + _tabHeight, x + tabWidth, kWidColor);

      x += tabWidth + kTabSpacing;
    }

    // fill empty right space
    s.hLine(x - kTabSpacing + 1, _y + _tabHeight, _x + _w - 1, kWidColor);
    s.hLine(_x, _y + _h - 1, _x + _w - 1, kBGColorLo);

    clearDirty();
    // Make all child widgets of currently active tab dirty
    Widget::setDirtyInList(_children);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
Widget* TabWidget::findWidget(int x, int y)
{
  if(y < _tabHeight)
  {
    // Click was in the tab area
    return this;
  }
  else
  {
    // Iterate over all child widgets and find the one which was clicked
    return Widget::findWidgetInList(_children, x, y - _tabHeight);
  }
}
