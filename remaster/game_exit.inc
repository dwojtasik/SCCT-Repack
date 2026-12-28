// ------------------------------------------------------------------------------------------------
// game_exit.inc - the game closing without its engine's one-second waits: its exit stops a worker
// thread of its own (0x10CCDCA0: it sets a flag the thread reads every millisecond, then checks for
// its answer after a sleep of a whole second, again and again): checked every 50 ms instead (the
// thread answers within a few milliseconds; the rest of the second was slept for nothing).
// ------------------------------------------------------------------------------------------------

static const DWORD GX_SITE_STOP_SLEEP = 0x10CCDCB3;   // push 1.0f / call appSleep (seconds: the wait for the thread)
static const BYTE  GX_SITE_STOP_SLEEP_BYTES[5] = {0x68, 0x00, 0x00, 0x80, 0x3F};

static void ApplyGameExitHooks() {
    if (!Check(GX_SITE_STOP_SLEEP, GX_SITE_STOP_SLEEP_BYTES, sizeof GX_SITE_STOP_SLEEP_BYTES)) {
        RLog("exit: the engine's thread stop not matching, its 1 s waits kept");
        return;
    }
    const float seconds = 0.05f;
    WriteMem(VA(GX_SITE_STOP_SLEEP) + 1, &seconds, 4);
}
