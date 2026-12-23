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

#ifndef BILINEAR_BLITTER_HXX
#define BILINEAR_BLITTER_HXX

class FBBackendSDL;

#include "Blitter.hxx"
#include "SDL_lib.hxx"

class BilinearBlitter : public Blitter {

  public:

    BilinearBlitter(FBBackendSDL& fb, bool interpolate);

    ~BilinearBlitter() override;

    void reinitialize(
      SDL_Rect srcRect, SDL_Rect destRect, bool enableBlend,
      uInt8 blendLevel, bool isStatic
    ) override;

    void blit(SDL_Surface& surface, bool upload) override;

  private:
    FBBackendSDL& myFB;

    SDL_Texture* myTexture{nullptr};
    SDL_Texture* mySecondaryTexture{nullptr};
    SDL_Rect mySrcRect{};
    SDL_Rect myDstRect{};
    SDL_FRect mySrcFRect{};
    SDL_FRect myDstFRect{};

    // Allocated texture dimensions.  The textures are only recreated when the
    // source grows beyond this; a shrinking source reuses the existing texture
    // and renders a sub-rect, so a live window resize does not thrash textures.
    int myTexW{0};
    int myTexH{0};

    bool myEnableBlend{false};
    uInt8 myBlendLevel{100};
    bool myInterpolate{false};
    bool myTexturesAreAllocated{false};
    bool myRecreateTextures{false};

    // Static data changes rarely, so it gets a single texture created as
    // SDL_TEXTUREACCESS_STATIC rather than a double-buffered streaming pair
    bool myIsStatic{false};

    // The textures don't hold the surface's current source rect yet, so the
    // next blit must upload regardless of whether the pixels changed
    bool myUploadPending{true};

    // The texel past the source's right/bottom edges must be cleared
    bool myClearBorder{true};

  private:

    void free();

    void recreateTexturesIfNecessary();

    void clearBorder(SDL_Texture* texture) const;

  private:
    BilinearBlitter(const BilinearBlitter&) = delete;
    BilinearBlitter(BilinearBlitter&&) = delete;
    BilinearBlitter& operator=(const BilinearBlitter&) = delete;
    BilinearBlitter& operator=(BilinearBlitter&&) = delete;
};

#endif  // BILINEAR_BLITTER_HXX
