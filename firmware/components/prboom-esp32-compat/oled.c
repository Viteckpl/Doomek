// The display: 1.3" SH1106 OLED, 128x64, SPI.
// Box average, automatic exposure, sharpening, then Atkinson or Bayer dithering, all in integers (4096 = white).
// Core 0 shrinks the frame (so one 320x170 buffer is enough), core 1 does the rest. UART commands: a = Atkinson, b = Bayer,
// c = near-black cut on/off, d = mute, f = recording, z = dump the screen.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "oled.h"

#define PIN_SCK 4
#define PIN_SDA 5
#define PIN_DC 6
#define PIN_RES 7
#define COLUMN0 2          // the SH1106 has 132 columns, 128 are visible
#define DOOM_W 320
#define DOOM_H 170
#define VIEW_Y 1           // 168 of the 170 rows are used
#define VIEW_H 168
#define W 128
#define H 64
#define WHITE_LEVEL 4096
#define NEAR_BLACK 420     // about 10%: anything darker goes to zero, it would only make stray dots

extern int gametic;
uint8_t oled_brightness[256];

static spi_device_handle_t spi;
static SemaphoreHandle_t frame_ready, picture_free;
static int bayer_mode, dump, cut_dark = 1;
static volatile int shrink_us;
static int16_t picture[H][W], sharp[H + 2][W + 4];    // sharp: spare room for Atkinson errors past the edge
static uint16_t gamma_lut[1025];
static uint8_t pages[8][W];
static DMA_ATTR uint8_t dma_buf[W];

static void oled_send(const uint8_t *is_data, int count, int dc)
{
    spi_transaction_t t = {.length = count * 8, .tx_buffer = is_data};
    gpio_set_level(PIN_DC, dc);
    ESP_ERROR_CHECK(spi_device_polling_transmit(spi, &t));
}

static void oled_cmds(const uint8_t *r, int count)
{
    memcpy(dma_buf, r, count);
    oled_send(dma_buf, count, 0);
}

// 320 -> 128 takes 2 and 3 pixels in turn, 168 -> 64 takes 2 or 3 rows (a box average).
static void IRAM_ATTR shrink(const byte *src)
{
    static uint16_t checksum[W];
    const uint8_t *J = oled_brightness;
    for (int j = 0; j < H; j++) {
        int y0 = j * VIEW_H / H, y1 = (j + 1) * VIEW_H / H;
        for (int y = y0; y < y1; y++) {
            const byte *p = src + (y + VIEW_Y) * DOOM_W;
            uint16_t *s = checksum, *goal = checksum + W;
            if (y == y0) {
                for (; s < goal; s += 2, p += 5) {
                    s[0] = J[p[0]] + J[p[1]];
                    s[1] = J[p[2]] + J[p[3]] + J[p[4]];
                }
            } else {
                for (; s < goal; s += 2, p += 5) {
                    s[0] += J[p[0]] + J[p[1]];
                    s[1] += J[p[2]] + J[p[3]] + J[p[4]];
                }
            }
        }
        // division by the number of pixels in a box (4, 6 or 9) as multiplication; result 0..1020
        int m2 = 4 * 65536 / (2 * (y1 - y0)) + 1, m3 = 4 * 65536 / (3 * (y1 - y0)) + 1;
        for (int i = 0; i < W; i += 2) {
            picture[j][i] = checksum[i] * m2 >> 16;
            picture[j][i + 1] = checksum[i + 1] * m3 >> 16;
        }
    }
}

// Black and white levels of the frame (15th and 96th percentile), followed smoothly.
static void IRAM_ATTR exposure(void)
{
    static float black_now = 0.07f, white_now = 0.5f;
    static uint16_t hist[256];
    memset(hist, 0, sizeof hist);
    for (int j = 0; j < H; j++)
        for (int i = 0; i < W; i++) hist[picture[j][i] >> 2]++;
    int count = 0, p15 = -1, p96 = 255;
    for (int v = 0; v < 256; v++) {
        count += hist[v];
        if (p15 < 0 && count > W * H * 15 / 100) p15 = v;
        if (count > W * H * 96 / 100) {
            p96 = v;
            break;
        }
    }
    float c = p15 / 255.0f, b = p96 / 255.0f;
    c = c < 0.03f ? 0.03f : c > 0.25f ? 0.25f : c;
    b = b < 0.3f ? 0.3f : b > 0.85f ? 0.85f : b;
    if (b < c + 0.2f) b = c + 0.2f;
    black_now += 0.15f * (c - black_now);
    white_now += 0.15f * (b - white_now);
    int c0 = black_now * 1020, scale_x = 1024 * 1024 / ((white_now - black_now) * 1020);
    for (int j = 0; j < H; j++)
        for (int i = 0; i < W; i++) {
            int x = (picture[j][i] - c0) * scale_x >> 10;
            picture[j][i] = gamma_lut[x < 0 ? 0 : x > 1024 ? 1024 : x];
        }
}

