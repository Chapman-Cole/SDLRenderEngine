#define SDL_MAIN_USE_CALLBACKS
#include "SDL3/SDL.h"
#include "SDL3/SDL_main.h"
#include "SDLRenderEngine.h"
#include "TextAPI.h"
#include "plutovg.h"

AppContext appContext;

TEXTAPI_Font* font;

GPUText textObj1;
GPUText fpsDisplay;

GPUTexture* texture;
SDL_GPUSampler* sampler;

typedef struct bgra_color {
    uint8_t b;
    uint8_t g;
    uint8_t r;
    uint8_t a;
} bgra_color;

typedef enum {
    SWEEP_GRADIENT_EXTEND_PAD,
    SWEEP_GRADIENT_EXTEND_REFLECT,
    SWEEP_GRADIENT_EXTEND_REPEAT,
} sweep_gradient_extend;

typedef struct sweep_gradient_color_stop_t {
    bgra_color color;
    float offset; // should range between 0 and 1
} sweep_gradient_color_stop_t;

static inline float lerp(float start, float end, float t) {
    return start * (1 - t) + end * t;
}

// t between 0 and 1
static inline bgra_color bgra_color_interpolate(bgra_color start, bgra_color end, float t) {
    return (bgra_color){
        .b = lerp(start.b, end.b, t),
        .g = lerp(start.g, end.g, t),
        .r = lerp(start.r, end.r, t),
        .a = lerp(start.a, end.a, t),
    };
}

// angles are in degrees
static inline void sweep_gradient(plutovg_surface_t* surface, float cx, float cy, float angle_start, float angle_end, sweep_gradient_color_stop_t* stops, int num_stops, sweep_gradient_extend extend_mode) {
    if (stops == NULL) {
        return;
    }

    uint8_t* data = plutovg_surface_get_data(surface);
    uint32_t width = plutovg_surface_get_width(surface);
    uint32_t height = plutovg_surface_get_height(surface);
    uint32_t pitch = plutovg_surface_get_stride(surface);

    if (num_stops == 1) {
        // Treat a single color stop as a solid fill
        for (uint32_t i = 0; i < height; i++) {
            for (uint32_t j = 0; j < width; j++) {
                *((bgra_color*)(data + (i * pitch) + (sizeof(bgra_color) * j))) = stops[0].color;
            }
        }
    }

    for (uint32_t i = 0; i < height; i++) {
        for (uint32_t j = 0; j < width; j++) {
            float x = (float)(j)-cx;
            float y = (float)(height - i) - cy;

            float theta_rad = SDL_atan2f(y, x);
            if (theta_rad < 0) {
                theta_rad = (2.0 * SDL_PI_F) + theta_rad;
            }
            float theta_deg = theta_rad * 180.0 / SDL_PI_F;

            float t = (theta_deg - angle_start) / (angle_end - angle_start);

            if (t < 0.0 || t > 1.0) {
                switch (extend_mode) {
                case SWEEP_GRADIENT_EXTEND_PAD: {
                    t = SDL_clamp(t, 0.0, 1.0);
                } break;

                case SWEEP_GRADIENT_EXTEND_REPEAT: {
                    t = t - SDL_floorf(t);
                } break;

                case SWEEP_GRADIENT_EXTEND_REFLECT: {
                    t = 2.0 * SDL_fabsf(((t - 1.0) / 2.0) - SDL_floorf((t - 1.0) / 2.0) - 0.5);
                } break;
                }
            }

            float startTVal = stops[num_stops - 2].offset;
            float endTVal = stops[num_stops - 1].offset;

            bgra_color startColor = stops[num_stops - 2].color;
            bgra_color endColor = stops[num_stops - 1].color;

            for (int i = 1; i < num_stops; i++) {
                if (stops[i].offset > t) {
                    endTVal = stops[i].offset;
                    endColor = stops[i].color;

                    startTVal = stops[i - 1].offset;
                    startColor = stops[i - 1].color;
                    break;
                }
            }

            float intermediateTVal = (t - startTVal) / (endTVal - startTVal);

            bgra_color curr_color = bgra_color_interpolate(startColor, endColor, intermediateTVal);

            *((bgra_color*)(data + (i * pitch) + (sizeof(bgra_color) * j))) = curr_color;
        }
    }
}

