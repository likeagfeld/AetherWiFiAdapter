/* Keeps the last part of the log in RAM so it can be read over WiFi: there is no serial cable when the
 * adapter sits in the console. */
#include "aw_net.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "aw_words.h"

#define RING 8192

static aw_wring_t ring;
static SemaphoreHandle_t lock;
static vprintf_like_t serial_out;

static int log_hook(const char *fmt, va_list ap)
{
    char line[200];
    va_list copy;
    int n;

    va_copy(copy, ap);
    n = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > (int)sizeof(line) - 1) {
        n = sizeof(line) - 1;
    }
    if (n > 0 && lock && !xPortInIsrContext() && xSemaphoreTake(lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        aw_wring_put(&ring, line, (size_t)n);
        xSemaphoreGive(lock);
    }
    return serial_out ? serial_out(fmt, ap) : n;
}

void aw_log_start(void)
{
    aw_wring_init(&ring, heap_caps_malloc(RING, MALLOC_CAP_32BIT), RING);  /* prefers the word memory */
    lock = xSemaphoreCreateMutex();
    serial_out = esp_log_set_vprintf(log_hook);
}

size_t aw_log_copy(char *out, size_t cap, size_t skip)
{
    size_t n = 0;

    if (!lock || xSemaphoreTake(lock, pdMS_TO_TICKS(200)) != pdTRUE) {
        return 0;
    }
    n = aw_wring_copy(&ring, out, cap, skip);
    xSemaphoreGive(lock);
    return n;
}
