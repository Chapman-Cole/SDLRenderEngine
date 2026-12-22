#include "DrawFunctions.h"
#include "InputContext.h"

typedef struct float2 {
    float x;
    float y;
} float2;

typedef struct float3 {
    union {
        float x;
        float r;
    };
    union {
        float y;
        float g;
    };
    union {
        float z;
        float b;
    };
} float3;

typedef struct float4 {
    union {
        float x;
        float r;
    };
    union {
        float y;
        float g;
    };
    union {
        float z;
        float b;
    };
    union {
        float w;
        float a;
    };
} float4;

typedef struct TextVertexUniform {
    float2 size;
    float2 position;
    float2 windowDims;
    float2 pad;
} TextVertexUniform;

typedef struct TextFragmentUniform {
    TextRenderInfoImageType imageType;
    float3 pad;
} TextFragmentUniform;

typedef struct RectangleVertexUniform {
    float2 position;
    float2 size;
    float2 windowDims;
    float2 pad;
} RectangleVertexUniform;

typedef struct RectangleFragmentUniform {
    float4 color;
    float2 position;
    float2 size;
    float4 cornerRadii;
} RectangleFragmentUniform;

typedef struct CircleVertexUniform {
    float2 center;
    float2 windowDims;
    float radius;
    float aspectRatio;
    float2 pad;
} CircleVertexUniform;

typedef struct CircleFragmentUniform {
    float4 color;
    float2 center;
    float radius;
    float aspectRatio;
} CircleFragmentUniform;

typedef struct TextCursorVertexUniform {
    float2 position;
    float2 size;
    float2 windowDims;
    float2 pad;
} TextCursorVertexUniform;

typedef struct TextCursorFragmentUniform {
    float4 color;
} TextCursorFragmentUniform;

typedef struct TextHighlightVertexUniform {
    float2 position;
    float2 size;
    float2 windowDims;
    float cornerRadius;
    float pad;
} TextHighlightVertexUniform;

typedef struct TextHighlightFragmentUniform {
    float4 color;
    float2 position;
    float2 size;
    float cornerRadius;
    uint32_t flags;
    float2 pad;
} TextHighlightFragmentUniform;

typedef struct TextureQuadVertexUniform {
    float2 position;
    float2 size;
    float2 windowDims;
    float2 pad;
} TextureQuadVertexUniform;

#define set_float4(arr, x, y, z, w) (arr[0] = x; arr[1] = y; arr[2] = z; arr[3] = w;)

void DrawRectangle(RenderContext* renderContext, float position[2], float size[2], float color[4]) {
    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_RECTANGLE]);

    RectangleVertexUniform vertexUniform = (RectangleVertexUniform){
        .position = (float2){position[0], position[1]},
        .size = (float2){size[0], size[1]},
        .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
        .pad = {0},
    };

    SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

    RectangleFragmentUniform fragmentUniform = (RectangleFragmentUniform){
        .color = (float4){color[0], color[1], color[2], color[3]},
        .position = (float2){position[0], position[1]},
        .size = (float2){size[0], size[1]},
        .cornerRadii = (float4){0.0f, 0.0f, 0.0f, 0.0f},
    };

    SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &fragmentUniform, sizeof(fragmentUniform));

    SDL_DrawGPUPrimitives(renderContext->renderPass, 6, 1, 0, 0);
}

void DrawRectangleRounded(RenderContext* renderContext, float position[2], float size[2], float color[4], float cornerRadii[4]) {
    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_RECTANGLE]);

    RectangleVertexUniform vertexUniform = (RectangleVertexUniform){
        .position = (float2){position[0], position[1]},
        .size = (float2){size[0], size[1]},
        .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
        .pad = {0},
    };

    SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

    RectangleFragmentUniform fragmentUniform = (RectangleFragmentUniform){
        .color = (float4){color[0], color[1], color[2], color[3]},
        .position = (float2){position[0], position[1]},
        .size = (float2){size[0], size[1]},
        .cornerRadii = (float4){cornerRadii[0], cornerRadii[1], cornerRadii[2], cornerRadii[3]},
    };

    SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &fragmentUniform, sizeof(fragmentUniform));

    SDL_DrawGPUPrimitives(renderContext->renderPass, 6, 1, 0, 0);
}

