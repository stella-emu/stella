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

#ifndef OSYSTEM_STANDALONE_HXX
#define OSYSTEM_STANDALONE_HXX

#include "OSystem.hxx"

class StellaDb;

class OSystemStandalone : public OSystem
{
  public:

    OSystemStandalone();
    ~OSystemStandalone() override;

    shared_ptr<KeyValueRepository> getSettingsRepository() override;

    shared_ptr<CompositeKeyValueRepository> getPropertyRepository() override;

    shared_ptr<CompositeKeyValueRepositoryAtomic> getHighscoreRepository() override;

    /**
      Open a URL in the system browser, showing pages of the online manual
      from the locally installed copy when there is one.
    */
    bool openURL(string_view url) override;

  protected:

    void initPersistence(FSNode& basedir) override;

    string describePersistence() override;

    void getBaseDirectories(string& basedir, string& homedir,
                            bool useappdir, string_view usedir) override;

    /**
      Return the folders where this port may find the installed manual, best
      first; each must end in a path separator.
    */
    virtual StringList getDocsDirectories() const { return {}; }

  private:

    shared_ptr<StellaDb> myStellaDb;

    // Serves the local manual over HTTP, started the first time it's needed
    class DocsServer;
    unique_ptr<DocsServer> myDocsServer;
    bool myDocsSearched{false};

    // Following constructors and assignment operators not supported
    OSystemStandalone(const OSystemStandalone&) = delete;
    OSystemStandalone(OSystemStandalone&&) = delete;
    OSystemStandalone& operator=(const OSystemStandalone&) = delete;
    OSystemStandalone& operator=(OSystemStandalone&&) = delete;
};

#endif  // OSYSTEM_STANDALONE_HXX
