#!/usr/bin/env python3
# =============================================================================
# gensfx - synthesize the BLACK WIRE SFX bank.
#
# Writes an 'SFX ' payload body (docs/FILE_FORMATS.md section 13): count, pad, a
# table of {offset:4, len:2, rate:2}, then concatenated signed 8-bit PCM.  The
# order matches SfxId in include/audio.h.  Samples are synthesized at 8 kHz, so
# the stored 'rate' is the matching Paula period (~443 at PAL).
#
#   python3 tools/gensfx.py --out build/sfx.bank
# =============================================================================
import sys, math, struct

RATE = 8000
PERIOD = 443                       # Paula period for ~8 kHz PAL playback


def env(buf):
    """Linear fade-out to avoid a click at the tail."""
    n = len(buf)
    out = bytearray(n)
    for i in range(n):
        v = buf[i] if buf[i] < 128 else buf[i] - 256   # to signed
        v = int(v * (1.0 - i / n))
        out[i] = v & 0xFF
    return out

def tone(freq, dur, vol=90, wave='sine'):
    n = int(RATE * dur)
    out = bytearray(n)
    for i in range(n):
        t = i / RATE
        if wave == 'square':
            v = 1.0 if math.sin(2 * math.pi * freq * t) >= 0 else -1.0
        elif wave == 'saw':
            v = 2.0 * ((freq * t) % 1.0) - 1.0
        else:
            v = math.sin(2 * math.pi * freq * t)
        out[i] = int(v * vol) & 0xFF
    return out

def noise(dur, vol=90, seed=1):
    n = int(RATE * dur)
    out = bytearray(n)
    s = seed
    for i in range(n):
        s = (s * 1103515245 + 12345) & 0x7fffffff
        v = (((s >> 16) & 0xFF) - 128) * vol / 128.0
        out[i] = int(v) & 0xFF
    return out

def sweep(f0, f1, dur, vol=90):
    n = int(RATE * dur)
    out = bytearray(n)
    ph = 0.0
    for i in range(n):
        f = f0 + (f1 - f0) * (i / n)
        ph += 2 * math.pi * f / RATE
        out[i] = int(math.sin(ph) * vol) & 0xFF
    return out

def cat(*parts):
    out = bytearray()
    for p in parts:
        out += p
    if len(out) & 1:               # Paula wants an even length
        out += bytes([0])
    return bytes(out)


def expenv(buf, tau_frac=0.25):
    """Exponential decay - percussive and natural where env() is linear."""
    n = len(buf)
    out = bytearray(n)
    for i in range(n):
        v = buf[i] if buf[i] < 128 else buf[i] - 256
        out[i] = int(v * math.exp(-i / (n * tau_frac))) & 0xFF
    return out

def dtone(freq, dur, vol=90, tau=0.25, h2=0.0, drop=0.0):
    """Damped tone: fundamental + a fading 2nd partial, exponential decay,
    optional downward pitch drop - a struck object, not an oscillator."""
    n = int(RATE * dur)
    out = bytearray(n)
    ph = 0.0
    for i in range(n):
        t = i / n
        ph += 2 * math.pi * freq * (1.0 - drop * t) / RATE
        v = math.sin(ph) + h2 * math.sin(2 * ph) * math.exp(-t * 6)
        out[i] = int(v * vol * math.exp(-t / tau)) & 0xFF
    return out

def tick(dur=0.008, vol=70, seed=5, bright=0.5):
    """A relay/switch tick: high-passed noise, gone in milliseconds."""
    n = int(RATE * dur)
    out = bytearray(n)
    s = seed
    prev = 0.0
    for i in range(n):
        s = (s * 1103515245 + 12345) & 0x7fffffff
        nz = (((s >> 16) & 0xFF) - 128) / 128.0
        hp = nz - prev * (1.0 - bright)
        prev = nz
        out[i] = int(hp * vol * math.exp(-i / (n * 0.4))) & 0xFF
    return out

def mix(a, b, ga=1.0, gb=1.0):
    """Sum two signed-8-bit buffers (clamped)."""
    n = max(len(a), len(b))
    out = bytearray(n)
    for i in range(n):
        va = (a[i] if a[i] < 128 else a[i] - 256) if i < len(a) else 0
        vb = (b[i] if b[i] < 128 else b[i] - 256) if i < len(b) else 0
        out[i] = max(-127, min(127, int(va * ga + vb * gb))) & 0xFF
    return out

