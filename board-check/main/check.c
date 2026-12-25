// Board check for Doomek: ESP32-S3 N16R8, 1.3" OLED (SPI, 7 pins) and buzzer, without Doom.
// Serial port at 115200. Commands (one character): s = probe (active from the start), r = report and shorts, e = screen, b = buzzer.
// Probe: a wire from GPIO16 (hole j14) through about 1 kOhm. The RGB LED and the serial port tell what it touches. Use it without the display.
// Wiring: docs/build-guide.md.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/rmt_tx.h"
#include "driver/spi_master.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "frame.h"

#define PIN_SCK 4    // clock
#define PIN_SDA 5    // data
#define PIN_RES 7
#define PIN_DC 6
// the display's CS is tied to GND (the only device on SPI)
#define PIN_PROBE 16
#define PIN_BUZZER 2   // on the a-e side, next to the buzzer
#define COLUMN0 2  // the SH1106 has 132 columns, 128 visible from the second one; an SSD1306 would show the picture shifted by 2

static spi_device_handle_t oled;
static uint8_t screen[8][128];

static void send(const uint8_t *data, int count, int dc)
{
    spi_transaction_t t = {.length = count * 8, .tx_buffer = data};
    gpio_set_level(PIN_DC, dc);
    ESP_ERROR_CHECK(spi_device_polling_transmit(oled, &t));
}

static void command(uint8_t r) { send(&r, 1, 0); }

static void show(void)
{
    static DMA_ATTR uint8_t row[128];
    for (int s = 0; s < 8; s++) {
        command(0xB0 | s);
        command(0x00 | (COLUMN0 & 15));
        command(0x10 | (COLUMN0 >> 4));
        memcpy(row, screen[s], 128);
        send(row, 128, 1);
    }
}

static void pixel(int x, int y, int on)
{
    if (on) screen[y / 8][x] |= 1 << (y % 8);
    else screen[y / 8][x] &= ~(1 << (y % 8));
}

static void oled_start(void)
{
    gpio_config_t g = {.pin_bit_mask = 1ULL << PIN_DC | 1ULL << PIN_RES, .mode = GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&g));
    spi_bus_config_t b = {.mosi_io_num = PIN_SDA, .miso_io_num = -1, .sclk_io_num = PIN_SCK,
                          .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 1024};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &b, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t d = {.clock_speed_hz = 4 * 1000 * 1000, .mode = 0, .spics_io_num = -1, .queue_size = 1};
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &d, &oled));
    gpio_set_level(PIN_RES, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RES, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    static const uint8_t R[] = {0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xAD, 0x8B, 0xA1, 0xC8, 0xDA, 0x12,
                                0x81, 0x80, 0xD9, 0x22, 0xDB, 0x35, 0xA4, 0xA6};
    for (size_t i = 0; i < sizeof R; i++) command(R[i]);
    memset(screen, 0, sizeof screen);
    show();
    command(0xAF);
}

static void tone(int hz, int ms)
{
    if (hz) {
        ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, hz);
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 512);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    }
    vTaskDelay(pdMS_TO_TICKS(ms));
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void buzzer_start(void)
{
    ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
                             .timer_num = LEDC_TIMER_0, .freq_hz = 1000, .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    ledc_channel_config_t c = {.gpio_num = PIN_BUZZER, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
                               .timer_sel = LEDC_TIMER_0, .duty = 0};
    ESP_ERROR_CHECK(ledc_channel_config(&c));
}

// All free PSRAM: write and read back two patterns (the second is the inverse). Returns the number of bad words, -1 = no memory.
static int psram_test(size_t *count)
{
    *count = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) & ~(size_t)3;
    uint32_t *p = *count ? heap_caps_malloc(*count, MALLOC_CAP_SPIRAM) : NULL;
    if (!p) return -1;
    size_t n = *count / 4;
    int errors = 0;
    for (int round_no = 0; round_no < 2; round_no++) {
        uint32_t mask = round_no ? 0xFFFFFFFF : 0;
        for (size_t i = 0; i < n; i++) p[i] = (uint32_t)(i * 2654435761u) ^ mask;
        for (size_t i = 0; i < n; i++) errors += p[i] != ((uint32_t)(i * 2654435761u) ^ mask);
        vTaskDelay(1);
    }
    heap_caps_free(p);
    return errors;
}

