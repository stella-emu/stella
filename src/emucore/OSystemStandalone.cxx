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

#ifdef HTTP_LIB_SUPPORT
  #include <thread>
  #include "httplib/http_lib.hxx"
#endif

#include "FSNode.hxx"
#include "repository/sqlite/StellaDb.hxx"
#include "OSystemStandalone.hxx"

#ifdef HTTP_LIB_SUPPORT
/**
  Serves a folder over HTTP on the loopback interface only.  Browsers then
  keep each page's '#anchor', and need no access to the local filesystem.
*/
class OSystemStandalone::DocsServer
{
  public:
    explicit DocsServer(const string& dir)
    {
      // One request per connection, so no worker waits on a browser at exit
      myServer.set_keep_alive_max_count(1);
      // One resident worker, more on demand (browsers hold idle connections open)
      myServer.new_task_queue = [] { return new httplib::ThreadPool(1, 16); };

      if(myServer.set_mount_point("/", dir))
        myPort = myServer.bind_to_any_port("127.0.0.1");
      if(myPort > 0)
        myThread = std::thread([this] { myServer.listen_after_bind(); });
    }

    ~DocsServer()
    {
      myServer.stop();
      if(myThread.joinable())
        myThread.join();
    }

    // The port being served, or 0 if serving failed
    int port() const { return std::max(myPort, 0); }

  private:
    httplib::Server myServer;
    std::thread myThread;
    int myPort{0};

  private:
    // Following constructors and assignment operators not supported
    DocsServer(const DocsServer&) = delete;
    DocsServer(DocsServer&&) = delete;
    DocsServer& operator=(const DocsServer&) = delete;
    DocsServer& operator=(DocsServer&&) = delete;
};
#else
class OSystemStandalone::DocsServer
{
  public:
    explicit DocsServer(const string&) { }
    static int port() { return 0; }
};
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
OSystemStandalone::OSystemStandalone() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
OSystemStandalone::~OSystemStandalone() = default;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystemStandalone::initPersistence(FSNode& basedir)
{
  myStellaDb = std::make_shared<StellaDb>(basedir.getPath(), "stella");
  myStellaDb->initialize();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string OSystemStandalone::describePersistence()
{
  return (myStellaDb && myStellaDb->isValid()) ? myStellaDb->databaseFileName() : "none";
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
shared_ptr<KeyValueRepository> OSystemStandalone::getSettingsRepository()
{
  return {myStellaDb, &myStellaDb->settingsRepository()};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
shared_ptr<CompositeKeyValueRepository> OSystemStandalone::getPropertyRepository()
{
  return {myStellaDb, &myStellaDb->propertyRepository()};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
shared_ptr<CompositeKeyValueRepositoryAtomic> OSystemStandalone::getHighscoreRepository()
{
  return {myStellaDb, &myStellaDb->highscoreRepository()};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OSystemStandalone::getBaseDirectories(
    string& basedir, string& homedir, bool useappdir, string_view usedir)
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OSystemStandalone::openURL(string_view url)
{
  if(url.starts_with(MANUAL_URL))
  {
    // Look for the local manual once, serving the first folder that holds it
    if(!myDocsSearched)
    {
      myDocsSearched = true;
      const StringList dirs = getDocsDirectories();
      const auto it = std::ranges::find_if(dirs, [](const string& dir) {
        return FSNode(dir + "index.html").isFile();
      });
      if(it != dirs.end())
      {
        // Windows can't stat a folder named with a trailing separator
        string dir = FSNode(*it).getPath();
        if(dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\'))
          dir.pop_back();
        myDocsServer = std::make_unique<DocsServer>(dir);
      }
    }
    if(myDocsServer && myDocsServer->port() > 0)
      return OSystem::openURL(std::format("http://127.0.0.1:{}/{}",
          myDocsServer->port(), url.substr(MANUAL_URL.size())));
  }
  return OSystem::openURL(url);
}
