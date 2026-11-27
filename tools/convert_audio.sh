#!/bin/sh
# VOICEVOX等のWAV → 16kHz / 16bit / mono / RAW(s16le) へ変換する。
#
# 使い方:
#   tools/convert_audio.sh <wav入力ディレクトリ> [出力ディレクトリ(default: firmware/main/audio)]
#   入力ディレクトリに auth.wav alert_intro.wav alarm_loop.wav escalation.wav reset.wav を置く。
#
# 単体変換:
#   ffmpeg -y -i in.wav -ar 16000 -ac 1 -f s16le -acodec pcm_s16le out.pcm
#
# 音量が小さい場合は -af "loudnorm=I=-14:TP=-1.0" や -af "volume=2.0" を追加。
set -eu
IN="${1:?usage: $0 <wav dir> [out dir]}"
OUT="${2:-$(dirname "$0")/../firmware/main/audio}"
mkdir -p "$OUT"
for name in auth alert_intro alarm_loop escalation reset; do
    ffmpeg -hide_banner -loglevel error -y -i "$IN/$name.wav" \
        -ar 16000 -ac 1 -f s16le -acodec pcm_s16le "$OUT/$name.pcm"
    echo "$name.pcm: $(wc -c < "$OUT/$name.pcm") bytes"
done
