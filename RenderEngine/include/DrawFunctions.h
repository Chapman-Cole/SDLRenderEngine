#ifndef DRAWFUNCTIONS_H
#define DRAWFUNCTIONS_H

#include "GPUText.h"
#include "GPUTexture.h"
#include "RenderColor.h"
#include "RenderContext.h"

// Position refers to the top left corner of the rectangle. Both the position and size
// parameters should be in pixels.
void DrawRectangle(RenderContext* renderContext, float position[2], float size[2], RenderColor* color);

// Position refers to the top left corner of the rectangle. Both the position and size
// parameters should be in pixels. The cornerRadii should also be in pixels.
void DrawRectangleRounded(RenderContext* renderContext, float position[2], float size[2], RenderColor* color, float cornerRadii[4]);

void DrawCircle(RenderContext* renderContext, float center[2], float radius, RenderColor* color);

void DrawText(RenderContext* renderContext, GPUText* text, float position[2]);

void DrawInputContext(RenderContext* renderContext, InputContext* inputContext);

#define HIGHLIGHT_TOP_LEFT_BEZEL_OUT (1 << 0)
#define HIGHLIGHT_TOP_RIGHT_BEZEL_OUT (1 << 1)
#define HIGHLIGHT_BOTTOM_LEFT_BEZEL_OUT (1 << 2)
#define HIGHLIGHT_BOTTOM_RIGHT_BEZEL_OUT (1 << 3)
#define HIGHLIGHT_TOP_LEFT_NO_BEZEL (1 << 4)
#define HIGHLIGHT_TOP_RIGHT_NO_BEZEL (1 << 5)
#define HIGHLIGHT_BOTTOM_LEFT_NO_BEZEL (1 << 6)
#define HIGHLIGHT_BOTTOM_RIGHT_NO_BEZEL (1 << 7)
void DrawTextHighlight(RenderContext* renderContext, float position[2], float size[2], RenderColor* color, float cornerRadius, uint32_t flags);

void DrawTextureQuad(RenderContext* renderContext, float position[2], float size[2], GPUTexture* texture, SDL_GPUSampler* sampler);

#endif
