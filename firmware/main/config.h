#pragma once

/* ---- ピンアサイン (ESP32-C3) ---- */
#define PIN_I2S_BCLK     4
#define PIN_I2S_LRC      5
#define PIN_I2S_DIN      6
#define PIN_LAMP         7   /* Nch MOSFET ゲート (HIGHで点灯) */
#define PIN_BUTTON       3   /* メインボタン (GND落とし, 内部プルアップ) */
#define PIN_REED         10  /* 磁気リードスイッチ (GND落とし, 内部プルアップ) */
#define PIN_AMP_SD       21  /* MAX98357A SD (未接続なら PIN_AMP_SD を -1 に) */

/* ---- 音声 ---- */
#define AUDIO_SAMPLE_RATE      16000
#define AUDIO_VOLUME_PERCENT   100   /* 0-100 */
#define AMP_IDLE_MS            300   /* 再生が途切れてからアンプをSD=LOWにするまで */

/* ---- 入力 ---- */
#define BUTTON_POLL_MS         5
#define BUTTON_DEBOUNCE_MS     30

/* ---- シーケンス ---- */
#define ALERT_ALARM_MS         4000  /* 警告ブザーを鳴らしてから追い打ちに入るまで */
