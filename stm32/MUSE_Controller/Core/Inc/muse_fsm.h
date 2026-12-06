#ifndef MUSE_FSM_H
#define MUSE_FSM_H

#include "music.h"

typedef enum {
    MUSE_IDLE = 0,
    MUSE_CAPTURING,
    MUSE_GENERATING,
    MUSE_PLAYING,
    MUSE_ERROR
} MuseState;

typedef enum {
    MUSE_ERR_NONE = 0,
    MUSE_ERR_CAPTURE_TIMEOUT,
    MUSE_ERR_GENERATION_TIMEOUT,
    MUSE_ERR_INVALID_MELODY,
    MUSE_ERR_TRANSPORT
} MuseError;

#define MUSE_CAPTURE_TIMEOUT_MS 60000U
#define MUSE_GENERATION_TIMEOUT_MS 185000U /* review + Gemini + delivery */
#define MUSE_ERROR_RECOVERY_MS 2000U

void Muse_Init(void);
void Muse_Update(void);
MuseState Muse_GetState(void);
MuseError Muse_GetLastError(void);
uint32_t Muse_StateElapsed(void);

/* Main-loop events only. Return false when the event is not accepted. */
bool Muse_RequestCapture(void);
bool Muse_ImageUploaded(void);
/* Notes must remain valid and unchanged until playback ends. */
bool Muse_MelodyReceived(const Note *notes, size_t count);
void Muse_TransportFailed(void);

#endif
