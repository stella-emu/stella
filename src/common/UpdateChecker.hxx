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

#ifndef UPDATE_CHECKER_HXX
#define UPDATE_CHECKER_HXX

#include <future>

#include "bspf.hxx"

class HttpsClient;
class Settings;

/**
  Finds out whether a newer Stella release exists, without blocking.  The
  request runs in its own thread; its result is picked up by whichever
  dialog calls takeResult().

  @author  Stephen Anthony
*/
class UpdateChecker
{
  public:
    enum class State: uInt8 { Idle, Checking, UpToDate, Available, Failed };

    static constexpr string_view SETTING_ENABLED    = "updates";
    static constexpr string_view SETTING_LAST_CHECK = "updates.lastcheck";
    static constexpr string_view SETTING_SKIP       = "updates.skip";
    // Value of SETTING_ENABLED until the user has decided
    static constexpr string_view VALUE_ASK = "ask";

  public:
    explicit UpdateChecker(Settings& settings);
    ~UpdateChecker();

    /** Can this system check for updates at all? */
    bool isSupported() const;

    /** Has the user yet to be asked about automatic checks? */
    bool needsConsent() const;
    void setEnabled(bool enable);

    /** Start a check, unless one is already running */
    void start();

    /** Start the automatic check, if it is enabled and due (once a day) */
    void startIfDue();

    /** Get the current state; a finished check is reported only once */
    State takeResult();

    /** The latest release, as of the last successful check */
    const string& latestVersion() const { return myLatestVersion; }

    /** Never announce the latest version again */
    void skipLatest();
    bool isLatestSkipped() const;

  private:
    Settings& mySettings;

    // Shared with the running check, which may outlive us
    shared_ptr<HttpsClient> myClient;

    // The reply to the running check, if any
    std::future<string> myReply;
    string myLatestVersion;

    // The automatic check runs at most once per session, even if it fails
    bool myAutoCheckDone{false};

  private:
    // Following constructors and assignment operators not supported
    UpdateChecker() = delete;
    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker(UpdateChecker&&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;
    UpdateChecker& operator=(UpdateChecker&&) = delete;
};

#endif  // UPDATE_CHECKER_HXX