static void IRAM_ATTR sharpen(void)
{
    int threshold = cut_dark ? NEAR_BLACK : 0;
    for (int j = 0; j < H; j++) {
        const int16_t *a = picture[j ? j - 1 : 0], *o = picture[j], *n = picture[j < H - 1 ? j + 1 : H - 1];
        for (int i = 0; i < W; i++) {
            int s = a[i] + n[i] + o[i] + o[i ? i - 1 : 0] + o[i < W - 1 ? i + 1 : W - 1];
            int x = o[i] + (15 * o[i] - 3 * s) / 10;        // o + 1.5 * (o - s / 5)
            sharp[j][i + 1] = x < threshold ? 0 : x > WHITE_LEVEL ? WHITE_LEVEL : x;
        }
    }
}

static void IRAM_ATTR to_bits(void)
{
    static const int16_t B[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    memset(pages, 0, sizeof pages);
    if (bayer_mode) {
        for (int j = 0; j < H; j++)
            for (int i = 0; i < W; i++)
                if (sharp[j][i + 1] > B[j & 3][i & 3] * 256 + 128) pages[j >> 3][i] |= 1 << (j & 7);
        return;
    }
    memset(sharp[H], 0, 2 * sizeof sharp[0]);
    for (int j = 0; j < H; j++) {
        int16_t *o = sharp[j] + 1, *n = sharp[j + 1] + 1, *m = j < H - 1 ? sharp[j + 2] + 1 : NULL;
        o[W] = o[W + 1] = 0;
        for (int i = 0; i < W; i++) {
            int x = o[i], e;
            if (x >= WHITE_LEVEL / 2) {
                pages[j >> 3][i] |= 1 << (j & 7);
                e = (x - WHITE_LEVEL) / 8;
            } else {
                e = x / 8;
            }
            o[i + 1] += e;
            o[i + 2] += e;
            n[i - 1] += e;
            n[i] += e;
            n[i + 1] += e;
            if (m) m[i] += e;
        }
    }
}

static void to_display(void)
{
    for (int s = 0; s < 8; s++) {
        const uint8_t r[3] = {0xB0 | s, COLUMN0 & 15, 0x10 | COLUMN0 >> 4};
        oled_cmds(r, 3);
        memcpy(dma_buf, pages[s], W);
        oled_send(dma_buf, W, 1);
    }
}

// --- recording: every tic goes out over UART as "#F tic time_ms note_no notes picture checksum" (notes in hex, picture in base64) ---
#define FILM_BAUD 2000000
static int recording;
static unsigned record_note;
int buzzer_tape(unsigned *since, uint8_t *w, int max);

static void record_frame(void)
{
    static const char Z[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static int last_tic = -1;
    static char w[1600];
    uint8_t notes[64];
    if (gametic == last_tic) return;
    last_tic = gametic;
    unsigned since = record_note;
    int count = buzzer_tape(&record_note, notes, 32), n;
    if (record_note - count != since) since = record_note - count;
    n = sprintf(w, "#F %d %u %u ", last_tic, (unsigned)(esp_timer_get_time() / 1000), since);
    for (int i = 0; i < 2 * count; i++) n += sprintf(w + n, "%02x", notes[i]);
    w[n++] = ' ';
    const uint8_t *p = pages[0];
    for (int i = 0; i < 1023; i += 3) {
        int v = p[i] << 16 | p[i + 1] << 8 | p[i + 2];
        w[n++] = Z[v >> 18], w[n++] = Z[v >> 12 & 63], w[n++] = Z[v >> 6 & 63], w[n++] = Z[v & 63];
    }
    w[n++] = Z[p[1023] >> 2], w[n++] = Z[(p[1023] & 3) << 4], w[n++] = '=', w[n++] = '=';
    unsigned checksum = 0;
    for (int i = 0; i < n; i++) checksum = checksum * 31 + (uint8_t)w[i];
    n += sprintf(w + n, " %08x\n", checksum);
    fwrite(w, 1, n, stdout);
    fflush(stdout);
}

static void commands(void)
{
    int c = getchar();
    if (c == EOF) clearerr(stdin);
    if (c == 'a' || c == 'b') {
        bayer_mode = c == 'b';
        printf("DOOMEK picture: %s\n", bayer_mode ? "Bayer" : "Atkinson");
    }
    if (c == 'c') {
        cut_dark = !cut_dark;
        printf("DOOMEK cut dark: %d\n", cut_dark);
    }
    if (c == 'd') {
        extern int buzzer_muted;
        buzzer_muted = !buzzer_muted;
        printf("DOOMEK buzzer: %s\n", buzzer_muted ? "muted" : "on");
    }
    if (c == 'f') {
        recording = !recording;
        printf("DOOMEK recording: %d, port at %d\n", recording, recording ? FILM_BAUD : 115200);
        fflush(stdout);
        uart_wait_tx_idle_polling(UART_NUM_0);
        uart_set_baudrate(UART_NUM_0, recording ? FILM_BAUD : 115200);
    }
    if (c == 'z') dump = 1;
    if (dump) {
        dump = 0;
        printf("DOOMEK dump\n");
        for (int s = 0; s < 8; s++) {
            for (int i = 0; i < W; i++) printf("%02x", pages[s][i]);
            printf("\n");
        }
    }
}

static void display_task(void *arg)
{
    int frames = 0, tic0 = 0;
    int64_t t0 = esp_timer_get_time(), calc_us = 0, send_us = 0;
    for (;;) {
        if (xSemaphoreTake(frame_ready, pdMS_TO_TICKS(200)) == pdTRUE) {
            int64_t a = esp_timer_get_time();
            exposure();
            sharpen();
            to_bits();
            xSemaphoreGive(picture_free);      // `picture` may now be overwritten by the next frame
            int64_t b = esp_timer_get_time();
            to_display();
            calc_us += b - a;
            send_us += esp_timer_get_time() - b;
            if (recording) record_frame();
            frames++;
        }
        int64_t t = esp_timer_get_time() - t0;
        if (t >= 5000000) {
            printf("DOOMEK %d.%d fps, tics %d.%d/s, shrink %d us, picture %d us, SPI %d us, free: internal %u KB (largest %u), PSRAM %u KB\n",
                   (int)(frames * 1000000LL / t), (int)(frames * 10000000LL / t % 10),
                   (int)((gametic - tic0) * 1000000LL / t), (int)((gametic - tic0) * 10000000LL / t % 10),
                   shrink_us, frames ? (int)(calc_us / frames) : 0, frames ? (int)(send_us / frames) : 0,
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >> 10),
                   (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >> 10),
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >> 10));
            extern int doomek_us_sum, doomek_us_max, doomek_us_count;
            printf("DOOMEK bot: average %d us, longest %d us per tic\n", doomek_us_count ? doomek_us_sum / doomek_us_count : 0, doomek_us_max);
            doomek_us_sum = doomek_us_max = doomek_us_count = 0;
            t0 += t;
            frames = 0;
            calc_us = send_us = 0;
            tic0 = gametic;
        }
        commands();
    }
}

