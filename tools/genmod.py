#!/usr/bin/env python3
# =============================================================================
# genmod - generate BLACK WIRE's music as valid 4-channel ProTracker .mods.
#
# Two songs from one shared instrument bank:
#
#   --song tension  "bw_tension_01" - the in-mission bed.  Three self-looping
#                   moods (CALM / TENSE / ALARM at song positions 0/1/2) the
#                   engine jumps between via audio_set_intensity().
#   --song menu     "bw_menu_01" - the title/menu bed: a slow noir loop in
#                   D minor.  Brushed ticks, a plucked upright bass, electric
#                   piano chords (arpeggio) and answers (vibrato) over a
#                   detuned pad.  Plays through and wraps (restart 0).
#
# The old bed read as a CONSTANT TONE: every instrument was a single-cycle
# loop (a perpetual organ drone) and CALM was one held note.  This bank is
# built from DECAYING one-shot instruments - a Karplus-Strong plucked bass,
# an e-piano with baked tremolo and decay, a brushed hat - plus two looped
# textures with movement inside the loop (a slow-beating detuned pad, sparse
# vinyl crackle), and the songs are compositions with rests and changes.
#
#   python3 tools/genmod.py --song menu --out build/bw_menu_01.mod \
#       [--wav preview.wav] [--preview wave.png]
#
# The --wav preview renders the pattern data through a small tick-accurate
# mixer (arpeggio/vibrato/volume/speed honoured), so the music can be HEARD
# and judged without an Amiga.
# =============================================================================
import sys, math, struct

# ProTracker period table, finetune 0, C-1..B-3 (36 notes).
PERIODS = [
    856,808,762,720,678,640,604,570,538,508,480,453,   # octave 1
    428,404,381,360,339,320,302,285,269,254,240,226,   # octave 2
    214,202,190,180,170,160,151,143,135,127,120,113,   # octave 3
]
NOTES = {}
_names = ['C','C#','D','D#','E','F','F#','G','G#','A','A#','B']
for _o in range(3):
    for _i, _n in enumerate(_names):
        NOTES[f"{_n}{_o+1}"] = PERIODS[_o * 12 + _i]

OUTRATE = 11025          # preview mix rate
PAULA_CLK = 3546895      # PAL


def s8(v):
    return max(-127, min(127, int(v))) & 0xFF


def _lcg(seed):
    s = [seed & 0x7fffffff]
    def nxt():
        s[0] = (s[0] * 1103515245 + 12345) & 0x7fffffff
        return (s[0] >> 15) & 0x7fff
    return nxt


# --- the instrument bank (signed 8-bit; loop points in WORDS) -----------------
def pluck(nbytes=3000):
    """Karplus-Strong plucked bass: a 64-sample string, so C-1 sounds ~65 Hz."""
    L = 64
    rnd = _lcg(0xBA55)
    ring = [((rnd() & 0xFF) - 128) / 128.0 for _ in range(L)]
    out = bytearray(nbytes)
    for i in range(nbytes):
        v = ring[i % L]
        # damped average with the next tap - the string losing brightness
        ring[i % L] = (ring[i % L] + ring[(i + 1) % L]) * 0.498
        out[i] = s8(v * 118)
    return out, 0, 1                     # one-shot

def epiano(nbytes=4200):
    """E-piano: sine + a fading 2nd partial, exponential decay, 5 Hz tremolo.
    32-sample cycle, so C-2 sounds ~259 Hz."""
    out = bytearray(nbytes)
    F = 1.0 / 32.0                       # cycles per sample
    for i in range(nbytes):
        t = i / 8287.0                   # seconds when played at C-2
        v = (math.sin(2 * math.pi * F * i)
             + 0.35 * math.exp(-t * 7.0) * math.sin(4 * math.pi * F * i + 0.5))
        v *= math.exp(-t * 3.2) * (1.0 + 0.12 * math.sin(2 * math.pi * 5.0 * t))
        out[i] = s8(v * 100)
    return out, 0, 1                     # one-shot

def brush(nbytes=700):
    """Brushed hat: gently high-passed noise, fast decay - kept MELLOW (a
    bright tick at Paula rates reads as a piercing hiss on a real monitor)."""
    rnd = _lcg(0x0B12)
    out = bytearray(nbytes)
    prev = 0.0
    for i in range(nbytes):
        n = ((rnd() & 0xFF) - 128) / 128.0
        hp = n - prev * 0.35             # lose the rumble, keep it soft
        prev = n
        out[i] = s8(hp * 78 * math.exp(-i / (nbytes * 0.35)))
    return out, 0, 1

