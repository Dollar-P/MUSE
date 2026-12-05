#include "music.h"

#define TIMER_CLOCK_HZ 1000000UL
#define MIN_FREQUENCY  20U
#define MAX_FREQUENCY  10000U

static TIM_HandleTypeDef *music_timer = NULL;

static const Note *current_melody = NULL;
static size_t note_count = 0;
static size_t note_index = 0;

static uint32_t last_update_time = 0;
static float note_progress_ms = 0.0f;
static float playback_speed = 1.0f;
static bool is_playing = false;


/* Generate PWM tone */

static void Music_SetTone(uint16_t frequency)
{
    if (frequency == 0)
    {
        __HAL_TIM_SET_COMPARE(
            music_timer,
            TIM_CHANNEL_1,
            0
        );
    }
    else
    {
        uint32_t period =
            (TIMER_CLOCK_HZ + frequency / 2U)
            / frequency;

        __HAL_TIM_SET_AUTORELOAD(
            music_timer,
            period - 1U
        );

        __HAL_TIM_SET_COMPARE(
            music_timer,
            TIM_CHANNEL_1,
            period / 2U
        );
    }

    // Apply timer registers immediately
    music_timer->Instance->EGR = TIM_EGR_UG;
}


/* Initialize music engine */

HAL_StatusTypeDef Music_Init(TIM_HandleTypeDef *htim)
{
    if (htim == NULL)
    {
        return HAL_ERROR;
    }

    music_timer = htim;

    Music_SetTone(0);

    return HAL_TIM_PWM_Start(
        music_timer,
        TIM_CHANNEL_1
    );
}


/* Start playing a melody */

bool Music_Play(const Note *notes, size_t count)
{
    if (music_timer == NULL ||
        notes == NULL ||
        count == 0)
    {
        return false;
    }

    // Validate all notes
    for (size_t i = 0; i < count; i++)
    {
        uint16_t f = notes[i].frequency;

        if (f != 0 &&
            (f < MIN_FREQUENCY || f > MAX_FREQUENCY))
        {
            return false;
        }

        if (notes[i].duration == 0)
        {
            return false;
        }
    }

    current_melody = notes;
    note_count = count;
    note_index = 0;

    is_playing = true;
    last_update_time = HAL_GetTick();
    note_progress_ms = 0.0f;

    Music_SetTone(current_melody[0].frequency);

    return true;
}


/* Non-blocking music update */

void Music_Update(void)
{
    if (!is_playing)
    {
        return;
    }

    uint32_t now = HAL_GetTick();

    uint32_t delta_time = now - last_update_time;
    last_update_time = now;

    // Advance musical time
    note_progress_ms +=
        (float)delta_time * playback_speed;

    size_t previous_index = note_index;

    // Advance to the next note
    while (note_progress_ms >=
           current_melody[note_index].duration)
    {
        note_progress_ms -=
            current_melody[note_index].duration;

        note_index++;

        if (note_index >= note_count)
        {
            Music_Stop();
            return;
        }
    }

    // Update PWM only when the note changes
    if (note_index != previous_index)
    {
        Music_SetTone(
            current_melody[note_index].frequency
        );
    }
}


/* Stop playback */

void Music_Stop(void)
{
    is_playing = false;

    if (music_timer != NULL)
    {
        Music_SetTone(0);
    }

    current_melody = NULL;
    note_count = 0;
    note_index = 0;
}


/* Playback status */

bool Music_IsPlaying(void)
{
    return is_playing;
}

void Music_SetSpeed(float speed)
{
    if (speed >= 0.5f && speed <= 2.0f)
    {
        playback_speed = speed;
    }
}