void DrawCircle(RenderContext* renderContext, float center[2], float radius, float color[4]) {
    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_CIRCLE]);

    CircleVertexUniform vertexUniform = (CircleVertexUniform){
        .center = (float2){center[0], center[1]},
        .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
        .radius = radius,
        .aspectRatio = renderContext->aspectRatio,
        .pad = {0},
    };

    SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

    CircleFragmentUniform fragmentUniform = (CircleFragmentUniform){
        .color = (float4){color[0], color[1], color[2], color[3]},
        .center = (float2){center[0], center[1]},
        .radius = radius,
        .aspectRatio = renderContext->aspectRatio,
    };

    SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &fragmentUniform, sizeof(fragmentUniform));

    SDL_DrawGPUPrimitives(renderContext->renderPass, 6, 1, 0, 0);
}

void DrawText(RenderContext* renderContext, GPUText* text, float position[2]) {
    // If the number of lines is 0, then just skip rendering entirely
    if (text->string_len == 0) {
        return;
    }

    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_TEXT]);

    // It is necessary to add the height of the text plus the font's descender because this function treats rendering
    // with downwards as positive y, but the generated vertices treat upwards as positive y, hence the need to add
    // the text height. The font's descender, which is negative and therefore shifts the text up through addition since y down is positive, must also be added because the vertices are allowed to dip below
    // zero, which means that simply adding the text's height would still result result in characters with a descender peeking outside
    // the layout box.
    TextVertexUniform vertexUniform = (TextVertexUniform){
        .size = (float2){(float)text->width, (float)text->height},
        .position = (float2){position[0], position[1] + text->height + TEXTAPI_GetFontDescender(text->font)},
        .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
        .pad = {0},
    };

    SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

    TextFragmentUniform fragmentUniform = (TextFragmentUniform){
        .imageType = TEXT_RENDER_INFO_IMAGE_TYPE_ALPHA_ONLY,
    };

    SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &fragmentUniform, sizeof(fragmentUniform));

    for (Uint32 i = 0; i < text->numAtlasses; i++) {

        SDL_BindGPUVertexBuffers(
            renderContext->renderPass,
            0,
            (SDL_GPUBufferBinding[]){{
                .buffer = text->atlasses[i].vertexBuffer->buffer,
                .offset = 0,
            }},
            1);

        SDL_BindGPUIndexBuffer(
            renderContext->renderPass,
            &(SDL_GPUBufferBinding){
                .buffer = text->atlasses[i].indexBuffer->buffer,
                .offset = 0,
            },
            SDL_GPU_INDEXELEMENTSIZE_32BIT);

        SDL_BindGPUFragmentSamplers(
            renderContext->renderPass,
            0,
            (SDL_GPUTextureSamplerBinding[]){{
                .sampler = renderContext->appContext->textSampler,
                .texture = text->atlasses[0].atlas,
            }},
            1);

        SDL_DrawGPUIndexedPrimitives(renderContext->renderPass, text->atlasses[i].numIndices, 1, 0, 0, 0);
    }
}

void DrawTextHighlight(RenderContext* renderContext, float position[2], float size[2], float color[4], float cornerRadius, uint32_t flags) {
    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_TEXT_HIGHLIGHT]);

    TextHighlightVertexUniform vertexUniform = (TextHighlightVertexUniform){
        .size = (float2){size[0], size[1]},
        .position = (float2){position[0], position[1]},
        .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
        .cornerRadius = cornerRadius,
    };
    SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

    TextHighlightFragmentUniform fragmentUniform = (TextHighlightFragmentUniform){
        .color = (float4){color[0], color[1], color[2], color[3]},
        .position = (float2){position[0], position[1]},
        .size = (float2){size[0], size[1]},
        .cornerRadius = cornerRadius,
        .flags = flags,
    };
    SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &fragmentUniform, sizeof(fragmentUniform));

    SDL_DrawGPUPrimitives(renderContext->renderPass, 6, 1, 0, 0);
}

