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
//
//   Based on code from ScummVM - Scumm Interpreter
//   Copyright (C) 2002-2004 The ScummVM project
//============================================================================

#include "GuiObject.hxx"
#include "Widget.hxx"

// The constructor and destructor are defined here (instead of inline in the
// header) so that Widget is a complete type wherever ~vector<unique_ptr<Widget>>
// (the type of _children) needs to be instantiated.

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
GuiObject::GuiObject(OSystem& osystem, DialogContainer& parent, Dialog& dialog,
                     int w, int h)
  : myOSystem{osystem},
    myParent{parent},
    myDialog{dialog},
    _w{w}, _h{h} { }

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
GuiObject::~GuiObject() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string GuiObject::manualURL(string_view anchor)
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
    { "BankswitchInformation",   "debugger-widgets" },
    { "CartridgeRAMInformation", "debugger-widgets" },
    { "MemoryView",              "debugger-widgets" },
  });

  const auto it = std::ranges::find(PAGES, anchor, &decltype(PAGES)::value_type::first);
  const string_view page = it != PAGES.end() ? it->second : "index";

  // The build's local docs/ folder when it names one, else the online manual
#ifdef STELLA_DOCS_DIR
  static constexpr string_view BASE = "file://" STELLA_DOCS_DIR "/";
#else
  static constexpr string_view BASE = "https://stella-emu.github.io/docs/";
#endif

  return std::format("{}{}.html#{}", BASE, page, anchor);
}
