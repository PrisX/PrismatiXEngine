// Helpers shared by the Renderer2D sources (Renderer2D.cpp, Renderer2DEffects.cpp,
// Renderer2DImages.cpp and Renderer2DText.cpp); not part of its interface.
#pragma once

#include "Engine/Core/Types.h"

#include <SDL3/SDL_pixels.h>

namespace px::graphics {

// An 8-bit colour as SDL's float colour, its alpha scaled by `alphaScale`.
inline SDL_FColor ToFColor(const Color c, const float alphaScale = 1.0f) {
    return SDL_FColor{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, (c.a / 255.0f) * alphaScale};
}

}  // namespace px::graphics