static void report(void)
{
    esp_chip_info_t c;
    esp_chip_info(&c);
    uint32_t flash = 0;
    esp_err_t e = esp_flash_get_physical_size(NULL, &flash);
    printf("\n=== DOOMEK BOARD CHECK ===\n");
    printf("chip:   %s, %d cores, revision %d.%d\n", c.model == CHIP_ESP32S3 ? "ESP32-S3" : "OTHER!", c.cores,
           c.revision / 100, c.revision % 100);
    printf("flash:  %" PRIu32 " MB  %s\n", flash >> 20, e == ESP_OK && flash == 16u << 20 ? "OK" : "WRONG (16 expected)");
    size_t psram = esp_psram_is_initialized() ? esp_psram_get_size() : 0, count;
    printf("PSRAM:  %u MB  %s\n", (unsigned)(psram >> 20), psram == 8u << 20 ? "OK" : "WRONG (8 expected)");
    int64_t t = esp_timer_get_time();
    int b = psram_test(&count);
    printf("PSRAM test: %u KB, errors: %d, %d ms  %s\n", (unsigned)(count >> 10), b, (int)((esp_timer_get_time() - t) / 1000),
           b == 0 ? "OK" : "WRONG");
}

// --- on-board RGB LED (WS2812 on GPIO48 or 38, depending on the board version, so both are driven) ---
static rmt_channel_handle_t led[2];
static rmt_encoder_handle_t led_encoder;

static void led_start(void)
{
    static const int P[2] = {48, 38};
    for (int i = 0; i < 2; i++) {
        rmt_tx_channel_config_t k = {.gpio_num = P[i], .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10000000,
                                     .mem_block_symbols = 48, .trans_queue_depth = 1};
        ESP_ERROR_CHECK(rmt_new_tx_channel(&k, &led[i]));
        ESP_ERROR_CHECK(rmt_enable(led[i]));
    }
    rmt_bytes_encoder_config_t b = {
        .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
        .bit1 = {.level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3},
        .flags.msb_first = 1,
    };
    ESP_ERROR_CHECK(rmt_new_bytes_encoder(&b, &led_encoder));
}

static void color(uint32_t rgb)
{
    uint8_t grb[3] = {rgb >> 8, rgb >> 16, rgb};
    rmt_transmit_config_t c = {.loop_count = 0};
    for (int i = 0; i < 2; i++) {
        rmt_transmit(led[i], led_encoder, grb, 3, &c);
        rmt_tx_wait_all_done(led[i], 100);
    }
}

// --- connections ---
static const struct {
    int pin;
    const char *name;
    uint32_t color;
} S[] = {{PIN_SCK, "SCK", 0x003000},        // green
         {PIN_SDA, "SDA", 0x302000},        // yellow
         {PIN_RES, "RES", 0x200030},       // purple
         {PIN_DC, "DC", 0x202020},         // white
         {PIN_BUZZER, "BUZZER", 0x003030}};  // cyan
#define N_WIRES ((int)(sizeof S / sizeof S[0]))
enum { NOTHING = -1, GROUND = 100, SUPPLY = 101 };

static int read_pin(int pin, gpio_pull_mode_t p)
{
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, p);
    esp_rom_delay_us(60);
    return gpio_get_level(pin);
}

static void drive_pin(int pin, int level)
{
    gpio_set_level(pin, level);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    esp_rom_delay_us(20);
}

static void release_all(void)
{
    for (int i = 0; i < N_WIRES; i++) {
        gpio_reset_pin(S[i].pin);
        read_pin(S[i].pin, GPIO_FLOATING);
    }
    gpio_reset_pin(PIN_PROBE);
    read_pin(PIN_PROBE, GPIO_FLOATING);
}

// Shorts between wires and to GND and 3V3. Without the display and the probe.
static void short_check(void)
{
    int bad = 0;
    release_all();
    for (int i = 0; i < N_WIRES; i++) {
        int up = read_pin(S[i].pin, GPIO_PULLUP_ONLY), down = read_pin(S[i].pin, GPIO_PULLDOWN_ONLY);
        read_pin(S[i].pin, GPIO_FLOATING);
        if (!up && S[i].pin == PIN_BUZZER) {
            printf("pin %d: buzzer connected (or a short to GND)\n", S[i].pin);
        } else if (!up || down) {
            printf("WRONG: %s (pin %d) is shorted to %s\n", S[i].name, S[i].pin, up ? "3V3" : "GND");
            bad++;
        }
    }
    for (int i = 0; i < N_WIRES; i++) {
        for (int j = i + 1; j < N_WIRES; j++) {
            if (!read_pin(S[j].pin, GPIO_PULLUP_ONLY)) continue;      // shorted to GND, already reported
            drive_pin(S[i].pin, 0);
            esp_rom_delay_us(40);
            if (!gpio_get_level(S[j].pin)) {
                printf("WRONG: %s (pin %d) is shorted to %s (pin %d)\n", S[i].name, S[i].pin, S[j].name, S[j].pin);
                bad++;
            }
            read_pin(S[i].pin, GPIO_FLOATING);
            read_pin(S[j].pin, GPIO_FLOATING);
        }
    }
    printf("shorts: %s\n", bad ? "FOUND, see above" : "none, OK");
}

