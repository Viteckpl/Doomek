"""Records the board: every tic of the OLED picture and every buzzer note (serial command f).

python tools/record.py capture PORT raw.txt SECONDS              (needs pyserial; start it right after power-up)
python tools/record.py render raw.txt video.mp4 [from_s] [to_s]  (needs numpy and ffmpeg)

The sound is rebuilt from the notes sent to the buzzer (a square wave), not recorded with a microphone.
"""
import base64
import subprocess
import sys
import time

FPS, NOTE_RATE = 35, 140
SCALE, WIDTH, HEIGHT = 14, 1920, 1080


def capture(port, path, count):
    import serial
    s = serial.Serial(baudrate=115200, timeout=0.2)
    s.port, s.dtr, s.rts = port, False, False
    s.open()
    s.set_buffer_size(rx_size=1 << 20)
    end, started = time.time() + count, False
    with open(path, "wb") as f:
        while not started and time.time() < end:
            s.write(b"f")
            t = time.time()
            while time.time() < t + 2 and not started:
                w = s.readline()
                f.write(w)
                started = b"DOOMEK recording: 1" in w
        time.sleep(0.02)
        s.baudrate = 2000000
        while time.time() < end:
            f.write(s.read(65536))
        s.write(b"f")                               # back to the plain log at 115200
    s.close()


def frames(path):
    """(tic, ms, note_no, [(note, loudness)], 1024 bytes of picture) for every good line; counts the bad ones."""
    bad = 0
    for w in open(path, "rb"):
        w = w.strip()
        i = w.find(b"#F ")
        if i < 0:
            continue
        w = w[i:]
        c = w.split(b" ")
        if len(c) != 7:
            bad += 1
            continue
        s = 0
        for b in w[:-9]:
            s = (s * 31 + b) & 0xFFFFFFFF
        if c[6] != b"%08x" % s:
            bad += 1
            continue
        n = bytes.fromhex(c[4].decode())
        yield int(c[1]), int(c[2]), int(c[3]), list(zip(n[::2], n[1::2])), base64.b64decode(c[5])
    print("damaged lines:", bad)


def render(path, out, start=0.0, stop=1e9):
    import numpy as np
    import wave
    fr = list(frames(path))
    t0 = fr[0][1] / 1000 + start
    fr = [k for k in fr if start <= k[1] / 1000 - fr[0][1] / 1000 < stop]
    count = int((fr[-1][1] / 1000 - t0) * FPS) + 1
    print(f"{len(fr)} frames, {count / FPS:.1f} s of video")
    # sound: note number n starts at n / 140 s on the note clock
    HZ = 44100
    # (local minimum: after a frozen picture notes arrive late, and the note clock may skip a few beats)
    r = np.array([k[1] / 1000 - (k[2] + len(k[3])) / NOTE_RATE if k[3] else 1e9 for k in fr])
    clock = [r[max(0, i - 200):i + 200].min() for i in range(len(fr))]
    tones = np.zeros(int(count / FPS * NOTE_RATE) + 2, int)
    loud = np.zeros_like(tones)
    for (_, _, no, notes, _), z in zip(fr, clock):
        for j, (n, g) in enumerate(notes):
            i = round(((no + j) / NOTE_RATE + z - t0) * NOTE_RATE)
            if 0 <= i < len(tones):
                tones[i], loud[i] = n, g
    per_note = HZ // NOTE_RATE
    f = np.where(tones > 0, 175.0 * 2 ** ((tones - 1) / 24.0), 0).repeat(per_note)
    duty = np.where(tones > 0, (8 + 504 * loud ** 2 / 127 ** 2) / 1024, 0).repeat(per_note)
    phase = np.cumsum(f / HZ) % 1.0
    wave_ = np.where(phase < duty, 1.0, 0.0) - duty
    wave_ = np.convolve(wave_, np.ones(4) / 4, "same") * 0.35      # soften the edges a little
    with wave.open(out + ".wav", "wb") as w:
        w.setparams((1, 2, HZ, 0, "NONE", ""))
        w.writeframes((wave_ * 32000).astype("<i2").tobytes())
    ff = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "gray", "-s", "128x64", "-r", str(FPS), "-i", "-",
                           "-i", out + ".wav", "-vf", f"scale={128 * SCALE}:{64 * SCALE}:flags=neighbor,pad={WIDTH}:{HEIGHT}:(ow-iw)/2:(oh-ih)/2:color=black",
                           "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "128k", "-shortest",
                           "-movflags", "+faststart", out], stdin=subprocess.PIPE)
    j = 0
    for i in range(count):
        while j + 1 < len(fr) and fr[j + 1][1] / 1000 - t0 <= i / FPS + 0.5 / FPS:
            j += 1
        s = np.frombuffer(fr[j][4], np.uint8).reshape(8, 128)
        bits = (s[:, None, :] >> np.arange(8)[None, :, None] & 1).reshape(64, 128)
        ff.stdin.write((bits * 255).astype(np.uint8).tobytes())
    ff.stdin.close()
    ff.wait()


if __name__ == "__main__":
    a = sys.argv
    if a[1] == "capture":
        capture(a[2], a[3], float(a[4]))
    else:
        render(a[2], a[3], *map(float, a[4:6]))