def kick(nbytes=640):
    out = bytearray(nbytes)
    for i in range(nbytes):
        t = i / nbytes
        f = 120 * (1 - t) + 40
        v = math.sin(2 * math.pi * f * i / 8000) * (1 - t)
        out[i] = s8(v * 120)
    return out, 0, 1

def padbeat(nbytes=2048):
    """Looped pad with MOVEMENT: two detuned partials (32 vs 33 cycles per
    loop) beat slowly against each other instead of freezing into a drone."""
    out = bytearray(nbytes)
    for i in range(nbytes):
        ph = i / nbytes
        v = (math.sin(2 * math.pi * 32 * ph)
             + math.sin(2 * math.pi * 33 * ph) * 0.8
             + math.sin(2 * math.pi * 64 * ph) * 0.15)
        out[i] = s8(v * 52)
    return out, 0, nbytes // 2           # loop whole

def crackle(nbytes=4096):
    """Vinyl room tone: near-silence with sparse decaying ticks, looped."""
    rnd = _lcg(0xC4AC)
    out = bytearray(nbytes)
    level = 0.0
    for i in range(nbytes):
        if (rnd() % 997) == 0:
            level = ((rnd() & 0xFF) - 128) / 96.0
        out[i] = s8(level * 90)
        level *= 0.82
    return out, 0, nbytes // 2

def hiss(nbytes=1024):
    rnd = _lcg(12345 >> 1)
    out = bytearray(nbytes)
    prev = 0
    for i in range(nbytes):
        n = ((rnd() & 0xFF) - 128)
        prev = (prev * 3 + n) // 4       # low-pass to a wash
        out[i] = s8(prev * 0.5)
    return out, 0, nbytes // 2


# sample numbers (1-based in patterns)
S_PLUCK, S_KICK, S_PAD, S_HISS, S_EP, S_BRUSH, S_CRACKLE = 1, 2, 3, 4, 5, 6, 7

def build_instruments():
    pl, plo, pll = pluck()
    kk, kko, kkl = kick()
    pd, pdo, pdl = padbeat()
    hs, hso, hsl = hiss()
    ep, epo, epl = epiano()
    br, bro, brl = brush()
    cr, cro, crl = crackle()
    bank = [
        ("pluckbass", pl, plo, pll, 48),
        ("kick",      kk, kko, kkl, 48),
        ("padbeat",   pd, pdo, pdl, 18),
        ("hiss",      hs, hso, hsl, 12),
        ("epiano",    ep, epo, epl, 40),
        ("brush",     br, bro, brl, 20),
        ("crackle",   cr, cro, crl, 14),
    ]
    # Paula has no "stop": when a one-shot sample (repeat length 1 word) plays
    # through, the channel LOOPS ITS FIRST WORD FOREVER.  If that word isn't
    # silent, every note leaves a constant 2-sample square wave behind it -
    # 3.5-7 kHz of piercing whine on real hardware (the "pitidos").  Force the
    # idle-loop word of every one-shot to zero; 0.25 ms off the attack is
    # inaudible, a silent idle loop is everything.
    for (_name, data, lo, ll, _vol) in bank:
        if ll <= 1:
            data[lo * 2] = 0
            data[lo * 2 + 1] = 0
    return bank


# --- pattern helpers ----------------------------------------------------------
def empty_pattern():
    return [[None, None, None, None] for _ in range(64)]

def put(p, row, ch, sample, note, eff=0, param=0):
    p[row][ch] = (sample, note, eff, param)


# =============================================================================
# THE MENU BED - "bw_menu_01": slow noir in D minor, ~94 BPM (speed 8).
# ch0 plucked bass / ch1 e-piano (arp chords + vibrato answers) /
# ch2 brushed ticks / ch3 the beating pad.  Order 0-3, wraps at the end.
# =============================================================================
ARP_MIN, ARP_MAJ = 0x37, 0x47            # minor / major triad arpeggio

