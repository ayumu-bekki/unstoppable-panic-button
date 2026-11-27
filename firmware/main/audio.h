#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    CLIP_AUTH,
    CLIP_ALERT_INTRO,
    CLIP_ALARM_LOOP,
    CLIP_ESCALATION,
    CLIP_RESET,
    CLIP_BOOT,
} clip_id_t;

/* 非ループ再生が最後まで終わったとき(中断時は呼ばれない)に audio タスクから呼ばれる。
 * 引数は audio_play() が返したチケット。コールバック内ではブロックしないこと。 */
typedef void (*audio_done_cb_t)(uint32_t ticket);

esp_err_t audio_init(audio_done_cb_t cb);

/* 現在の再生を即座に中断して clip を再生する(ノンブロッキング)。チケットを返す。 */
uint32_t audio_play(clip_id_t clip, bool loop);

/* 再生を中断して無音にする(ノンブロッキング)。 */
void audio_stop(void);
