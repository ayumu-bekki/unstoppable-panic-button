#!/usr/bin/env python3
"""Gemini TTS (gemini-3.8-flash-tts) で音声を生成し、firmware/main/audio/*.pcm を作る。

  export GEMINI_API_KEY=...   # Google AI Studio のAPIキー
  python3 tools/gen_voice.py [--voice Kore] [--model gemini-3.8-flash-tts] [--out DIR]

- 台詞4本(auth/alert_intro/escalation/reset)をTTSで生成。
- チャイムとサイレンは合成(auth = チャイム + 認証音声, alarm_loop = サイレン)。
- 生成したWAVは tools/voice_wav/ に保存。同名ファイルがあればAPIを呼ばず再利用する(--force で再生成)。
  → 台詞やスタイルを変えたいときだけ該当WAVを消して再実行すればよい。
標準ライブラリのみ。16kHz/16bit/mono/RAWで出力する。"""
import argparse, base64, io, json, os, pathlib, sys, urllib.request, urllib.error, wave
import array, subprocess

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from make_placeholder_audio import tone, silence, siren, SR  # noqa: E402

ENDPOINT = "https://generativelanguage.googleapis.com/v1beta/interactions"

# 声質を統一するため、全台詞で同じスタイル指定を使う(台詞ごとに変えると別人のように聞こえる)。
# 緊張感は声ではなく、音量・サイレン・パトランプで出す。
STYLE = "calm, polite and reassuring, like a friendly automated announcement"
LINES = {
    "auth": "認証しました。",
    "alert_intro": "自爆シークエンスを、開始します。",
    "escalation": "エラー。停止操作を、受け付けません。解除キーが、認識されません。",
    "reset": "管理者権限を、確認。シークエンスを、中止しました。",
}


def build_body(model, voice, text, style, variant):
    """variant: 0=sample_rate指定あり(現状400になる) / 1=sample_rate指定なし(標準) / 2=+style指定なし / 3=+speech_configをオブジェクト形式に"""
    content = {"type": "text", "text": text}
    if variant < 2:
        content["annotations"] = [{"type": "speech_metadata", "style": style}]
    fmt = {"type": "audio", "mime_type": "audio/wav"}
    if variant < 1:
        fmt["sample_rate"] = SR
    speech = {"voice": voice} if variant >= 3 else [{"voice": voice}]
    return {
        "model": model,
        "input": [{"type": "user_input", "content": [content]}],
        "response_format": fmt,
        "generation_config": {"speech_config": speech},
    }


