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

#ifndef QIS_BLITTER_HXX
#define QIS_BLITTER_HXX

class FBBackendSDL;

#include "SDL_lib.hxx"

class BlitterSDL {

  public:

    explicit BlitterSDL(FBBackendSDL& fb);

    ~BlitterSDL();

    void reinitialize(
      SDL_Rect srcRect, SDL_Rect destRect, bool enableBlend,
      uInt8 blendLevel, bool isStatic
    );

    void blit(SDL_Surface& surface, bool upload);

  private:

    enum class ScalingMode {
      Bilinear, NearestNeightbour, Qis
    };

  private:

    FBBackendSDL& myFB;

    SDL_Texture* mySrcTexture{nullptr};
    SDL_Texture* mySecondarySrcTexture{nullptr};
    SDL_Texture* myIntermediateTexture{nullptr};
    SDL_Texture* mySecondaryIntermediateTexture{nullptr};

    SDL_Rect  mySrcRect{};
    SDL_Rect  myIntermediateRect{};
    SDL_Rect  myDstRect{};
    SDL_FRect mySrcFRect{};
    SDL_FRect myIntermediateFRect{};
    SDL_FRect myDstFRect{};

    uInt8 myBlendLevel{100};
    bool myEnableBlend{false};
    bool myTexturesAreAllocated{false};
    bool myRecreateTextures{false};
    ScalingMode myScalingMode{ScalingMode::Qis};

    // Static data changes rarely, so it gets a single texture created as
    // SDL_TEXTUREACCESS_STATIC rather than a double-buffered streaming pair
    bool myIsStatic{false};

    // The textures don't hold the surface's current source rect yet, so the
    // next blit must upload regardless of whether the pixels changed
    bool myUploadPending{true};

  private:

    void free();

    void recreateTexturesIfNecessary();

    void blitToIntermediateIfNecessary();

  private:
    BlitterSDL(const BlitterSDL&) = delete;
    BlitterSDL(BlitterSDL&&) = delete;
    BlitterSDL& operator=(const BlitterSDL&) = delete;
    BlitterSDL& operator=(BlitterSDL&&) = delete;
};

#endif  // QIS_BLITTER_HXX
