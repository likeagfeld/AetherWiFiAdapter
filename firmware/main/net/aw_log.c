/* Keeps the last part of the log in RAM so it can be read over WiFi: there is no serial cable when the
 * adapter sits in the console. */
#include "aw_net.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define RING 32768

static char ring[RING];
static size_t head, used;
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
        for (int i = 0; i < n; i++) {
            ring[head] = line[i];
            head = (head + 1) % RING;
        }
        used = used + (size_t)n > RING ? RING : used + (size_t)n;
        xSemaphoreGive(lock);
    }
    return serial_out ? serial_out(fmt, ap) : n;
}

void aw_log_start(void)
{
    lock = xSemaphoreCreateMutex();
    serial_out = esp_log_set_vprintf(log_hook);
}

size_t aw_log_copy(char *out, size_t cap, size_t skip)
{
    size_t n = 0;

    if (!lock || xSemaphoreTake(lock, pdMS_TO_TICKS(200)) != pdTRUE) {
        return 0;
    }
    if (skip < used) {
        size_t start = (head + RING - used + skip) % RING;
        n = used - skip < cap ? used - skip : cap;
        for (size_t i = 0; i < n; i++) {
            out[i] = ring[(start + i) % RING];
        }
    }
    xSemaphoreGive(lock);
    return n;
}
