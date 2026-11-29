#!/usr/bin/env python3
"""Convert the downloaded CC0 WAV sources into Klak's four-slot theme format."""
from pathlib import Path
import wave
import zipfile

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "assets" / "original"
THEMES = ROOT / "themes"
RATE = 44100


def read_wav(path):
    with wave.open(str(path), "rb") as f:
        channels, width, rate, frames = f.getnchannels(), f.getsampwidth(), f.getframerate(), f.getnframes()
        if width != 2:
            raise ValueError(f"Expected 16-bit PCM: {path}")
        samples = np.frombuffer(f.readframes(frames), dtype="<i2").astype(np.float32) / 32768
    if channels > 1:
        samples = samples.reshape(-1, channels).mean(axis=1)
    if rate != RATE:
        old_x = np.arange(len(samples), dtype=np.float64) / rate
        new_n = round(len(samples) * RATE / rate)
        samples = np.interp(np.arange(new_n, dtype=np.float64) / RATE, old_x, samples).astype(np.float32)
    return trim(samples)


def trim(samples):
    if not len(samples):
        return samples
    threshold = max(0.0015, float(np.max(np.abs(samples))) * 0.018)
    active = np.flatnonzero(np.abs(samples) >= threshold)
    if len(active):
        start = max(0, int(active[0]) - int(.002 * RATE))
        stop = min(len(samples), int(active[-1]) + int(.025 * RATE))
        samples = samples[start:stop]
    return samples


def write_wav(path, samples, gain=0.82, peak_limit=0.88):
    path.parent.mkdir(parents=True, exist_ok=True)
    samples = np.asarray(samples, dtype=np.float32)
    peak = float(np.max(np.abs(samples))) if len(samples) else 0
    if peak > 0:
        samples = samples * min(gain / peak, peak_limit / peak)
    pcm = np.clip(samples * 32767, -32768, 32767).astype("<i2")
    with wave.open(str(path), "wb") as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(RATE)
        f.writeframes(pcm.tobytes())


def double_hit(samples, gap=.055):
    pad = np.zeros(round(gap * RATE), dtype=np.float32)
    return np.concatenate([samples, pad, samples * .56])


def make_theme(folder, name, key, space, enter, backspace, variants=(), gain=.82):
    path = THEMES / folder
    path.mkdir(parents=True, exist_ok=True)
    (path / "theme.ini").write_text(f"[Theme]\nName={name}\n", encoding="utf-8")
    for filename, samples in [("key.wav", key), ("space.wav", space), ("enter.wav", enter), ("backspace.wav", backspace)]:
        write_wav(path / filename, samples, gain=gain)
    for i, samples in enumerate(variants, 1):
        write_wav(path / f"key-{i:02}.wav", samples, gain=gain)


def main():
    # Cassie-OrbitGames and BMacZero typewriter takes from OpenGameArt, plus the
    # keyboard pack's individual Cherry KC 1000 recordings by Unicae Games.
    oga_type = SOURCE / "oga-typewriter"
    mechanical = SOURCE / "oga-mechanical"
    keyboard_zip = SOURCE / "oga-keyboard" / "unicae_games_keyboard_soundpack_1.zip"
    with zipfile.ZipFile(keyboard_zip) as archive:
        key_names = sorted(n for n in archive.namelist() if n.startswith("Single Keys/keypress-") and n.endswith(".wav"))
        cherry = []
        for name in key_names:
            from io import BytesIO
            import tempfile
            with tempfile.NamedTemporaryFile(suffix=".wav") as f:
                f.write(archive.read(name)); f.flush(); cherry.append(read_wav(Path(f.name)))

    typewriter_variants = [read_wav(oga_type / f"typewriter{i}.wav") for i in range(1, 9)]
    typewriter_key = read_wav(mechanical / "typewriter.wav")
    light_clunk = read_wav(mechanical / "lightclunk1.wav")
    squeaky = read_wav(mechanical / "squeakyclick1.wav")
    tick = read_wav(SOURCE / "mildlyuseless" / "ui-typing-tick.wav")

    make_theme("typewriter-cc0", "Живая машинка · CC0", typewriter_key,
               light_clunk, typewriter_variants[7], squeaky,
               variants=typewriter_variants)
    make_theme("cherry-kc1000", "Cherry KC 1000 · 32 варианта", cherry[0], cherry[1], cherry[29], cherry[3],
               variants=cherry)
    ui_variants = [tick, cherry[4], cherry[8], cherry[11], cherry[17], cherry[19], cherry[23], cherry[27]]
    make_theme("soft-ui", "Мягкий UI-клик · CC0", tick, light_clunk,
               double_hit(tick), squeaky, variants=ui_variants, gain=.62)


if __name__ == "__main__":
    main()