byte *oled_submit(byte *screen, int swap)
{
    ESP_ERROR_CHECK(xSemaphoreTake(picture_free, pdMS_TO_TICKS(2000)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT);
    int64_t t = esp_timer_get_time();
    shrink(screen);
    shrink_us = esp_timer_get_time() - t;
    xSemaphoreGive(frame_ready);
    return screen;      // the buffer stays the same, there is no swap
}

void oled_init(void)
{
    gpio_config_t g = {.pin_bit_mask = 1ULL << PIN_DC | 1ULL << PIN_RES, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&g));
    spi_bus_config_t b = {.mosi_io_num = PIN_SDA, .miso_io_num = -1, .sclk_io_num = PIN_SCK,
                          .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 256};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &b, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t d = {.clock_speed_hz = 8 * 1000 * 1000, .mode = 0, .spics_io_num = -1, .queue_size = 1};
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &d, &spi));
    gpio_set_level(PIN_RES, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RES, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    static const uint8_t R[] = {0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xAD, 0x8B, 0xA1, 0xC8, 0xDA, 0x12,
                                0x81, 0x80, 0xD9, 0x22, 0xDB, 0x35, 0xA4, 0xA6};
    oled_cmds(R, sizeof R);
    to_display();
    oled_cmds((const uint8_t[]){0xAF}, 1);

    for (int i = 0; i <= 1024; i++) gamma_lut[i] = (uint16_t)(powf(i / 1024.0f, 1.1f) * WHITE_LEVEL + 0.5f);
    frame_ready = xSemaphoreCreateBinary();
    picture_free = xSemaphoreCreateBinary();
    assert(frame_ready && picture_free);
    xSemaphoreGive(picture_free);
    xTaskCreatePinnedToCore(display_task, "oled", 6000, NULL, 6, NULL, 1);
}