static int what_it_touches(void)
{
    int up = read_pin(PIN_PROBE, GPIO_PULLUP_ONLY), down = read_pin(PIN_PROBE, GPIO_PULLDOWN_ONLY), result = NOTHING;
    read_pin(PIN_PROBE, GPIO_FLOATING);
    if (!up) return GROUND;
    if (down) return SUPPLY;
    for (int i = 0; i < N_WIRES && result == NOTHING; i++) {
        read_pin(S[i].pin, GPIO_PULLUP_ONLY);
        drive_pin(PIN_PROBE, 0);
        esp_rom_delay_us(40);
        int a = gpio_get_level(S[i].pin);
        read_pin(PIN_PROBE, GPIO_FLOATING);
        read_pin(S[i].pin, GPIO_PULLDOWN_ONLY);
        drive_pin(PIN_PROBE, 1);
        esp_rom_delay_us(40);
        int b = gpio_get_level(S[i].pin);
        read_pin(PIN_PROBE, GPIO_FLOATING);
        read_pin(S[i].pin, GPIO_FLOATING);
        if (!a && b) result = i;
    }
    return result;
}

static int read_key(void)
{
    int c = getchar();
    if (c == EOF) clearerr(stdin);
    return c;
}

// Returns the command that ended probing.
static int probe(void)
{
    release_all();
    printf("PROBE: touch things with the end of the wire (GPIO%d through about 1 kOhm).\n", PIN_PROBE);
    int shown = NOTHING, candidate = NOTHING, count = 0;
    for (;;) {
        int c = read_key();
        if (c == 'r' || c == 'e' || c == 'b') return c;
        int t = what_it_touches();
        count = t == candidate ? count + 1 : 0;
        candidate = t;
        if (count >= 4 && t != shown) {        // the same for about 0.1 s
            shown = t;
            if (t == NOTHING) {
                color(0);
                printf("  -\n");
            } else if (t == GROUND) {
                color(0x000040);            // blue
                printf("touching: GND\n");
            } else if (t == SUPPLY) {
                color(0x400000);            // red
                printf("touching: 3V3\n");
            } else {
                color(S[t].color);
                printf("touching: %s (pin %d)\n", S[t].name, S[t].pin);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void draw(int no)
{
    memset(screen, no == 1 ? 0xFF : 0, sizeof screen);
    if (no == 0) {                          // the frame must touch all four edges of the screen
        for (int x = 0; x < 128; x++) {
            pixel(x, 0, 1);
            pixel(x, 63, 1);
            pixel(x, x / 2, 1);
            pixel(x, 63 - x / 2, 1);
        }
        for (int y = 0; y < 64; y++) {
            pixel(0, y, 1);
            pixel(127, y, 1);
        }
    }
    if (no == 2)
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 128; x++) pixel(x, y, (x + y) & 1);
    if (no == 3) memcpy(screen, FRAME, sizeof screen);
    show();
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));
    led_start();
    color(0);
    report();
    short_check();
    int c = probe();
    for (;;) {
        if (c == 'r') {
            report();
            short_check();
            c = probe();
        } else if (c == 'b') {
            printf("BUZZER: three tones\n");
            gpio_reset_pin(PIN_BUZZER);
            buzzer_start();
            tone(523, 250);
            tone(659, 250);
            tone(784, 400);
            c = probe();
        } else {
            printf("SCREEN: frame with diagonals, all white, checkerboard, a Doom frame (repeats; any command restarts)\n");
            oled_start();
            for (int no = 0;; no = (no + 1) % 4) {
                draw(no);
                for (int i = 0; i < (no == 3 ? 120 : 60); i++) {
                    int z = read_key();
                    if (z == 's' || z == 'r' || z == 'e' || z == 'b') esp_restart();
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
            }
        }
    }
}
