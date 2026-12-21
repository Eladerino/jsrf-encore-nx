/* Run with: python tests/w32_sync/run.py
 *
 * src/platform/win32_compat.c, the Win32 layer the Switch and Android builds
 * run on, as it is: its handle registry and its multi-object wait.
 *
 * - A handle that has been closed is not one of ours any more: SetEvent and
 *   WaitForSingleObject on it must fail, not reach into freed memory (the
 *   registry exists so that a stale handle "returns an error the way Win32
 *   would").
 * - WaitForMultipleObjects with waitAll takes nothing until it can take
 *   everything: an auto-reset event that is set while its partner is not
 *   keeps its signal, and the wait then completes once the partner is set.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "win32_compat.h"

static int s_fail;

static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) s_fail = 1;
}

static void *set_later(void *arg)
{
    usleep(50 * 1000);
    SetEvent((HANDLE)arg);
    return NULL;
}

int main(void)
{
    /* A closed handle. */
    {
        HANDLE e = CreateEventW(NULL, FALSE, FALSE, NULL);
        check(e != NULL, "an event is made");
        check(SetEvent(e) == TRUE, "a live event can be set");
        CloseHandle(e);
        check(SetEvent(e) == FALSE, "a closed event cannot be set");
        check(WaitForSingleObject(e, 0) == WAIT_FAILED, "a wait on a closed event fails");
        CloseHandle(e);   /* a second close: nothing to release twice */
        check(1, "a second close of the same handle is harmless");
    }

    /* Many handles made and closed: each new one is still one of ours. */
    {
        int i, bad = 0;
        HANDLE keep[64];
        for (i = 0; i < 64; i++) keep[i] = CreateEventW(NULL, TRUE, FALSE, NULL);
        for (i = 0; i < 20000; i++) {
            HANDLE e = CreateSemaphoreW(NULL, 0, 1, NULL);
            if (ReleaseSemaphore(e, 1, NULL) != TRUE) bad++;
            CloseHandle(e);
            if (i % 300 == 0) {   /* a live one now and then, at a new address */
                CloseHandle(keep[i % 64]);
                keep[i % 64] = CreateEventW(NULL, TRUE, FALSE, NULL);
            }
        }
        for (i = 0; i < 64; i++) {
            if (SetEvent(keep[i]) != TRUE) bad++;
            CloseHandle(keep[i]);
        }
        check(bad == 0, "20000 handles made and closed, every live one still works");
    }

    /* waitAll: nothing taken until everything can be. */
    {
        HANDLE h[2];
        h[0] = CreateEventW(NULL, FALSE, TRUE, NULL);    /* auto-reset, set */
        h[1] = CreateEventW(NULL, FALSE, FALSE, NULL);   /* auto-reset, not set */
        check(WaitForMultipleObjects(2, h, TRUE, 30) == WAIT_TIMEOUT,
              "waitAll with one of two set times out");
        check(WaitForSingleObject(h[0], 0) == WAIT_OBJECT_0,
              "and the set event kept its signal");
        SetEvent(h[0]);
        {
            pthread_t t;
            pthread_create(&t, NULL, set_later, h[1]);
            check(WaitForMultipleObjects(2, h, TRUE, 2000) == WAIT_OBJECT_0,
                  "waitAll completes once the second is set");
            pthread_join(t, NULL);
        }
        check(WaitForSingleObject(h[0], 0) == WAIT_TIMEOUT
              && WaitForSingleObject(h[1], 0) == WAIT_TIMEOUT,
              "and took both signals");
        CloseHandle(h[0]);
        CloseHandle(h[1]);
    }

    /* waitAll over a semaphore and an event: the semaphore's count is only
     * taken with the event. */
    {
        HANDLE h[2];
        LONG prev = -1;
        h[0] = CreateSemaphoreW(NULL, 1, 4, NULL);
        h[1] = CreateEventW(NULL, TRUE, FALSE, NULL);
        check(WaitForMultipleObjects(2, h, TRUE, 20) == WAIT_TIMEOUT,
              "waitAll on a semaphore and an unset event times out");
        ReleaseSemaphore(h[0], 1, &prev);
        check(prev == 1, "and the semaphore's count is still 1");
        SetEvent(h[1]);
        check(WaitForMultipleObjects(2, h, TRUE, 20) == WAIT_OBJECT_0, "then completes");
        ReleaseSemaphore(h[0], 0, &prev);
        check(prev == 1, "taking one count of two");
        check(WaitForSingleObject(h[1], 0) == WAIT_OBJECT_0, "a manual-reset event stays set");
        CloseHandle(h[0]);
        CloseHandle(h[1]);
    }

    /* waitAll with a handle that is not one of ours is, as it always was,
     * never satisfied, and leaves the others alone. */
    {
        HANDLE h[2];
        h[0] = CreateEventW(NULL, FALSE, TRUE, NULL);
        h[1] = (HANDLE)(uintptr_t)0x12345670u;
        check(WaitForMultipleObjects(2, h, TRUE, 20) == WAIT_TIMEOUT,
              "waitAll with a bogus handle times out");
        check(WaitForSingleObject(h[0], 0) == WAIT_OBJECT_0, "and the real one kept its signal");
        CloseHandle(h[0]);
    }

    /* waitAny still answers with the first ready one. */
    {
        HANDLE h[3];
        h[0] = CreateEventW(NULL, FALSE, FALSE, NULL);
        h[1] = CreateEventW(NULL, FALSE, TRUE, NULL);
        h[2] = CreateEventW(NULL, FALSE, TRUE, NULL);
        check(WaitForMultipleObjects(3, h, FALSE, 0) == WAIT_OBJECT_0 + 1, "waitAny picks the first set");
        check(WaitForSingleObject(h[2], 0) == WAIT_OBJECT_0, "and leaves the others");
        CloseHandle(h[0]); CloseHandle(h[1]); CloseHandle(h[2]);
    }

    printf(s_fail ? "w32_sync: FAILED\n" : "w32_sync: all cases pass\n");
    return s_fail;
}
