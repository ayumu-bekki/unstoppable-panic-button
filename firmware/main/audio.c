#include "audio.h"
#include "config.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "audio";

#define CHUNK_SAMPLES 256

#define CLIP_EXTERN(name) \
    extern const uint8_t _binary_##name##_pcm_start[]; \
    extern const uint8_t _binary_##name##_pcm_end[]
CLIP_EXTERN(auth);
CLIP_EXTERN(alert_intro);
CLIP_EXTERN(alarm_loop);
CLIP_EXTERN(escalation);
CLIP_EXTERN(reset);
CLIP_EXTERN(boot);

typedef struct {
    const uint8_t *data;
    size_t len;
} clip_t;

static clip_t get_clip(clip_id_t id)
{
#define CLIP(name) { _binary_##name##_pcm_start, (size_t)(_binary_##name##_pcm_end - _binary_##name##_pcm_start) }
    switch (id) {
    case CLIP_AUTH:        return (clip_t)CLIP(auth);
    case CLIP_ALERT_INTRO: return (clip_t)CLIP(alert_intro);
    case CLIP_ALARM_LOOP:  return (clip_t)CLIP(alarm_loop);
    case CLIP_ESCALATION:  return (clip_t)CLIP(escalation);
    case CLIP_BOOT:        return (clip_t)CLIP(boot);
    default:               return (clip_t)CLIP(reset);
    }
#undef CLIP
}

typedef struct {
    clip_t clip;
    bool loop;
    uint32_t ticket;
} request_t;

static i2s_chan_handle_t s_tx;
static QueueHandle_t s_queue;
static audio_done_cb_t s_done_cb;
static volatile uint32_t s_ticket;   /* 最新のチケット。リクエストのチケットと異なれば中断 */
static bool s_amp_on;

static void amp_set(bool on)
{
    if (on == s_amp_on) {
        return;
    }
    if (on) {
#if PIN_AMP_SD >= 0
        gpio_set_level(PIN_AMP_SD, 1);
#endif
        i2s_channel_enable(s_tx);
        vTaskDelay(pdMS_TO_TICKS(10));   /* アンプの立ち上がり待ち */
    } else {
        i2s_channel_disable(s_tx);
#if PIN_AMP_SD >= 0
        gpio_set_level(PIN_AMP_SD, 0);
#endif
    }
    s_amp_on = on;
}

/* 最後まで再生したら true、中断されたら false */
static bool play_clip(const request_t *req)
{
    static int16_t mono[CHUNK_SAMPLES];
    static int16_t stereo[CHUNK_SAMPLES * 2];
    const size_t total = req->clip.len / sizeof(int16_t);

    do {
        for (size_t pos = 0; pos < total; ) {
            if (req->ticket != s_ticket) {
                return false;
            }
            size_t n = total - pos;
            if (n > CHUNK_SAMPLES) {
                n = CHUNK_SAMPLES;
            }
            /* Flash上のデータはアライメント不定なのでmemcpyで読む */
            memcpy(mono, req->clip.data + pos * sizeof(int16_t), n * sizeof(int16_t));
            for (size_t i = 0; i < n; i++) {
                int16_t s = mono[i];
#if AUDIO_VOLUME_PERCENT < 100
                s = (int16_t)((int32_t)s * AUDIO_VOLUME_PERCENT / 100);
#endif
                stereo[2 * i] = s;       /* モノラルをL/Rに複製 (MAX98357Aのモード差による音量低下を防ぐ) */
                stereo[2 * i + 1] = s;
            }
            size_t written;
            i2s_channel_write(s_tx, stereo, n * 2 * sizeof(int16_t), &written, 1000);
            pos += n;
        }
    } while (req->loop && req->ticket == s_ticket);

    return req->ticket == s_ticket;
}

static void audio_task(void *arg)
{
    request_t req;
    for (;;) {
        TickType_t wait = s_amp_on ? pdMS_TO_TICKS(AMP_IDLE_MS) : portMAX_DELAY;
        if (xQueueReceive(s_queue, &req, wait) != pdTRUE) {
            amp_set(false);
            continue;
        }
        if (req.ticket != s_ticket) {
            continue;   /* 既に無効化されたリクエスト */
        }
        amp_set(true);
        if (play_clip(&req) && !req.loop && s_done_cb) {
            s_done_cb(req.ticket);
        }
    }
}

esp_err_t audio_init(audio_done_cb_t cb)
{
    s_done_cb = cb;

#if PIN_AMP_SD >= 0
    gpio_config_t sd = {
        .pin_bit_mask = 1ULL << PIN_AMP_SD,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&sd));
    gpio_set_level(PIN_AMP_SD, 0);
#endif

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 4;
    chan_cfg.dma_frame_num = 240;
    chan_cfg.auto_clear = true;   /* データが無いときは無音を出力 */
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_I2S_BCLK,
            .ws = PIN_I2S_LRC,
            .dout = PIN_I2S_DIN,
            .din = I2S_GPIO_UNUSED,
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std_cfg));

    s_queue = xQueueCreate(1, sizeof(request_t));
    if (!s_queue || xTaskCreate(audio_task, "audio", 4096, NULL, 6, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to start audio task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

uint32_t audio_play(clip_id_t clip, bool loop)
{
    request_t req = { .clip = get_clip(clip), .loop = loop, .ticket = ++s_ticket };
    xQueueOverwrite(s_queue, &req);   /* 再生中のタスクはチケット不一致で即中断する */
    return req.ticket;
}

void audio_stop(void)
{
    ++s_ticket;
}