void DrawInputContext(RenderContext* renderContext, InputContext* inputContext) {
    long fontDescender = TEXTAPI_GetFontDescender(inputContext->font);

    bool scissorStateWasUpdated = false;
    switch (inputContext->layoutMode) {
    case INPUT_CONTEXT_LAYOUT_MODE_UNBOUNDED: {
        // No need to set gpu scissor
    } break;

    case INPUT_CONTEXT_LAYOUT_MODE_BOUNDED_CUTOFF: {
        scissorStateWasUpdated = true;
        SDL_SetGPUScissor(
            renderContext->renderPass,
            &(SDL_Rect){
                .x = (int)inputContext->layout.x,
                .y = (int)inputContext->layout.y,
                .w = (int)inputContext->layout.width,
                .h = (int)inputContext->layout.height,
            });
    } break;

    case INPUT_CONTEXT_LAYOUT_MODE_SCROLLABLE: {
        scissorStateWasUpdated = true;
        SDL_SetGPUScissor(
            renderContext->renderPass,
            &(SDL_Rect){
                .x = (int)inputContext->layout.x,
                .y = (int)inputContext->layout.y,
                .w = (int)inputContext->layout.width,
                .h = (int)inputContext->layout.height,
            });

    } break;

    default: {
        // By default don't set gpu scissor state
    } break;
    }

    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_TEXT]);

    int offsetY = inputContext->layout.y + inputContext->lineRenderOffsetY;
    for (int i = inputContext->lineRenderIndexStart; i <= inputContext->lineRenderIndexEnd; i++) {
        TextRenderInfo currInfo = inputContext->buffer.arr[i].renderInfo;

        if (currInfo.lineCount == 0) {
            offsetY += inputContext->line_spacing;
            continue;
        }

        TextVertexUniform vertexUniform = (TextVertexUniform){
            .size = (float2){currInfo.textWidth, currInfo.textHeight},
            .position = (float2){
                inputContext->layout.x - inputContext->scrollHorizontalOffset,
                offsetY - inputContext->scrollVerticalOffset + currInfo.textHeight + fontDescender /* There is an explanation of the textHeight and fontDescender in the DrawText function */,
            },
            .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
            .pad = {0},
        };
        SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

        for (int k = 0; k < currInfo.sequence.len; k++) {
            TextRenderInfoSequence currSequence = currInfo.sequence.arr[k];

            TextFragmentUniform fragmentUniform = (TextFragmentUniform){
                .imageType = currSequence.imageType,
                .pad = {0},
            };
            SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &fragmentUniform, sizeof(fragmentUniform));

            SDL_BindGPUVertexBuffers(
                renderContext->renderPass,
                0,
                (SDL_GPUBufferBinding[]){{
                    .buffer = currSequence.vertexBuffer->buffer,
                    .offset = 0,
                }},
                1);

            SDL_BindGPUIndexBuffer(
                renderContext->renderPass,
                &(SDL_GPUBufferBinding){
                    .buffer = currSequence.indexBuffer->buffer,
                    .offset = 0,
                },
                SDL_GPU_INDEXELEMENTSIZE_32BIT);

            SDL_BindGPUFragmentSamplers(
                renderContext->renderPass,
                0,
                (SDL_GPUTextureSamplerBinding[]){{
                    .sampler = renderContext->appContext->textSampler,
                    .texture = currSequence.atlas,
                }},
                1);

            SDL_DrawGPUIndexedPrimitives(renderContext->renderPass, currSequence.numIndices, 1, 0, 0, 0);
        }

        offsetY += inputContext->line_spacing;
    }

    // Render highlights here
    int startLineIndex = 0;
    int endLineIndex = 0;
    int startIndex = 0;
    int endIndex = 0;
    if (inputContext->cursorLine >= inputContext->highlightStartLineIndex) {
        endLineIndex = inputContext->cursorLine;
        endIndex = inputContext->cursorIndex;
        startLineIndex = inputContext->highlightStartLineIndex;
        startIndex = inputContext->highlightStartIndex;
    } else {
        endLineIndex = inputContext->highlightStartLineIndex;
        endIndex = inputContext->highlightStartIndex;
        startLineIndex = inputContext->cursorLine;
        startIndex = inputContext->cursorIndex;
    }

    int highlightOffsetY = inputContext->layout.y;
    highlightOffsetY += startLineIndex * inputContext->line_spacing;

    if (startLineIndex == endLineIndex) {
        if (endIndex != startIndex) {
            int offsetX = 0;
            int tempY;
            int lineWidth, lineHeight;
            if (endIndex > startIndex) {
                TEXTAPI_MeasureText(
                    inputContext->font,
                    &inputContext->buffer.arr[startLineIndex].arr[startIndex],
                    endIndex - startIndex,
                    &lineWidth, &lineHeight);
                if (startIndex > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        inputContext->buffer.arr[startLineIndex].arr,
                        startIndex,
                        &offsetX, &tempY);
                }
            } else if (startIndex > endIndex) {
                TEXTAPI_MeasureText(
                    inputContext->font,
                    &inputContext->buffer.arr[startLineIndex].arr[endIndex],
                    startIndex - endIndex,
                    &lineWidth, &lineHeight);
                if (endIndex > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        inputContext->buffer.arr[startLineIndex].arr,
                        endIndex,
                        &offsetX, &tempY);
                }
            }

            DrawRectangleRounded(
                renderContext,
                (float[2]){
                    inputContext->layout.x - inputContext->scrollHorizontalOffset + offsetX,
                    highlightOffsetY - inputContext->scrollVerticalOffset,
                },
                (float[2]){lineWidth, inputContext->line_spacing},
                (float*)(&inputContext->highlightColor),
                (float[4]){inputContext->highlightRadius, inputContext->highlightRadius, inputContext->highlightRadius, inputContext->highlightRadius});
        }
    } else {
        int highlightRenderIndexStart;
        if (startLineIndex > inputContext->lineRenderIndexStart) {
            highlightRenderIndexStart = startLineIndex;
        } else {
            highlightRenderIndexStart = inputContext->lineRenderIndexStart;
            highlightOffsetY += inputContext->line_spacing * (inputContext->lineRenderIndexStart - startLineIndex);
        }

        int highlightRenderIndexEnd = SDL_min(endLineIndex, inputContext->lineRenderIndexEnd);

        int offsetX = 0;
        int prevOffsetX = 0;
        int tempY;
        int prevLineWidth, prevLineHeight;
        int lineWidth, lineHeight;
        int nextLineWidth, nextLineHeight;

        // If the starting index of the highlight doesn't show up in the current view,
        // then it is necessary to manually initialize prevLineWidth, prevLineHeight, lineWidth,
        // lineHeight
        if (highlightRenderIndexStart > startLineIndex) {
            if (highlightRenderIndexStart - 1 == startLineIndex) {
                if (inputContext->buffer.arr[startLineIndex].len - startIndex > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        &inputContext->buffer.arr[startLineIndex].arr[startIndex],
                        inputContext->buffer.arr[startLineIndex].len - startIndex,
                        &prevLineWidth, &prevLineHeight);
                } else {
                    prevLineWidth = 0;
                    prevLineHeight = 0;
                }

                if (startIndex > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        inputContext->buffer.arr[startLineIndex].arr,
                        startIndex,
                        &offsetX, &tempY);
                }
            } else {
                if (inputContext->buffer.arr[highlightRenderIndexStart - 1].len > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        inputContext->buffer.arr[highlightRenderIndexStart - 1].arr,
                        inputContext->buffer.arr[highlightRenderIndexStart - 1].len,
                        &prevLineWidth, &prevLineHeight);
                } else {
                    TEXTAPI_MeasureText(inputContext->font, " ", 1, &prevLineWidth, &prevLineHeight);
                }
            }

            if (inputContext->buffer.arr[highlightRenderIndexStart].len > 0) {
                TEXTAPI_MeasureText(
                    inputContext->font,
                    inputContext->buffer.arr[highlightRenderIndexStart].arr,
                    inputContext->buffer.arr[highlightRenderIndexStart].len,
                    &lineWidth, &lineHeight);
            } else {
                TEXTAPI_MeasureText(inputContext->font, " ", 1, &lineWidth, &lineHeight);
            }
        }

        for (int i = highlightRenderIndexStart; i <= highlightRenderIndexEnd; i++) {
            uint32_t highlightFlags = HIGHLIGHT_TOP_LEFT_NO_BEZEL | HIGHLIGHT_BOTTOM_LEFT_NO_BEZEL;
            offsetX = 0;
            if (i == startLineIndex) {
                highlightFlags = 0;

                if (startIndex > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        inputContext->buffer.arr[i].arr,
                        startIndex,
                        &offsetX, &tempY);
                }

                if (i + 1 < endLineIndex) {
                    if (inputContext->buffer.arr[i + 1].len > 0) {
                        TEXTAPI_MeasureText(
                            inputContext->font,
                            inputContext->buffer.arr[i + 1].arr,
                            inputContext->buffer.arr[i + 1].len,
                            &nextLineWidth, &nextLineHeight);
                    } else {
                        TEXTAPI_MeasureText(inputContext->font, " ", 1, &nextLineWidth, &nextLineHeight);
                    }
                } else {
                    if (endIndex > 0) {
                        TEXTAPI_MeasureText(
                            inputContext->font,
                            inputContext->buffer.arr[i + 1].arr,
                            endIndex,
                            &nextLineWidth, &nextLineHeight);
                    } else {
                        nextLineWidth = 0;
                        nextLineHeight = inputContext->line_spacing;
                    }
                }

                if (inputContext->buffer.arr[i].len - startIndex > 0) {
                    TEXTAPI_MeasureText(
                        inputContext->font,
                        &inputContext->buffer.arr[i].arr[startIndex],
                        inputContext->buffer.arr[i].len - startIndex,
                        &lineWidth, &lineHeight);
                } else {
                    lineWidth = 0;
                    lineHeight = inputContext->line_spacing;
                    goto continue_loop_without_drawing;
                }

                if (nextLineWidth > offsetX + lineWidth) {
                    highlightFlags |= HIGHLIGHT_BOTTOM_RIGHT_BEZEL_OUT;
                } else if (nextLineWidth == offsetX + lineWidth) {
                    highlightFlags |= HIGHLIGHT_BOTTOM_RIGHT_NO_BEZEL;
                }

                if (offsetX < nextLineWidth) {
                    highlightFlags |= HIGHLIGHT_BOTTOM_LEFT_BEZEL_OUT;
                }
            } else if (i == endLineIndex) {
                if (endIndex > 0) {
                    highlightFlags = 0;
                    if (prevOffsetX == 0) {
                        highlightFlags |= HIGHLIGHT_TOP_LEFT_NO_BEZEL;
                    }

                    if (lineWidth > prevOffsetX && lineWidth < prevOffsetX + prevLineWidth) {
                        highlightFlags |= HIGHLIGHT_TOP_RIGHT_BEZEL_OUT;
                    } else if (lineWidth == prevOffsetX + prevLineWidth) {
                        highlightFlags |= HIGHLIGHT_TOP_RIGHT_NO_BEZEL;
                    }
                } else {
                    break;
                }
            } else {
                if (i + 1 < endLineIndex) {
                    if (inputContext->buffer.arr[i + 1].len > 0) {
                        TEXTAPI_MeasureText(
                            inputContext->font,
                            inputContext->buffer.arr[i + 1].arr,
                            inputContext->buffer.arr[i + 1].len,
                            &nextLineWidth, &nextLineHeight);
                    } else {
                        TEXTAPI_MeasureText(inputContext->font, " ", 1, &nextLineWidth, &nextLineHeight);
                    }
                } else {
                    if (endIndex > 0) {
                        TEXTAPI_MeasureText(
                            inputContext->font,
                            inputContext->buffer.arr[i + 1].arr,
                            endIndex,
                            &nextLineWidth, &nextLineHeight);
                    } else {
                        nextLineWidth = 0;
                        nextLineHeight = 0;
                    }
                }

                highlightFlags = HIGHLIGHT_BOTTOM_LEFT_NO_BEZEL;
                if (prevOffsetX == 0) {
                    highlightFlags |= HIGHLIGHT_TOP_LEFT_NO_BEZEL;
                }

                if (lineWidth > prevOffsetX && lineWidth < prevOffsetX + prevLineWidth) {
                    highlightFlags |= HIGHLIGHT_TOP_RIGHT_BEZEL_OUT;
                } else if (lineWidth == prevOffsetX + prevLineWidth) {
                    highlightFlags |= HIGHLIGHT_TOP_RIGHT_NO_BEZEL;
                }

                if (nextLineWidth > offsetX + lineWidth) {
                    highlightFlags |= HIGHLIGHT_BOTTOM_RIGHT_BEZEL_OUT;
                } else if (nextLineWidth == offsetX + lineWidth) {
                    highlightFlags |= HIGHLIGHT_BOTTOM_RIGHT_NO_BEZEL;
                }
            }

            DrawTextHighlight(
                renderContext,
                (float[2]){
                    inputContext->layout.x - inputContext->scrollHorizontalOffset + offsetX,
                    highlightOffsetY - inputContext->scrollVerticalOffset,
                },
                (float[2]){lineWidth, inputContext->line_spacing},
                (float*)(&inputContext->highlightColor),
                inputContext->highlightRadius,
                highlightFlags);

        continue_loop_without_drawing:

            prevLineWidth = lineWidth;
            prevLineHeight = lineHeight;

            lineWidth = nextLineWidth;
            lineHeight = nextLineHeight;

            prevOffsetX = offsetX;

            highlightOffsetY += inputContext->line_spacing;
        }
    }

    // Render the cursor here
    inputContext->cursorBlinkTimer += renderContext->appContext->frameDeltaTime;
    if (inputContext->cursorBlinkTimer < inputContext->cursorBlinkDelay && inputContext->inputContextHasFocus) {
        float cursor_width = 5.0f;

        SDL_BindGPUGraphicsPipeline(
            renderContext->renderPass,
            renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_TEXT_CURSOR]);

        TextCursorVertexUniform cursorVertexUniform = (TextCursorVertexUniform){
            .position = (float2){
                inputContext->cursorX + inputContext->layout.x - inputContext->scrollHorizontalOffset,
                inputContext->cursorY + inputContext->layout.y - inputContext->scrollVerticalOffset,
            },
            .size = (float2){cursor_width, (float)inputContext->cursorHeight},
            .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
            .pad = {0},
        };

        SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &cursorVertexUniform, sizeof(cursorVertexUniform));

        TextCursorFragmentUniform cursorFragmentUniform = (TextCursorFragmentUniform){
            .color = (float4){
                inputContext->cursorColor.r,
                inputContext->cursorColor.g,
                inputContext->cursorColor.b,
                inputContext->cursorColor.a,
            },
        };

        SDL_PushGPUFragmentUniformData(renderContext->cmdbuf, 0, &cursorFragmentUniform, sizeof(cursorFragmentUniform));

        SDL_DrawGPUPrimitives(renderContext->renderPass, 6, 1, 0, 0);

        if (scissorStateWasUpdated == true) {
            // Make sure the scissor goes back to the size of the render target
            SDL_SetGPUScissor(
                renderContext->renderPass,
                &(SDL_Rect){
                    .x = 0,
                    .y = 0,
                    .w = renderContext->renderWidth,
                    .h = renderContext->renderHeight,
                });
        }
    } else if (inputContext->cursorBlinkTimer >= 2.0f * inputContext->cursorBlinkDelay) {
        inputContext->cursorBlinkTimer = 0.0f;
    }
}

void DrawTextureQuad(RenderContext* renderContext, float position[2], float size[2], GPUTexture* texture, SDL_GPUSampler* sampler) {
    SDL_BindGPUGraphicsPipeline(
        renderContext->renderPass,
        renderContext->appContext->builtinPipelines[BUILTIN_PIPELINE_TEXTURE_QUAD]);

    TextureQuadVertexUniform vertexUniform = {
        .position = (float2){position[0], position[1]},
        .size = (float2){size[0], size[1]},
        .windowDims = (float2){renderContext->renderWidth, renderContext->renderHeight},
    };

    SDL_PushGPUVertexUniformData(renderContext->cmdbuf, 0, &vertexUniform, sizeof(vertexUniform));

    SDL_BindGPUFragmentSamplers(
        renderContext->renderPass,
        0,
        (SDL_GPUTextureSamplerBinding[]){{
            .texture = texture->texture,
            .sampler = sampler,
        }},
        1);

    SDL_DrawGPUPrimitives(renderContext->renderPass, 6, 1, 0, 0);
}