def flutter(buf, hz=22.0, depth=0.4):
    """Amplitude flutter - tape spooling past a head."""
    n = len(buf)
    out = bytearray(n)
    for i in range(n):
        v = buf[i] if buf[i] < 128 else buf[i] - 256
        g = (1.0 - depth) + depth * math.sin(2 * math.pi * hz * i / RATE)
        out[i] = int(v * g) & 0xFF
    return out


def _u8(vals):
    """Quantize a list of signed floats to clamped signed-8-bit bytes."""
    out = bytearray(len(vals))
    for i, v in enumerate(vals):
        out[i] = max(-127, min(127, int(v))) & 0xFF
    return out


def gunshot():
    # doc 10 SFX #19: a full-scale transient crack, a square-law decay tail, and
    # two attenuated echo taps - the street throwing it back.  ~4 KB, and the one
    # sound in the game that is allowed to be frightening.
    dur = 0.55
    n = int(RATE * dur)
    crack = int(RATE * 0.012)
    s = 20250706
    dry = [0.0] * n
    for i in range(n):
        s = (s * 1103515245 + 12345) & 0x7fffffff
        v = (((s >> 16) & 0xFF) - 128) / 128.0
        if i < crack:
            amp = 1.0                          # the crack: full scale
        else:
            k = (i - crack) / (n - crack)
            amp = (1.0 - k) ** 2               # long decaying tail
        dry[i] = v * 120 * amp
    out = list(dry)
    for delay, g in ((int(RATE * 0.11), 0.35), (int(RATE * 0.23), 0.18)):
        for i in range(n - delay):
            out[i + delay] += dry[i] * g       # city-echo taps
    return cat(_u8(out))


def murmur(dur):
    # doc 10 SFX #5: the wire's voice bed - muffled band-limited noise wobbled at
    # a syllable rate, so it reads as talk-through-a-wall, never as hiss.
    n = int(RATE * dur)
    s = 771
    prev = 0.0
    out = [0.0] * n
    for i in range(n):
        s = (s * 1103515245 + 12345) & 0x7fffffff
        v = (((s >> 16) & 0xFF) - 128) / 128.0
        prev = prev * 0.85 + v * 0.15          # one-pole low-pass -> muffled
        wob = 0.5 + 0.5 * math.sin(2 * math.pi * 3.5 * i / RATE)   # ~3.5 Hz
        out[i] = prev * 70 * wob
    return cat(_u8(out))