def post(body):
    req = urllib.request.Request(
        ENDPOINT, data=json.dumps(body).encode(), method="POST",
        headers={"x-goog-api-key": os.environ["GEMINI_API_KEY"], "Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=120) as r:
        return json.load(r)


def synth(model, voice, text, style, variant=None):
    """400が返ったら、仕様が曖昧な指定を順に外して再試行する(--variant で固定可)。"""
    variants = [variant] if variant is not None else range(1, 4)
    for v in variants:
        try:
            res = post(build_body(model, voice, text, style, v))
        except urllib.error.HTTPError as e:
            msg = e.read().decode(errors="replace")
            print(f"  variant {v}: HTTP {e.code} {msg}", file=sys.stderr)
            if e.code == 400:
                continue
            sys.exit(1)
        for step in res.get("steps", []):
            for c in step.get("content", []):
                if c.get("type") == "audio" and c.get("data"):
                    print(f"  ok (variant {v})")
                    return base64.b64decode(c["data"])
        sys.exit("音声データがレスポンスに含まれていません: " + json.dumps(res)[:500])
    sys.exit("全ての変種が400でした。上のエラーと、AI Studioで動いたリクエスト例を確認してください。")


def resample(s, src):
    """線形補間で src Hz → SR Hz"""
    if src == SR:
        return s
    n = int(len(s) * SR / src)
    out = []
    for i in range(n):
        pos = i * src / SR
        j = int(pos)
        f = pos - j
        nxt = s[j + 1] if j + 1 < len(s) else s[j]
        out.append(s[j] * (1 - f) + nxt * f)
    return out


def wav_to_samples(wav_bytes):
    with wave.open(io.BytesIO(wav_bytes)) as w:
        assert w.getsampwidth() == 2 and w.getnchannels() == 1, "16bit mono WAVのみ対応"
        rate = w.getframerate()
        a = array.array("h")
        a.frombytes(w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        a.byteswap()
    return resample([x / 32768 for x in a], rate)


def trim_and_normalize(s, peak=0.9, thresh=0.01):
    """前後の無音を削り、ピークを peak に正規化する。"""
    idx = [i for i, x in enumerate(s) if abs(x) > thresh]
    if not idx:
        return s
    s = s[max(0, idx[0] - int(SR * 0.05)): idx[-1] + int(SR * 0.1)]
    m = max(abs(x) for x in s)
    return [x * peak / m for x in s]


def load_audio_file(path):
    """mp3等 → 16kHz/mono のサンプル列(ffmpegを使用)。ピークを正規化する。"""
    raw = subprocess.run(
        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-i", str(path),
         "-ar", str(SR), "-ac", "1", "-f", "s16le", "-"],
        check=True, capture_output=True).stdout
    a = array.array("h")
    a.frombytes(raw)
    if sys.byteorder == "big":
        a.byteswap()
    s = [x / 32768 for x in a]
    m = max(abs(x) for x in s)
    return [x * 0.9 / m for x in s]


def save(out, name, samples):
    a = array.array("h", (int(max(-1, min(1, x)) * 32767) for x in samples))
    if sys.byteorder == "big":
        a.byteswap()
    (out / f"{name}.pcm").write_bytes(a.tobytes())
    print(f"{name}.pcm: {len(a) * 2} bytes ({len(a) / SR:.2f}s)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default="gemini-3.8-flash-tts")
    ap.add_argument("--voice", default="Kore")
    ap.add_argument("--out", default=str(pathlib.Path(__file__).parent.parent / "firmware" / "main" / "audio"))
    ap.add_argument("--cache", default=str(pathlib.Path(__file__).parent / "voice_wav"))
    ap.add_argument("--variant", type=int, choices=range(4), help="リクエスト変種を固定(通常は自動で順に試す)")
    ap.add_argument("--only", nargs="+", choices=list(LINES), help="指定した台詞だけ再生成(生成は毎回少し違うので、気に入るまで繰り返せる)")
    ap.add_argument("--force", action="store_true", help="キャッシュ済みWAVも再生成")
    args = ap.parse_args()

    out, cache = pathlib.Path(args.out), pathlib.Path(args.cache)
    out.mkdir(parents=True, exist_ok=True)
    cache.mkdir(parents=True, exist_ok=True)

    voices = {}
    for name, text in LINES.items():
        f = cache / f"{name}.wav"
        if args.force or (args.only and name in args.only) or not f.exists():
            if "GEMINI_API_KEY" not in os.environ:
                sys.exit("環境変数 GEMINI_API_KEY を設定してください")
            print(f"generating {name}: {text}")
            f.write_bytes(synth(args.model, args.voice, text, STYLE, args.variant))
        voices[name] = trim_and_normalize(wav_to_samples(f.read_bytes()))

    chime = tone(880, 0.35) + tone(660, 0.7)
    save(out, "auth", chime + silence(0.25) + voices["auth"] + silence(0.2))
    save(out, "alert_intro", voices["alert_intro"] + silence(0.2))
    siren_file = pathlib.Path(__file__).parent / "assets" / "siren.mp3"
    # siren.mp3 があるときだけ alarm_loop を作り直す。無ければ既存のPCMをそのまま使う。
    if siren_file.exists():
        save(out, "alarm_loop", load_audio_file(siren_file))
    elif not (out / "alarm_loop.pcm").exists():
        print("warning: siren.mp3 も alarm_loop.pcm も無いため合成サイレンを使います", file=sys.stderr)
        save(out, "alarm_loop", siren(2.0))
    save(out, "escalation", voices["escalation"] + silence(0.2))
    save(out, "reset", voices["reset"] + silence(0.2))


if __name__ == "__main__":
    main()
