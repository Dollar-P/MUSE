#include "muse_fsm.h"

static MuseState state = MUSE_IDLE;
static MuseError last_error = MUSE_ERR_NONE;
static uint32_t entered_at = 0;

static void Enter(MuseState next)
{
    state = next;
    entered_at = HAL_GetTick();
}

static void Fail(MuseError error)
{
    Music_Stop();
    Music_SetSpeed(1.0f);
    last_error = error;
    Enter(MUSE_ERROR);
}

void Muse_Init(void)
{
    Music_Stop();
    Music_SetSpeed(1.0f);
    last_error = MUSE_ERR_NONE;
    Enter(MUSE_IDLE);
}

MuseState Muse_GetState(void) { return state; }
MuseError Muse_GetLastError(void) { return last_error; }
uint32_t Muse_StateElapsed(void) { return HAL_GetTick() - entered_at; }

bool Muse_RequestCapture(void)
{
    if (state != MUSE_IDLE) return false;
    last_error = MUSE_ERR_NONE;
    Enter(MUSE_CAPTURING);
    return true;
}

bool Muse_ImageUploaded(void)
{
    if (state != MUSE_CAPTURING) return false;
    if (Muse_StateElapsed() >= MUSE_CAPTURE_TIMEOUT_MS) {
        Fail(MUSE_ERR_CAPTURE_TIMEOUT);
        return false;
    }
    Enter(MUSE_GENERATING);
    return true;
}

bool Muse_MelodyReceived(const Note *notes, size_t count)
{
    if (state != MUSE_GENERATING) return false;
    if (Muse_StateElapsed() >= MUSE_GENERATION_TIMEOUT_MS) {
        Fail(MUSE_ERR_GENERATION_TIMEOUT);
        return false;
    }
    Music_SetSpeed(1.0f);
    if (!Music_Play(notes, count)) {
        Fail(MUSE_ERR_INVALID_MELODY);
        return false;
    }
    Enter(MUSE_PLAYING);
    return true;
}

void Muse_TransportFailed(void)
{
    if (state == MUSE_CAPTURING || state == MUSE_GENERATING)
        Fail(MUSE_ERR_TRANSPORT);
}

void Muse_Update(void)
{
    switch (state) {
    case MUSE_IDLE:
        break;
    case MUSE_CAPTURING:
        if (Muse_StateElapsed() >= MUSE_CAPTURE_TIMEOUT_MS)
            Fail(MUSE_ERR_CAPTURE_TIMEOUT);
        break;
    case MUSE_GENERATING:
        if (Muse_StateElapsed() >= MUSE_GENERATION_TIMEOUT_MS)
            Fail(MUSE_ERR_GENERATION_TIMEOUT);
        break;
    case MUSE_PLAYING:
        Music_Update();
        if (!Music_IsPlaying()) {
            Music_SetSpeed(1.0f);
            Enter(MUSE_IDLE);
        }
        break;
    case MUSE_ERROR:
        if (Muse_StateElapsed() >= MUSE_ERROR_RECOVERY_MS)
            Enter(MUSE_IDLE);
        break;
    default:
        Fail(MUSE_ERR_TRANSPORT);
        break;
    }
}
