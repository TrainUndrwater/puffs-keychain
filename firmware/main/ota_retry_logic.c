#include "ota_retry_logic.h"

bool ota_mem_retry_ok(bool screen_awake, int64_t idle_ms, bool usb, bool app_open, bool talk_busy, bool live_busy,
                      bool cam_busy, bool note_recording, bool tried)
{
    if (tried || !app_open) return false;          // once per build; nothing open, nothing to give back
    if (screen_awake || idle_ms < OTA_REST_IDLE_MS) return false;   // in use, or just touched
    if (!usb) return false;                        // resting on the charger only
    return !talk_busy && !live_busy && !cam_busy && !note_recording;
}

bool ota_borrow_frames_ok(bool screen_awake, int64_t idle_ms, int fixed_free)
{
    if (screen_awake || idle_ms < OTA_REST_IDLE_MS) return false;   // the face may be on screen: never
    return fixed_free < 2;   // both free already (an app holds the face's): nothing to borrow
}
