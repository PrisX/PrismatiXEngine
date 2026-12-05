#pragma once

#include <SDL3/SDL.h>

namespace px::graphics {

// Textures whose pixels the Runtime uploads once (images, rasterized text)
// or patches in place (glyph atlas pages).
//
// SDL's software renderer (the fallback where no GPU renderer starts, and
// the tests' renderer) run-length encodes every static texture on its first
// draw (SW_CreateTexture). SDL 3.4's SDL_BlitSurfaceClippedScaled, the path
// of a scaled draw inside a clip rectangle, decodes such a surface and then
// puts its encoded, null pixel pointer back: the texture draws nothing from
// then on and its pixels leak. SDL never encodes a streaming texture, so on
// the software renderer these textures are created streaming instead.

// SDL_TEXTUREACCESS_STATIC, or SDL_TEXTUREACCESS_STREAMING on the software
// renderer. A streaming texture takes SDL_UpdateTexture like a static one.
SDL_TextureAccess UploadedTextureAccess(SDL_Renderer* renderer);

// SDL_CreateTextureFromSurface, except that on the software renderer the
// texture is streaming (see above).
SDL_Texture* CreateTextureFromSurface(SDL_Renderer* renderer, SDL_Surface* surface);

}  // namespace px::graphics