# PITCH CEILING (real-hardware feedback: "piercing beeps").  Nothing melodic
# sits above A2 (~660 Hz through the e-piano's 32-sample cycle), and every
# arpeggio ROOT stays at or below D2 so root+7 semitones never leaves the
# period table (an out-of-range arp is exactly the screech that was heard).
def menu_pattern(bass, voice, padroot, first=False):
    p = empty_pattern()
    for (r, n) in bass:
        put(p, r, 0, S_PLUCK, n)
    for (r, smp, n, eff, param, vol) in voice:
        put(p, r, 1, smp, n, eff, param)
        if vol and p[r + 1][1] is None:
            p[r + 1][1] = (0, None, 0xC, vol)     # settle the note quieter
    for r in (4, 12, 20, 28, 36, 44, 52, 60):     # brushes on 2 and 4
        put(p, r, 2, S_BRUSH, "C2")
    put(p, 30, 2, S_BRUSH, "C2", 0xC, 10)         # ghost tick
    put(p, 0, 3, S_PAD, padroot, 0xC, 14)         # the bed under it all
    if first:
        p[0][3] = (S_PAD, padroot, 0xF, 8)        # speed 8 rides the pad cell
        p[1][3] = (0, None, 0xC, 14)
    return p

def harp(r, notes, vol=26):
    """A rising plucked run - the Defender-of-the-Crown harp gesture, played
    on the Karplus-Strong string.  Three notes, two rows apart."""
    return [(r + i * 2, S_PLUCK, n, 0, 0, vol) for i, n in enumerate(notes)]

def song_menu():
    p0 = menu_pattern(                            # Dm
        [(0,"D1"),(12,"A1"),(16,"D1"),(28,"F1"),(32,"D1"),(44,"A1"),(48,"D1"),(58,"F#1")],
        [(2,S_EP,"D2",0,ARP_MIN,30),(20,S_EP,"F2",4,0x24,26),
         (34,S_EP,"D2",0,ARP_MIN,28)] + harp(50, ("D2","F2","A2")),
        "D2", first=True)
    p1 = menu_pattern(                            # Gm
        [(0,"G1"),(12,"D2"),(16,"G1"),(28,"A#1"),(32,"G1"),(44,"D2"),(48,"G1"),(58,"A1")],
        [(2,S_EP,"G1",0,ARP_MIN,30),(20,S_EP,"A#1",4,0x24,26),
         (34,S_EP,"G1",0,ARP_MIN,28)] + harp(50, ("G1","A#1","D2")),
        "G2")
    p2 = menu_pattern(                            # Bb
        [(0,"A#1"),(12,"F2"),(16,"A#1"),(28,"D2"),(32,"A#1"),(44,"F1"),(48,"G1"),(58,"A1")],
        [(2,S_EP,"A#1",0,ARP_MAJ,30),(20,S_EP,"D2",4,0x24,26),
         (34,S_EP,"A#1",0,ARP_MAJ,28)] + harp(50, ("A#1","D2","F2")),
        "A#2")
    p3 = menu_pattern(                            # A7 turning home to Dm
        [(0,"A1"),(12,"E2"),(16,"A1"),(24,"C#2"),(32,"D2"),(40,"A1"),(48,"D1"),(56,"A1")],
        [(2,S_EP,"A1",0,ARP_MAJ,30),(18,S_EP,"C#2",4,0x24,24),
         (34,S_EP,"A1",0,ARP_MAJ,26)] + harp(48, ("A1","C#2","E2"))
        + [(58,S_EP,"D2",0,0,30)],                # land home on D
        "A2")
    return "bw_menu_01", [p0, p1, p2, p3], [0, 1, 2, 3], 0


# =============================================================================
# THE MISSION BED - "bw_tension_01": three self-looping moods (0/1/2).
# Rebuilt on the decaying instruments: real notes and rests, no drones.
# =============================================================================
def pat_calm():
    p = empty_pattern()
    p[0][3] = (S_CRACKLE, "C2", 0xF, 6)           # room tone + speed 6
    p[1][3] = (0, None, 0xC, 14)
    for (r, n) in ((0,"D1"),(20,"A1"),(32,"D1"),(52,"C1")):
        put(p, r, 0, S_PLUCK, n)
    put(p, 0, 1, S_PAD, "D2", 0xC, 12)            # the bed, barely there
    put(p, 8, 2, S_BRUSH, "C2", 0xC, 12)
    put(p, 40, 2, S_BRUSH, "C2", 0xC, 10)
    put(p, 48, 1, S_EP, "F2", 4, 0x15)            # one worried answer
    p[49][1] = (0, None, 0xC, 18)
    p[63][3] = (0, None, 0xB, 0)                  # hold this mood
    return p

