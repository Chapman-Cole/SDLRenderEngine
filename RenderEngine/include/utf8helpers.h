#ifndef UTF8HELPERS_H
#define UTF8HELPERS_H

#include "SDL3/SDL.h"
#include "utf8proc.h"

// *important*: assumes not currently in grapheme break
// must pass in valid pointer to pslen, unlike the SDL_StepUTF8 and SDL_StepBackUTF8 functions
// which allow null pointers
// returns the advance width while also advancing ptrstr itself
static inline Uint32 advance_by_grapheme(const char** ptrstr, size_t* pslen) {
    utf8proc_int32_t state = 0;
    size_t psLenCopy = *pslen;
    size_t psLenSecondCopy = psLenCopy;
    const char* ptrstrcopy = *ptrstr;

    Uint32 currCode = SDL_StepUTF8(&ptrstrcopy, &psLenCopy);
    Uint32 advanceWidth = (psLenSecondCopy - psLenCopy);

    psLenSecondCopy = psLenCopy;
    Uint32 nextCode = SDL_StepUTF8(&ptrstrcopy, &psLenCopy);
    Uint32 advanceWidth2 = (psLenSecondCopy - psLenCopy);

    utf8proc_bool graphemeBreak = utf8proc_grapheme_break_stateful(currCode, nextCode, &state);
    if (graphemeBreak == true) {
        *ptrstr += advanceWidth;
        *pslen -= advanceWidth;
        return advanceWidth;
    } else {
        while (graphemeBreak == false) {
            currCode = nextCode;
            advanceWidth += advanceWidth2;

            if (psLenCopy == 0) {
                break;
            }

            psLenSecondCopy = psLenCopy;
            nextCode = SDL_StepUTF8(&ptrstrcopy, &psLenCopy);
            advanceWidth2 = (psLenSecondCopy - psLenCopy);

            graphemeBreak = utf8proc_grapheme_break_stateful(currCode, nextCode, &state);
        }

        *ptrstr += advanceWidth;
        *pslen -= advanceWidth;
        return advanceWidth;
    }
}

// returns the advance width (as a positive number) while also advancing ptrstr itself
static inline Uint32 step_back_by_grapheme(const char* start, const char** ptrstr) {
    utf8proc_int32_t state = 0;
    const char* startCopy = start;
    const char* ptrstrCopy = *ptrstr;

    Uint32 byteOffsetTracker = 0;

    Uint32 originalLen = (Uint32)(ptrstrCopy - startCopy);

    size_t psLen = (size_t)(ptrstrCopy - startCopy);
    size_t psLenCopy = psLen;
    Uint32 currCode = SDL_StepUTF8(&startCopy, &psLen);
    byteOffsetTracker += psLenCopy - psLen;

    Uint32 prevGraphemeBreakIndex = 0;

    // utf8proc doesn't provide a way of moving backwards to find grapheme breaks
    // so it is necessary to start from the beginning of the string
    while (psLen > 0) {
        psLenCopy = psLen;
        Uint32 nextCode = SDL_StepUTF8(&startCopy, &psLen);

        utf8proc_bool graphemeBreak = utf8proc_grapheme_break_stateful(currCode, nextCode, &state);

        if (graphemeBreak == true) {
            prevGraphemeBreakIndex = byteOffsetTracker;
        }

        byteOffsetTracker += psLenCopy - psLen;
        currCode = nextCode;
    }

    *ptrstr = start + prevGraphemeBreakIndex;
    return originalLen - prevGraphemeBreakIndex;
}

#endif