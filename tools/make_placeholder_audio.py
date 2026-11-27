#!/usr/bin/env python3
"""ビルド確認用の仮音声(トーン)を firmware/main/audio/ に生成する。
本番ではVOICEVOX等の音声を tools/convert_audio.sh で変換して上書きすること。
16kHz / 16bit / mono / RAW(s16le)。"""
import math, struct, sys, pathlib

SR = 16000
OUT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "firmware/main/audio")

def tone(freq, sec, amp=0.5):
    n = int(SR * sec)
    fade = int(SR * 0.01)
    out = []
    for i in range(n):
        env = min(1, i / fade, (n - i) / fade)
        out.append(amp * env * math.sin(2 * math.pi * freq * i / SR))
    return out

def silence(sec):
    return [0.0] * int(SR * sec)

def siren(sec, lo=600, hi=1200, period=1.0, amp=0.6):
    """周期が整数なので先頭と末尾が連続し、ループしてもシームレス。"""
    n = int(SR * sec)
    phase, out = 0.0, []
    for i in range(n):
        t = (i / SR) % period / period
        f = lo + (hi - lo) * (1 - abs(2 * t - 1))
        phase += 2 * math.pi * f / SR
        out.append(amp * math.sin(phase))
    return out

def save(name, samples):
    data = b"".join(struct.pack("<h", int(max(-1, min(1, s)) * 32767)) for s in samples)
    (OUT / name).write_bytes(data)
    print(f"{name}: {len(data)} bytes ({len(samples) / SR:.2f}s)")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    # auth: ピンポーン + (「認証しました」の代わりの3ビープ)
    save("auth.pcm", tone(880, 0.35) + tone(660, 0.6) + silence(0.2) + tone(1000, 0.1) * 1 + silence(0.1) + tone(1000, 0.1) + silence(0.1) + tone(1000, 0.1) + silence(0.3))
    save("alert_intro.pcm", tone(440, 0.4) + silence(0.1) + tone(440, 0.4) + silence(0.1) + tone(440, 0.8) + silence(0.2))
    # alarm_loop: 1周期1秒のサイレン x 2
    save("alarm_loop.pcm", siren(2.0))
    save("escalation.pcm", sum(([*tone(1500, 0.12), *silence(0.08)] for _ in range(12)), []) + silence(0.3))
    save("reset.pcm", tone(523, 0.2) + tone(659, 0.2) + tone(784, 0.5) + silence(0.2))


if __name__ == "__main__":
    main()
