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

#include <chrono>
#include <thread>

#include "Logger.hxx"
#include "MediaFactory.hxx"
#include "Settings.hxx"
#include "Version.hxx"
#include "VersionCompare.hxx"
#include "UpdateChecker.hxx"

#include "json/json_lib.hxx"

using nlohmann::json;

namespace {
  // The latest full release; never a draft or pre-release
  constexpr string_view RELEASE_URL =
    "https://api.github.com/repos/stella-emu/stella/releases/latest";

  int today()
  {
    using namespace std::chrono;
    return I32(floor<days>(system_clock::now()).time_since_epoch().count());
  }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
UpdateChecker::UpdateChecker(Settings& settings)
  : mySettings{settings},
    myClient{MediaFactory::createHttpsClient()}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
UpdateChecker::~UpdateChecker()
{
  // Let a running check finish, but never hold up quitting for long
  if(myReply.valid())
    myReply.wait_for(std::chrono::seconds(1));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool UpdateChecker::isSupported() const
{
  return myClient->isSupported();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool UpdateChecker::needsConsent() const
{
  return mySettings.getString(SETTING_ENABLED) == VALUE_ASK && isSupported();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void UpdateChecker::setEnabled(bool enable)
{
  mySettings.setValue(SETTING_ENABLED, enable);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void UpdateChecker::start()
{
  if(myReply.valid() || !isSupported())
    return;

  // Detached, since std::async would make its future block on destruction
  std::promise<string> reply;
  myReply = reply.get_future();
  std::thread([client = myClient, reply = std::move(reply)] mutable {
    reply.set_value(client->get(string{RELEASE_URL}));
  }).detach();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void UpdateChecker::startIfDue()
{
  if(myAutoCheckDone || !mySettings.getBool(SETTING_ENABLED))
    return;

  myAutoCheckDone = true;
  if(mySettings.getInt(SETTING_LAST_CHECK) != today())
    start();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
UpdateChecker::State UpdateChecker::takeResult()
{
  if(!myReply.valid())
    return State::Idle;
  if(myReply.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return State::Checking;

  const json release = json::parse(myReply.get(), nullptr, false);
  if(!release.is_object() || !release.contains("tag_name") ||
     !release["tag_name"].is_string())
  {
    Logger::error("Update check failed");
    return State::Failed;
  }

  mySettings.setValue(SETTING_LAST_CHECK, today());
  myLatestVersion = release["tag_name"].get<string>();

  return isNewerVersion(myLatestVersion, STELLA_VERSION)
    ? State::Available : State::UpToDate;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void UpdateChecker::skipLatest()
{
  mySettings.setValue(SETTING_SKIP, myLatestVersion);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool UpdateChecker::isLatestSkipped() const
{
  return mySettings.getString(SETTING_SKIP) == myLatestVersion;
}
