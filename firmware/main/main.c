/* unstoppable-panic-button (承認システム1号機 / 押すしちゃったねマシーン) */
#include "config.h"
#include "audio.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "unstoppable-panic-button";

typedef enum {
    ST_IDLE,        /* フェーズ0 */
    ST_AUTH,        /* フェーズ1 */
    ST_ALERT,       /* フェーズ2 */
    ST_ESCALATION,  /* フェーズ3 */
    ST_RESET,       /* フェーズ4 */
} state_t;

typedef enum { EV_BUTTON, EV_REED, EV_AUDIO_DONE } event_type_t;
typedef struct { event_type_t type; uint32_t ticket; } event_t;

static QueueHandle_t s_events;
static state_t s_state = ST_IDLE;
static uint32_t s_ticket;          /* 現在待っている再生のチケット */
static bool s_alarm_started;       /* ALERT中、イントロ後の警告ブザーに入ったか */
static int64_t s_deadline_ms;      /* 0 = タイマー無効 */

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void lamp_set(bool on) { gpio_set_level(PIN_LAMP, on ? 1 : 0); }

static void enter_idle(void)
{
    s_state = ST_IDLE;
    s_deadline_ms = 0;
    lamp_set(false);
    audio_stop();
    ESP_LOGI(TAG, "IDLE");
}

static void enter_auth(void)
{
    s_state = ST_AUTH;
    lamp_set(false);
    s_ticket = audio_play(CLIP_AUTH, false);
    ESP_LOGI(TAG, "AUTH");
}

static void enter_alert(void)
{
    s_state = ST_ALERT;
    s_alarm_started = false;
    lamp_set(false);   /* 点灯はイントロ終了後(警告サイレン開始と同時) */
    s_ticket = audio_play(CLIP_ALERT_INTRO, false);
    ESP_LOGI(TAG, "ALERT");
}

static void enter_escalation(void)
{
    s_state = ST_ESCALATION;
    s_deadline_ms = 0;
    s_ticket = audio_play(CLIP_ESCALATION, false);
    ESP_LOGI(TAG, "ESCALATION");
}

static void enter_reset(void)
{
    s_state = ST_RESET;
    s_deadline_ms = 0;
    lamp_set(false);
    s_ticket = audio_play(CLIP_RESET, false);   /* 再生中の音声は即中断される */
    ESP_LOGI(TAG, "RESET");
}

static void on_button(void)
{
    switch (s_state) {
    case ST_IDLE:
        enter_auth();
        break;
    case ST_AUTH:
    case ST_ALERT:
    case ST_ESCALATION:
        /* 解除条件: 磁石接近中(LOW)のときのみ。それ以外は無視 */
        if (gpio_get_level(PIN_REED) == 0) {
            enter_reset();
        } else {
            ESP_LOGI(TAG, "button ignored (no key)");
        }
        break;
    case ST_RESET:
        break;
    }
}

/* 磁石が近づいた(LOWになった)エッジ。IDLE中のみ動作確認用に起動音を鳴らす */
static void on_reed(void)
{
    if (s_state == ST_IDLE) {
        s_ticket = audio_play(CLIP_BOOT, false);
        ESP_LOGI(TAG, "reed detected (test sound)");
    }
}

static void on_audio_done(uint32_t ticket)
{
    if (ticket != s_ticket) {
        return;
    }
    switch (s_state) {
    case ST_AUTH:
        enter_alert();
        break;
    case ST_ALERT:
        s_alarm_started = true;
        lamp_set(true);
        s_ticket = audio_play(CLIP_ALARM_LOOP, true);
        s_deadline_ms = now_ms() + ALERT_ALARM_MS;
        break;
    case ST_ESCALATION:
        s_ticket = audio_play(CLIP_ALARM_LOOP, true);   /* 以後永久ループ */
        break;
    case ST_RESET:
        enter_idle();
        break;
    default:
        break;
    }
}

/* audioタスクから呼ばれる */
static void audio_done_cb(uint32_t ticket)
{
    event_t ev = { .type = EV_AUDIO_DONE, .ticket = ticket };
    xQueueSend(s_events, &ev, 0);
}

/* ボタンのポーリング + デバウンス。押下エッジのみイベント化する */
static void button_task(void *arg)
{
    bool stable = false;   /* true = 押下中 */
    int count = 0;
    bool reed_stable = false;   /* true = 磁石あり */
    int reed_count = 0;
    for (;;) {
        bool reed_raw = gpio_get_level(PIN_REED) == 0;
        if (reed_raw == reed_stable) {
            reed_count = 0;
        } else if (++reed_count * BUTTON_POLL_MS >= BUTTON_DEBOUNCE_MS) {
            reed_stable = reed_raw;
            reed_count = 0;
            if (reed_stable) {
                event_t ev = { .type = EV_REED };
                xQueueSend(s_events, &ev, 0);
            }
        }

        bool raw = gpio_get_level(PIN_BUTTON) == 0;
        if (raw == stable) {
            count = 0;
        } else if (++count * BUTTON_POLL_MS >= BUTTON_DEBOUNCE_MS) {
            stable = raw;
            count = 0;
            if (stable) {
                event_t ev = { .type = EV_BUTTON };
                xQueueSend(s_events, &ev, 0);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
}

static void gpio_setup(void)
{
    /* パトランプは最初に必ずLOWへ */
    gpio_reset_pin(PIN_LAMP);
    gpio_set_level(PIN_LAMP, 0);
    gpio_set_direction(PIN_LAMP, GPIO_MODE_OUTPUT);

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_BUTTON) | (1ULL << PIN_REED),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));
}

void app_main(void)
{
    gpio_setup();
    s_events = xQueueCreate(8, sizeof(event_t));
    ESP_ERROR_CHECK(audio_init(audio_done_cb));
    xTaskCreate(button_task, "button", 2048, NULL, 5, NULL);
    enter_idle();
    s_ticket = audio_play(CLIP_BOOT, false);   /* 起動音(IDLE中の完了通知は無視される) */

    for (;;) {
        TickType_t wait = portMAX_DELAY;
        if (s_deadline_ms) {
            int64_t rest = s_deadline_ms - now_ms();
            wait = rest > 0 ? pdMS_TO_TICKS(rest) : 0;
        }
        event_t ev;
        if (xQueueReceive(s_events, &ev, wait) == pdTRUE) {
            if (ev.type == EV_BUTTON) {
                on_button();
            } else if (ev.type == EV_REED) {
                on_reed();
            } else {
                on_audio_done(ev.ticket);
            }
        }
        if (s_deadline_ms && now_ms() >= s_deadline_ms) {
            s_deadline_ms = 0;
            if (s_state == ST_ALERT && s_alarm_started) {
                enter_escalation();
            }
        }
    }
}
