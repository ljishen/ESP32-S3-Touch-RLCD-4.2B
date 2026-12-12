// The thread functions WAMR's runtime needs on the board, in place of its
// ESP-IDF layer's espidf_thread.c (tools/vendor_wamr.sh leaves that out).
// Installed apps run on the UI task, which is a FreeRTOS task and not a
// pthread, and IDF's pthread_self() asserts on any task it did not create;
// WAMR calls os_self_thread() on every call into an app. Its mutexes are
// pthread mutexes, which IDF builds on FreeRTOS and which work on any task.
#include "platform_api_vmcore.h"

korp_tid os_self_thread(void) {
    // Only compared with itself: WAMR records it in the exec env.
    return (korp_tid)(uintptr_t)xTaskGetCurrentTaskHandle();
}

int os_mutex_init(korp_mutex* mutex) {
    return pthread_mutex_init(mutex, NULL);
}

int os_mutex_destroy(korp_mutex* mutex) {
    return pthread_mutex_destroy(mutex);
}

int os_mutex_lock(korp_mutex* mutex) {
    return pthread_mutex_lock(mutex);
}

int os_mutex_unlock(korp_mutex* mutex) {
    return pthread_mutex_unlock(mutex);
}