def pat_tense():
    p = empty_pattern()
    p[0][3] = (S_HISS, "C2", 0xF, 5)              # the radio wash + speed 5
    for r in range(0, 64, 8):
        put(p, r, 0, S_PLUCK, "D1" if (r // 8) % 2 == 0 else "F1")
    for r in range(4, 64, 16):
        put(p, r, 2, S_KICK, "C2", 0xC, 32)       # a heartbeat, not a beat
    put(p, 0, 1, S_PAD, "D#2", 0xC, 18)
    put(p, 32, 1, S_EP, "G#1", 0, ARP_MIN)        # the tritone leans in (low)
    p[33][1] = (0, None, 0xC, 22)
    p[63][3] = (0, None, 0xB, 1)                  # hold this mood
    return p

def pat_alarm():
    p = empty_pattern()
    p[0][3] = (S_HISS, "C2", 0xF, 4)              # driving + speed 4
    for r in range(0, 64, 4):
        put(p, r, 0, S_PLUCK, "D1" if r % 16 else "C1")
    for r in range(2, 64, 4):
        put(p, r, 2, S_KICK, "C2")                # relentless
    for r in (0, 16, 32, 48):                     # stabs climbing the alarm
        put(p, r, 1, S_EP, "G1" if r < 32 else "A#1", 0, ARP_MIN)
        p[r + 1][1] = (0, None, 0xC, 34)
    p[63][3] = (0, None, 0xB, 2)                  # hold this mood
    return p

def song_tension():
    return "bw_tension_01", [pat_calm(), pat_tense(), pat_alarm()], [0, 1, 2], 127


# --- MOD encoding --------------------------------------------------------------
def encode_cell(cell):
    if cell is None:
        return bytes(4)
    sample, note, eff, param = cell
    period = NOTES[note] if note else 0
    b0 = (sample & 0xF0) | ((period >> 8) & 0x0F)
    b1 = period & 0xFF
    b2 = ((sample & 0x0F) << 4) | (eff & 0x0F)
    b3 = param & 0xFF
    return bytes([b0, b1, b2, b3])

def write_mod(path, title, instruments, patterns, order, restart):
    out = bytearray()
    out += title.encode("ascii").ljust(20, b"\0")
    for (name, data, lo, ll, vol) in instruments:
        out += name.encode("ascii").ljust(22, b"\0")
        out += struct.pack(">H", len(data) // 2)      # length in words
        out += bytes([0])                             # finetune
        out += bytes([vol])
        out += struct.pack(">H", lo)                  # repeat point (words)
        out += struct.pack(">H", ll)                  # repeat length (words)
    for _ in range(31 - len(instruments)):
        out += b"\0" * 22 + struct.pack(">H", 0) + bytes([0, 0]) + struct.pack(">HH", 0, 1)
    out += bytes([len(order)])                        # song length
    out += bytes([restart])                           # restart position
    out += bytes(list(order) + [0] * (128 - len(order)))
    out += b"M.K."
    for p in patterns:
        for row in p:
            for cell in row:
                out += encode_cell(cell)
    for (name, data, lo, ll, vol) in instruments:
        out += data
    assert out[1080:1084] == b"M.K.", "signature not at offset 1080"
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


# --- tick-accurate preview mixer (arpeggio/vibrato/volume/speed) ---------------
SEMI = 2.0 ** (1.0 / 12.0)

def render_mix(instruments, patterns, order, seconds):
    samples = [(d, lo * 2, ll * 2, vol) for (_, d, lo, ll, vol) in instruments]
    ch = [dict(smp=None, pos=0.0, per=0, vol=0, arp=0, vib=0, vph=0.0)
          for _ in range(4)]
    mix = []
    speed = 6
    tick_len = int(OUTRATE * 0.02)
    for pat_idx in order:
        p = patterns[pat_idx]
        for row in p:
            for c in range(4):
                cell = row[c]
                if not cell:
                    ch[c]['arp'] = 0
                    ch[c]['vib'] = 0
                    continue
                sample, note, eff, param = cell
                if eff == 0xF and 0 < param < 32:
                    speed = param
                if sample and note:
                    st = ch[c]
                    st['smp'] = sample - 1
                    st['pos'] = 0.0
                    st['per'] = NOTES[note]
                    st['vol'] = samples[sample - 1][3]
                    st['vph'] = 0.0
                ch[c]['arp'] = param if (eff == 0x0 and param) else 0
                ch[c]['vib'] = param if eff == 0x4 else 0
                if eff == 0xC:
                    ch[c]['vol'] = min(64, param)
            for tick in range(speed):
                for _ in range(tick_len):
                    acc = 0
                    for c in range(4):
                        st = ch[c]
                        if st['smp'] is None or st['per'] == 0:
                            continue
                        d, lo, ll, _v = samples[st['smp']]
                        ip = int(st['pos'])
                        if ip >= len(d):
                            # Paula never stops a channel: past the end it
                            # repeats the loop region forever (one word for a
                            # one-shot).  Emulate that here so the preview
                            # whines exactly where the real machine would.
                            span = ll if ll > 2 else 2
                            st['pos'] = lo + ((st['pos'] - len(d)) % span)
                            ip = int(st['pos'])
                        per = st['per']
                        if st['arp']:
                            k = tick % 3
                            if k == 1: per /= SEMI ** ((st['arp'] >> 4) & 0xF)
                            elif k == 2: per /= SEMI ** (st['arp'] & 0xF)
                        if st['vib']:
                            depth = (st['vib'] & 0xF) * 0.6
                            st['vph'] += ((st['vib'] >> 4) & 0xF) * 0.003
                            per += math.sin(st['vph'] * 2 * math.pi) * depth
                        v = d[ip] if d[ip] < 128 else d[ip] - 256
                        acc += v * st['vol'] // 64
                        st['pos'] += (PAULA_CLK / per) / OUTRATE
                    mix.append(max(-32000, min(32000, acc * 80)))
                    if len(mix) >= OUTRATE * seconds:
                        return mix
    return mix

def write_wav(path, mix):
    body = b"".join(struct.pack("<h", v) for v in mix)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(body)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, OUTRATE,
                                      OUTRATE * 2, 2, 16))
        f.write(b"data" + struct.pack("<I", len(body)) + body)

def write_wave_png(path, mix):
    import zlib
    Wp, Hp = 900, 160
    img = bytearray([16, 16, 24] * (Wp * Hp))
    def px(x, y, rgb):
        if 0 <= x < Wp and 0 <= y < Hp:
            i = (y * Wp + x) * 3; img[i], img[i+1], img[i+2] = rgb
    for x in range(Wp):
        idx = int(x / Wp * len(mix)) if mix else 0
        v = (mix[idx] if mix else 0) / 32000.0
        yc = Hp // 2 - int(v * (Hp // 2 - 4))
        y0, y1 = sorted((Hp // 2, yc))
        for y in range(y0, y1 + 1):
            px(x, y, (120, 255, 140))
    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xffffffff)
    raw = bytearray()
    for y in range(Hp):
        raw.append(0); raw += img[y * Wp * 3:(y + 1) * Wp * 3]
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", Wp, Hp, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def main(argv):
    out, wav, preview, song = "build/bw_tension_01.mod", None, None, "tension"
    i = 0
    while i < len(argv):
        if argv[i] == "--out":
            out = argv[i + 1]; i += 2
        elif argv[i] == "--wav":
            wav = argv[i + 1]; i += 2
        elif argv[i] == "--preview":
            preview = argv[i + 1]; i += 2
        elif argv[i] == "--song":
            song = argv[i + 1]; i += 2
        else:
            i += 1
    import os
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    instruments = build_instruments()
    title, patterns, order, restart = (song_menu() if song == "menu"
                                       else song_tension())
    n = write_mod(out, title, instruments, patterns, order, restart)
    print(f"wrote {out} ({n} bytes, {len(patterns)} patterns, "
          f"{len(instruments)} instruments, order {order}, restart {restart})")
    if wav or preview:
        secs = 38 if song == "menu" else 24
        mix = render_mix(instruments, patterns, order, secs)
        if wav:
            write_wav(wav, mix)
            print(f"wrote {wav} ({len(mix)/OUTRATE:.1f}s)")
        if preview:
            write_wave_png(preview, mix)
            print(f"wrote preview {preview}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
