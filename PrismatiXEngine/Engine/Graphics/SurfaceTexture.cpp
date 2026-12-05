#include "Engine/Graphics/SurfaceTexture.h"

#include <cstring>

namespace px::graphics {
namespace {

bool IsSoftwareRenderer(SDL_Renderer* renderer) {
    const char* name = renderer ? SDL_GetRendererName(renderer) : nullptr;
    return name != nullptr && std::strcmp(name, SDL_SOFTWARE_RENDERER) == 0;
}

}  // namespace

SDL_TextureAccess UploadedTextureAccess(SDL_Renderer* renderer) {
    return IsSoftwareRenderer(renderer) ? SDL_TEXTUREACCESS_STREAMING : SDL_TEXTUREACCESS_STATIC;
}

SDL_Texture* CreateTextureFromSurface(SDL_Renderer* renderer, SDL_Surface* surface) {
    if (!IsSoftwareRenderer(renderer) || !surface) return SDL_CreateTextureFromSurface(renderer, surface);
    // RGBA32 holds every format SDL_image and SDL_ttf produce, a colour key
    // as transparency included, and the software renderer draws it directly.
    SDL_Surface* rgba = surface->format == SDL_PIXELFORMAT_RGBA32
                            ? surface
                            : SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    if (!rgba) return nullptr;
    SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                             SDL_TEXTUREACCESS_STREAMING, rgba->w, rgba->h);
    bool uploaded = false;
    if (texture && SDL_LockSurface(rgba)) {
        uploaded = SDL_UpdateTexture(texture, nullptr, rgba->pixels, rgba->pitch);
        SDL_UnlockSurface(rgba);
    }
    if (rgba != surface) SDL_DestroySurface(rgba);
    if (!uploaded) {
        if (texture) SDL_DestroyTexture(texture);
        return nullptr;
    }
    // The same blending and modulation SDL_CreateTextureFromSurface sets.
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
    if (!SDL_ISPIXELFORMAT_ALPHA(surface->format) && !SDL_SurfaceHasColorKey(surface))
        (void)SDL_GetSurfaceBlendMode(surface, &blend);
    (void)SDL_SetTextureBlendMode(texture, blend);
    Uint8 r = 255, g = 255, b = 255, a = 255;
    (void)SDL_GetSurfaceColorMod(surface, &r, &g, &b);
    (void)SDL_GetSurfaceAlphaMod(surface, &a);
    (void)SDL_SetTextureColorMod(texture, r, g, b);
    (void)SDL_SetTextureAlphaMod(texture, a);
    return texture;
}

}  // namespace px::graphics
