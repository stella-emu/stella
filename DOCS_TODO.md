# 8.0 documentation audit

Phase 1 output (2026-12-09).  Each item was found by checking the docs against
the code or Changes.txt; "verify" means the docs may already cover it in other
words.  Screenshots are deliberately left out (deferred).

## Global

Phase 5 done (2026-12-09): all internal links/anchors resolve, all image
references exist, all code help anchors resolve, tag balance fixed on every
page (stray </tr>, </ul></table>, unclosed <center>/<tr>, all pre-existing).

Site styling done (2026-12-09): pages modelled on stella-emu.github.io (yellow
left menu, title.png header, copyright footer) via shared `docs/stella.css`;
HTML5 doctype, legacy `<center>`/`<font>`/`bgcolor` gone, misnested tags fixed.
Makefile and debian/docs install stella.css.

## Page-by-page review (started 2026-12-10) -- RESUME HERE

Stephen reviews one page per request, in menu order; each page's claims are
checked against the code (and release assets), not just re-read.  All edits
are uncommitted on feature/newdocs.

- [x] index.html: features list renamed 'Key Features' (+ intro line saying
      it lists highlights only); 8.0 items added (SDL3, resizable/HiDPI UI,
      PlusROM, SpeakJet speech, ELF/BUS, Memory View); stale items fixed
- [x] getting-started.html: package names match the GitHub release assets
      (apt install for the DEB), 'Filter' box, 'List input delay'; SCBIOS.zip
      links to features.html#UserData for the base directory.  KEEP (Stephen):
      RPM section, 'SDL 3.2.14' minimum, the dated GPU/RAM lines
- [x] hotkeys.html: every row paired against PKeyboardHandler/PJoystickHandler
      defaults (both Standard and macOS columns); fixed swapped V-size rows,
      Kid Vid F5-F8 switch keys, keyboard '*', QuadTari 3/4 rows, gamepad Cancel
- [x] options.html: every table checked against the dialog sources (labels +
      settings + tooltips); joystick limit, '(Emulation)' tab, stats overlay
- [x] commandline.html: names both ways, ranges vs Settings::validate(), enum
      values; 'pixels' scanmask; audio.preset 0-4 / resampling_quality 0-2
      (enums stay 0-based since cce2a47ef by decision, no migration);
      -takesnapshot stays undocumented
- [x] features.html: TM/High Scores headings, log save, palette text,
      'Chopper Command'
- [x] All pages: stray <p> around headings and doubled <br> removed
- [ ] **NEXT: properties.html**, then debugger.html

## Release

- [ ] Remove `STELLA_DOCS_DIR` from the Makefile before release (help links
      currently open the local docs/ folder)
- [ ] Upload the new pages to stella-emu.github.io/docs/ with the release
- [x] index.html: date range now ends "December 2026"
- [x] debugger.html header: "Release 7.0", "(a work in progress)"
- [x] Deleted `commandsmenu_r77.png` (R77 port removed); `basic_settings.png` is
      used again.  Deleted `circuit.png` too (unused since the 1.2-era guide).

## getting-started.html