def build_samples():
    # Order == SfxId in include/audio.h.  The 1968 rule: nothing here is a raw
    # oscillator - every cue is a STRUCK or SWITCHED thing (relay ticks, damped
    # dings with a fading partial, exponential decays), so the van sounds like
    # hardware, not a chiptune.
    return [
        cat(tick(0.006, 85, 7),
            dtone(2400, 0.014, 26, 0.10)),                   # RADIO_CLICK (typebar tap + ring)
        cat(tick(0.010, 95, 3, 0.7), bytes(60),
            tick(0.014, 80, 11, 0.4)),                       # CAMERA_SHUTTER (open/close)
        cat(dtone(660, 0.16, 60, 0.22, h2=0.35),
            dtone(990, 0.22, 55, 0.25, h2=0.35)),            # EVIDENCE_FOUND (vibes ding pair)
        cat(tick(0.005, 60, 3),
            dtone(1400, 0.07, 48, 0.12)),                    # BUG_PLANTED (contact + ping)
        cat(expenv(tone(220, 0.12, 100, 'square'), 0.6),
            expenv(tone(180, 0.12, 100, 'square'), 0.6)),    # ALARM (two-tone buzzer)
        cat(expenv(sweep(300, 700, 0.12), 0.5)),             # SUSPICION_RISE
        cat(expenv(sweep(200, 90, 0.14, 75), 0.5),
            tick(0.018, 55, 5, 0.2)),                        # DOOR_OPEN (swing + latch clack)
        cat(flutter(expenv(noise(0.22, 55, 5), 0.8))),       # TAPE_REWIND (spooling flutter)
        cat(dtone(75, 0.10, 105, 0.20, drop=0.3), bytes(200),
            dtone(70, 0.10, 100, 0.20, drop=0.3)),           # ROOKIE_PANIC (damped thud x2)
        cat(mix(sweep(500, 120, 0.30, 60),
                sweep(530, 127, 0.30, 45))),                 # FAIL_STING (detuned fall)
        cat(dtone(392, 0.16, 70, 0.30, h2=0.4),
            dtone(523, 0.22, 80, 0.30, h2=0.4)),             # SUCCESS_STING (warm dings)
        cat(tick(0.007, 55, 9)),                             # UI_MOVE (relay tick)
        cat(tick(0.006, 60, 11),
            dtone(240, 0.05, 55, 0.20, h2=0.3)),             # UI_SELECT (click + warm thunk)
        cat(tick(0.006, 55, 13),
            dtone(160, 0.06, 50, 0.20)),                     # UI_BACK (click, lower thunk)
        cat(tick(0.008, 40, 15, 0.2),
            dtone(85, 0.05, 60, 0.18, drop=0.3)),            # FOOTSTEP (scuff + heel)
        cat(tick(0.004, 90, 17),
            expenv(sweep(1400, 300, 0.10, 85), 0.5)),        # SPOTTED (snap + falling stab)
        cat(dtone(58, 0.09, 105, 0.30, drop=0.25), bytes(120),
            dtone(50, 0.11, 95, 0.30, drop=0.25)),           # HEARTBEAT (lub-dub, damped)
        cat(dtone(523, 0.08, 75, 0.22, h2=0.4),
            dtone(659, 0.08, 80, 0.22, h2=0.4),
            dtone(784, 0.16, 90, 0.28, h2=0.4)),             # OBJECTIVE (rising vibes motif)
        gunshot(),                                           # GUNSHOT (transient + echo tail)
        cat(env(cat(sweep(260, 110, 0.14, 110),
                    noise(0.05, 55, 21)))),                  # SHOUT (pitched-down grunt)
        cat(env(noise(0.03, 40, 33)), bytes(180),
            env(noise(0.03, 45, 34)), bytes(140),
            env(noise(0.035, 50, 35))),                      # LOCKPICK (dry scrapes, no click)
        cat(dtone(150, 0.06, 100, 0.15, h2=0.5, drop=0.2),
            dtone(95, 0.08, 85, 0.18)),                      # WEDGE (dull wooden knock)
        murmur(0.55),                                        # MURMUR (indistinct voice bed)
        cat(tick(.009, 78, 43), bytes(70), tick(.014, 90, 47),
            mix(sweep(74, 146, .085, 35), noise(.045, 16, 49))),  # ROLL
        cat(expenv(sweep(150, 62, .06, 44)), tick(.016, 85, 51, .3)),  # STOP
        cat(tick(.009, 45, 53), dtone(880, .075, 56, .35, h2=.18),
            dtone(1175, .114, 55, .3, h2=.22)),             # CARRIER
        cat(dtone(740, .10, 76, .45, h2=.3), bytes(220),
            dtone(554, .16, 76, .48, h2=.3)),               # SWEEP
    ]


def write_bank(path, samples):
    count = len(samples)
    table_size = count * 8
    header = bytearray([count & 0xFF, 0])
    pcm = bytearray()
    table = bytearray()
    base = 2 + table_size          # PCM starts after header + table
    for s in samples:
        # ptplayer contract (ptplayer.readme): a one-shot SFX idle-loops on its
        # own FIRST WORD once it has played through.  If that word isn't silent
        # the channel drones a constant tone forever (the "pitido").  Every
        # synthesized sample here starts at full amplitude, so prepend a zero
        # word: the played sound is unchanged (0.25 ms of lead-in at 8 kHz) but
        # the idle loop is now silent.
        s = b"\x00\x00" + s
        off = base + len(pcm)
        table += struct.pack('>IHH', off, len(s), PERIOD)
        pcm += s
    with open(path, 'wb') as f:
        f.write(header)
        f.write(table)
        f.write(pcm)
    return 2 + table_size + len(pcm)


def write_wav_sampler(path, samples):
    """All SFX in SfxId order with 0.3 s gaps - a listenable bank audit."""
    gap = bytes(int(RATE * 0.3))
    pcm = bytearray()
    for s in samples:
        pcm += s + gap
    body = bytearray()
    for b in pcm:
        v = b if b < 128 else b - 256
        body += struct.pack('<h', v * 220)
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 36 + len(body)) + b'WAVE')
        f.write(b'fmt ' + struct.pack('<IHHIIHH', 16, 1, 1, RATE, RATE * 2, 2, 16))
        f.write(b'data' + struct.pack('<I', len(body)) + bytes(body))


def main(argv):
    out = "build/sfx.bank"
    wav = None
    i = 0
    while i < len(argv):
        if argv[i] == "--out":
            out = argv[i + 1]; i += 2
        elif argv[i] == "--wav":
            wav = argv[i + 1]; i += 2
        else:
            i += 1
    import os
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    samples = build_samples()
    n = write_bank(out, samples)
    print(f"wrote {out} ({len(samples)} SFX, {n} bytes)")
    if wav:
        write_wav_sampler(wav, samples)
        print(f"wrote {wav}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