static inline float angle_between_vectors(float x1, float y1, float x2, float y2) {
    float dot_product = x1 * x2 + y1 * y2;
    float v1_mag = SDL_sqrtf(x1 * x1 + y1 * y1);
    float v2_mag = SDL_sqrtf(x2 * x2 + y2 * y2);
    return SDL_acosf(dot_product / (v1_mag * v2_mag));
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char** argv) {
    AppContextInit(
        &appContext,
        "customtext",
        APP_CONTEXT_DEVICE_DRIVER_AGNOSTIC,
        SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE,
        false,
        1'000'000);
    AppContextSetSwapchainParameters(&appContext, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);
    AppContextSetLatencyEasing(&appContext, 3);

    font = TEXTAPI_LoadFont(appContext.textContext, "/home/cole/Fonts/Google_Sans_Code/static/GoogleSansCode-Regular.ttf", 0, 24.0f, 96 * appContext.displayScale, 96 * appContext.displayScale);

    GPUTextCreate(&textObj1, &appContext, font, "This is a test to see how well this works", 0, &(TEXTAPI_Color){1.0f, 1.0f, 1.0f, 1.0f});
    TEXTAPI_MeasureText(textObj1.font, textObj1.string, textObj1.string_len, &textObj1.width, &textObj1.height);

    GPUTextCreate(&fpsDisplay, &appContext, font, "FPS", 0, &(TEXTAPI_Color){1.0f, 1.0f, 1.0f, 1.0f});

    texture = GPUTexture_create(
        appContext.device,
        &(SDL_GPUTextureCreateInfo){
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .width = 400,
            .height = 400,
            .layer_count_or_depth = 1,
            .num_levels = 1,
            .type = SDL_GPU_TEXTURETYPE_2D,
            .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .props = 0,
        });

    sampler = SDL_CreateGPUSampler(
        appContext.device,
        &(SDL_GPUSamplerCreateInfo){
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .min_filter = SDL_GPU_FILTER_LINEAR,
            .mag_filter = SDL_GPU_FILTER_LINEAR,
            .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        });

    plutovg_surface_t* surface = plutovg_surface_create(400, 400);
    plutovg_canvas_t* canvas = plutovg_canvas_create(surface);

    plutovg_gradient_stop_t stops[] = {
        {.color = {.r = 1, .g = 0, .b = 0, .a = 1}, .offset = 0},
        {.color = {.r = 1, .g = 1, .b = 0, .a = 1}, .offset = 0.5},
        {.color = {.r = 0, .g = 0, .b = 1, .a = 1}, .offset = 1},
    };
    int num_stops = sizeof(stops) / sizeof(stops[0]);
    plutovg_spread_method_t spread_method = PLUTOVG_SPREAD_METHOD_PAD;

    float x1 = 4;
    float y1 = 117;

    float x2 = 4;
    float y2 = 16.85;

    float x3 = 24.03;
    float y3 = 117;

    if ((x1 == x2 && y1 == y2) || (x1 == x3 && y1 == y3)) {
    } else if (x2 == x3 && y2 == y3) {
        plutovg_canvas_set_linear_gradient(canvas, x1, y1, x2, y2, spread_method, stops, num_stops, NULL);
    } else {
        plutovg_matrix_t rotation;

        float v1x = x2 - x1;
        float v1y = y2 - y1;

        float v2x = x3 - x1;
        float v2y = y3 - y1;

        float dot_product = v1x * v2x + v1y * v2y;
        float v1_mag = SDL_sqrt(v1x * v1x + v1y * v1y);
        float v2_mag = SDL_sqrt(v2x * v2x + v2y * v2y);

        // The incorporation of PI/2 gets the proper order of colors after the rotation, but for the horizontal
        // distance the actual value of the angle between the vectors is needed
        float angle;
        float horizontal_distance;

        float in_between_angle = SDL_acosf(dot_product / (v1_mag * v2_mag));

        if (
            in_between_angle - SDL_PI_F > 0.001f ||
            in_between_angle < 0.001f) {
            // This would mean the lines p0p1 and p0p2 are roughly parallel, which the spec
            // defines as ill-formed and should not be rendered
        } else {
            if (y3 > y1) {
                angle = -SDL_PI_F / 2.0f + in_between_angle;
                horizontal_distance = SDL_abs(v1_mag * SDL_sinf(SDL_PI_F / 2.0f + angle));
            } else {
                angle = SDL_PI_F / 2.0f - in_between_angle;
                horizontal_distance = SDL_abs(v1_mag * SDL_sinf(SDL_PI_F / 2.0f - angle));
            }

            float mid_x = (x1 + x2) / 2.0f;
            float mid_y = (y1 + y2) / 2.0f;

            // The angle that describes how much the line p1p2 is elevated above the horizontal
            float starting_angle = angle_between_vectors(1, 0, x2 - x1, y2 - y1);

            plutovg_matrix_t matrix;
            plutovg_matrix_init_identity(&matrix);

            // Don't forget to read matrix transforms from bottom up since the
            // new transforms are applied to the right of the given matrix
            plutovg_matrix_translate(&matrix, mid_x, mid_y);
            plutovg_matrix_rotate(&matrix, angle + starting_angle);

            plutovg_canvas_set_linear_gradient(
                canvas,
                -horizontal_distance / 2.0f, 0,
                horizontal_distance / 2.0f, 0,
                spread_method, stops, num_stops,
                &matrix);
        }
    }

    plutovg_canvas_paint(canvas);

    plutovg_canvas_set_rgba(canvas, 0, 0, 0, 1);
    plutovg_canvas_circle(canvas, x1, y1, 8);
    plutovg_canvas_circle(canvas, x2, y2, 8);
    plutovg_canvas_fill(canvas);
    plutovg_canvas_set_rgba(canvas, 1, 1, 1, 1);
    plutovg_canvas_circle(canvas, x3, y3, 8);
    plutovg_canvas_fill(canvas);

    TransferContextData new_data = GPUTransferContextAcquireStagingBuffer(&appContext.transferContext, 400 * 400 * 4);

    uint8_t* surface_data = plutovg_surface_get_data(surface);
    uint32_t surface_stride = plutovg_surface_get_stride(surface);
    for (uint32_t i = 0; i < 400; i++) {
        for (uint32_t j = 0; j < 400; j++) {
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 0] = surface_data[(i * surface_stride) + (j * 4) + 2];
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 1] = surface_data[(i * surface_stride) + (j * 4) + 1];
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 2] = surface_data[(i * surface_stride) + (j * 4) + 0];
            ((uint8_t*)new_data.buffer)[(i * 400 * 4) + (j * 4) + 3] = surface_data[(i * surface_stride) + (j * 4) + 3];
        }
    }

    GPUTransferContextUploadTexture(
        &appContext.transferContext,
        texture,
        new_data,
        &(TransferContextTextureUploadInfo){
            .w = 400,
            .h = 400,
            .d = 0,
            .layer = 0,
            .mip_level = 0,
            .src_pixels_per_row = 400,
            .src_rows_per_layer = 400,
            .x = 0,
            .y = 0,
            .z = 0,
        },
        true);

    plutovg_surface_destroy(surface);

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate) {
    AppContextUpdate(&appContext);

    static float fpsRunningTotal = 0.0f;
    static Uint32 frameCount = 0;
    static double frameCountTimeBegin = 0.0;

    RenderContext renderContext;
    if (!RenderContextBegin(&renderContext, &appContext, NULL))
        return SDL_APP_CONTINUE;

    fpsRunningTotal += 1.0f / appContext.frameDeltaTime;
    frameCount++;

    if (appContext.time - frameCountTimeBegin > 0.25f) {
        frameCountTimeBegin = appContext.time;

        Uint32 frameAverage = SDL_lroundf(fpsRunningTotal / (float)(frameCount));
        char tempBuff[256];
        int buffLen = SDL_snprintf(tempBuff, 256, "FPS: %d", frameAverage);

        GPUTextUpdate(&fpsDisplay, tempBuff, buffLen);
    }

    DrawText(&renderContext, &textObj1, (float[2]){250, 250});
    DrawText(
        &renderContext,
        &fpsDisplay,
        (float[2]){
            100,
            100,
        });
    DrawRectangle(&renderContext, (float[2]){250, 250}, (float[2]){textObj1.width, textObj1.height}, (float[4]){0.0f, 1.0f, 0.0f, 0.7f});

    DrawTextureQuad(&renderContext, (float[2]){400, 400}, (float[2]){400, 400}, texture, sampler);

    RenderContextEnd(&renderContext);
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
    switch (event->type) {
    case SDL_EVENT_QUIT: {
        return SDL_APP_SUCCESS;
    } break;

    case SDL_EVENT_TEXT_INPUT: {

    } break;
    }

    AppContextProcessEvent(&appContext, event);
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
    GPUTextDestroy(&textObj1);
    GPUTextDestroy(&fpsDisplay);

    GPUTexture_unref(texture);
    SDL_ReleaseGPUSampler(appContext.device, sampler);

    TEXTAPI_CloseFont(font);

    AppContextTerminate(&appContext);
}