Phase 3 done, except the Windows OS list (needs Stephen's answer).  Also:
multi-tape Supercharger loading, drag-and-drop ROM loading, Windows ZIP is
x64 only, non-ASCII paths now supported, stale "Getting Started - ..."
breadcrumbs stripped on all pages.

- [x] Requirements, Windows: now Windows 10/11 (VS 2026 runtime minimum), x64; ARM64 noted as WIP
- [x] Supercharger section: tapes can now be MP3/WAV, BIOS from SCBIOS.zip
      (NTSC/PAL picked by display format); verify the wording is complete
- [x] Supported file formats: MP3/WAV for Supercharger tapes

## hotkeys.html

Phase 2 done.  Also fixed: UI Keys 'Move Left/Right' controller column said
Down/Up (the stick moves between objects); Increase-setting row lacked </td>.
The Memory View row links to `debugger.html#MemoryView`: create that anchor
with the Phase 4 section.

- [x] Undocumented: Alt + M, toggle Memory View
- [x] Undocumented: Ctrl-Alt + Left/Right arrow (RewindPause / UnwindPause)
- [x] Undocumented: keypad alternates; KP 7/1 next/previous setting,
      Ctrl + KP 7/1 setting group, KP 9/3 increase/decrease; keypad
      navigation in UI mode (KP 8/2/4/6, 7/1 home/end, 9/3 page, Enter)
- [x] Paddle/Driving: extra buttons added for both left and right paddle
      (changelog); verify the controller tables show them
- [x] Pins 5 and 9 were swapped in event names (issue #1159, #1164); check
      controller table wording
- [ ] PARKED (Stephen may come back to it): the default gamepad buttons in
      emulation mode are not documented anywhere.  From
      PJoystickHandler::DefaultCommonMapping (raw button index, 0-based):
      8 = Select, 9 = Reset, 3 = Color/B&W toggle, 4/5 (shoulders) = left/
      right difficulty toggle, 6/7 (triggers) = Command Menu / Options Menu.
      The docs number buttons from 1 ("Button 1/X" = index 0), so these
      would be Buttons 9, 10, 4, 5/6, 7/8.  Buttons 0-2 belong to the
      emulated controllers.

## options.html

Phase 3 done.  Also found: Audio tab no longer has 'Device' or 'Fragment
size' (settings gone since SDL3; removed from commandline.html too); Developer
> Debugger no longer has 'Debugger width/height' (drag-resize); launcher
context menu lost subdirs/reload (now top buttons, shortcuts documented) and
gained 'Remove all from ...'; Combo is in the 'Event Mappings' tab; new
Basic Settings section (anchor `BasicSettings`) and Launcher tab table.

- [x] Developer > TIA: 'Late RESPx for' (P/M/BL) is not documented
- [x] Snapshot settings: 'Crop black borders' (sscrop) is not documented
- [x] Basic settings dialog (`-basic_settings`, 'Use Advanced Settings') is
      not documented anywhere
- [x] Video & Audio > Display: the renderer in use is now shown; 'auto' default
- [x] User Interface: per-element fonts (dialog, launcher, ROM info, info,
      small); HiDPI Auto/On/Off; theme follows OS; launcher width/height and
      drag-resizing
- [x] UI improvements to mention where they fit: ROM info / launcher buttons
      toggle without restart, cassette icon for MP3/WAV, tabs remember the
      last one, 'Confirm exit' honoured everywhere
- [x] Input > Devices & Ports: AtariVox speech mode (covered; verify), autofire
      is now a single rate slider (0 = off)
- [x] Labels the docs don't mention by name (likely worded differently;
      settle per dialog): Adapt display refresh rate, Correct aspect ratio,
      Enable sound, Turbo mode, Confirm exiting emulation, exit-emulation
      radio buttons, Automatically change save state slots, Allow all 4
      directions, Grab mouse, Follow Launcher path, Track favorites, Display
      bottom buttons, Always exit to Launcher, External access messages,
      Randomize zero-page and extended RAM, Drive unused TIA pins randomly,
      Strict ARM emulation, Score color, Debug colors, Go Up
- [x] Resizable launcher/debugger windows are not mentioned anywhere

## commandline.html

Phase 2 done.  Also: `-seed` now shows its `<number>` argument;
`-dev.tia.type` gained `lightsixer` and `juniorbug`.  Left out on purpose:
`-dis.color` (UI disabled for 8.0), `-lastrom` and `-romloadcount`
(internal state).

Wrong or stale entries:
- [x] `-altpalette` no longer exists; it is `-altuipalette`
- [x] `-dev.thumb.incycles` is spelled `-dev.thumb.inccycles`
- [x] `-bezel.win.left/right/top/bottom` take `<0-40>` (%), not `<1|0>`
- [x] `-video` list lacks the SDL3 names `direct3d11`, `direct3d12`, `vulkan`,
      `gpu`, and the new `auto` default
- [x] `-baseinappdir` says "Only available for Windows"; now Linux too
- [x] Intro still says "The remainder of this (lengthy) section..."

Missing entries (present in Settings and `-help`):
- [x] `-altuipalette`, `-bezelname`, `-sscrop`
- [x] `-dbg.autosave`, `-dbg.logbreaks`, `-dbg.logtrace` (`-dis.color` excluded: UI disabled for 8.0)
- [x] `-dev.tia.pllaterespx`, `-dev.tia.mslaterespx`, `-dev.tia.bllaterespx`
- [x] `-dbg.memview` and the 14 `-memview.*` settings (bh1k, bh2k, bh4k,
      bytefade, decayrate, display, inverted, pos, res, separators, showdata,
      showpc, showreads, showwrites, singlerow); decide which are worth
      listing
- [x] `-plusroms.fixedid` (registered, not in `-help` either)
- [x] `-lastrom`, `-romloadcount`, `-basic_settings`: in `-help`; decide
      whether user-facing

Cosmetic arg differences between `-help` and the docs (`<0|1>` vs `<1|0>`,
`<number>` vs a range) are not listed; `pal.*`/`tv.*` could show `-1.0-1.0`.

## features.html

Phase 3 done: new sections `CompuMate` and `KidVid` (added to the index TOC);
rawstream stays a command-line entry (docs/rawstream.md covers the format).

- [x] User Data, Linux: path is `$XDG_CONFIG_HOME/stella` (default
      `~/.config/stella`); mention the XDG variable
- [x] KidVid: verify the KidVidAudio.zip text (only mentioned in properties)
- [x] CompuMate cassette load/save: verify coverage
- [x] Movie/rawstream: `-rawstream` is in commandline.html; decide whether it
      needs a section (docs/rawstream.md exists)

## properties.html

Phase 2 done.  `CUSTOM` left out: no code creates that cart type.  Also
added the missing (1) marker on UASW (not autodetected).

- [x] Cart.Type: `DEVC` (16-bit DevCard RAM) missing
- [x] Cart.Type: `CUSTOM` (ARM) missing; decide whether user-facing
- [x] Cart.Type: `03e0` should be `03E0`
- [x] Cart.Type: AR forced by `.MP3`/`.WAV` too; E7 row lacks a comma
      (".E7 .E78")
- [x] Cart.Type: re-check the (1) no-autodetect / (2) debugger markers
      (EFF and DEVC are now autodetected)
- [x] Controller.Left/Right: `Joy2B+` is wrong; the parser only accepts
      `JOY_2B+` (case-insensitive), so the documented value falls back to Auto
- [x] Controller: AtariVox is now autodetected; drop its (1) marker?

## debugger.html

Phase 4 done.  New `MemoryView` section (+ TOC, and the missing TIA Tab TOC
entry).  Command list regenerated from DebuggerParser (now verbatim `help`).
Brace-free applies to breakIf, trapIf/ReadIf/WriteIf, saveStateIf,
stepWhile, function; `watch` still needs braces for spaces.  Prompt key table
replaced by a link to hotkeys.html#TextEditKeys (new anchor) plus
prompt-only keys: Shift + Home/End now SELECT (edit mapping wins), so the
old "scroll to beginning/end" rows were wrong.  The Memory View
caveat now names the affected schemes (03E0, 3E, 3E+, 3F, E0, E7 RAM, ELF
ROM data), from the support table in MemViewWindowDialog.cxx (confirmed by
Stephen 2026-12-10).

- [x] Memory View: no documentation at all (window, Alt + M, settings panel,
      breakpoints/traps from the map, supported carts)
- [x] Prompt command list: `busyRate` and `listTimers` missing; about 20
      one-line descriptions differ from `help`; regenerate from `help` output
- [x] Conditions no longer need surrounding `{}` (still accepted); the
      Expressions section says to "enclose the entire expression in curly
      braces"
- [x] Features list: add Memory View, disassembler improvements (multi-bank
      saveDis, '~' self-modified code, ZP code), dbg.logexec / dbg.script,
      PromptWidget editing (mouse selection, cut/copy/paste, undo/redo),
      busyRate, MVC widget, AR/Supercharger area, PlusROM area
- [x] Scripts: startup scripts now name dump/saveSnap files with a timestamp;
      'run' in a script takes effect once the script finishes; errors listed
      with line numbers; config/list/symbol files load before autoexec
- [x] Watches on expressions now work (`watch {a+1}`); verify examples
- [x] Prompt tab: document the new text-editing and mouse support
- [x] 'step'/'trace' honour their count argument; 'runTo'/'stepWhile' can be
      rewound; verify the command details

## Code issues found along the way (not docs)

`usage()` done (2026-12-09): now matches commandline.html (also `-video`
renderer list, `-dev.tia.type` lightsixer/juniorbug, `-plusroms.fixedid`,
`-<plr.|dev.>timemachine`); `-dis.color`, `-lastrom`, `-romloadcount` removed
from `-help` as not user-facing.  Then cut down to the common options plus
a pointer to commandline.html (the full list lives only in the docs now).

- [x] `usage()` still lists `-audio.device` and `-audio.fragment_size`, which
      no longer exist
- [x] StellaSettingsDialog could use help anchor `BasicSettings` (now exists)

- [x] `Settings::usage()` lacks `-aq`, `-lq1`, `-lq2`, `-rq1`, `-rq2`, `-ma`
      (QuadTari props handled in OSystem), `-<plr.|dev.>tm.*`,
      `-plr.cpurandom`, `-audio.dpc_pitch`
- [x] `usage()`: `-tv.phosphor <byrom|always|>` is truncated (also autoon,
      auto); `-dev.cpurandom <1|0>` actually takes a register list `SAXYP`
- [x] No help anchor: MemViewWindowDialog (`MemoryView`), TimeMachineDialog
      (`TimeMachine`), StellaSettingsDialog (`BasicSettings`), JoystickDialog
      (`DevicesPorts`), RomListSettings (`DisassemblySettings`)
- [x] RiotRamWidget: stale commented-out anchor removed (RamWidget already
      gives the grid "M6532")
- [ ] TiaOutputWidget / TiaInfoWidget help anchors are commented out: neither
      takes focus, so F1 never reaches them.  Fix needs a lookup change (e.g.
      fall back to the widget under the mouse).  DEFERRED (Stephen,
      2026-12-09): leave alone for now
- [ ] PARKED (Stephen will come back to it, 2026-12-10):
      PhysicalJoystickHandler::mapStelladaptors() (src/common/PJoystickHandler.cxx)
      indexes `int saOrder[] = { 1, 2 }` with saCount, which is incremented for
      every Stelladaptor/2600-daptor found.  Its comment claims setupJoysticks
      limits adaptors to two, but add() has no such limit, so a third adaptor
      reads saOrder[2] out of bounds (UB; its port is unpredictable).
      features.html says extra adaptors are ignored.  Suggested fix: skip
      further adaptors once saCount reaches 2 (and fix the stale comment).
      Long-standing, not an 8.0 regression.
