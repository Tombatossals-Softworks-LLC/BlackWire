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

def synbass(nbytes=3200):
    """80s synth bass: a soft-clipped saw + sine fundamental, 32-sample cycle,
    with a baked filter sweep (the 2nd partial dies first) and a long decay.
    The DX/Juno colour under the blues walk - C-1 sounds ~110 Hz."""
    out = bytearray(nbytes)
    L = 32.0
    for i in range(nbytes):
        t = i / 4655.0                   # seconds when played around D-1
        ph = (i % 32) / L
        saw = 2.0 * ph - 1.0
        v = (0.55 * saw * math.exp(-t * 2.2)          # buzzy edge, swept away
             + 0.75 * math.sin(2 * math.pi * ph)       # round fundamental
             + 0.20 * math.sin(4 * math.pi * ph) * math.exp(-t * 5.0))
        v = max(-1.0, min(1.0, v)) * math.exp(-t * 1.7)
        out[i] = s8(v * 112)
    return out, 0, 1                     # one-shot

def snare(nbytes=900):
    """Drum-machine snare: a 185 Hz body knock under high-passed noise,
    both decaying fast - the dry 80s backbeat, kept soft-edged for Paula."""
    rnd = _lcg(0x5A2E)
    out = bytearray(nbytes)
    prev = 0.0
    for i in range(nbytes):
        t = i / 8000.0
        n = ((rnd() & 0xFF) - 128) / 128.0
        hp = (n - prev * 0.55) * math.exp(-i / (nbytes * 0.30))
        prev = n
        body = math.sin(2 * math.pi * 185 * t) * math.exp(-t * 55.0)
        out[i] = s8((hp * 0.62 + body * 0.6) * 108)
    return out, 0, 1                     # one-shot

def squarelead(nbytes=4400):
    """80s square lead for the blues licks: 45% duty pulse, a late baked
    vibrato, medium decay.  32-sample cycle; capped at A2 by the songs."""
    out = bytearray(nbytes)
    for i in range(nbytes):
        t = i / 8287.0                   # seconds when played at C-2
        ph = (i % 32) / 32.0
        duty = 0.45 + 0.03 * math.sin(2 * math.pi * 0.7 * t)
        sq = 1.0 if ph < duty else -1.0
        vib = 1.0 + 0.010 * math.sin(2 * math.pi * 5.5 * t) * min(1.0, t * 2.5)
        v = sq * math.exp(-t * 2.6) * vib
        # one soft-clip pass rounds the corners Paula would otherwise spit
        v = math.tanh(v * 1.4) / math.tanh(1.4)
        out[i] = s8(v * 96)
    return out, 0, 1                     # one-shot


# sample numbers (1-based in patterns)
S_PLUCK, S_KICK, S_PAD, S_HISS, S_EP, S_BRUSH, S_CRACKLE = 1, 2, 3, 4, 5, 6, 7
S_SYNBASS, S_SNARE, S_LEAD = 8, 9, 10

def build_instruments():
    pl, plo, pll = pluck()
    kk, kko, kkl = kick()
    pd, pdo, pdl = padbeat()
    hs, hso, hsl = hiss()
    ep, epo, epl = epiano()
    br, bro, brl = brush()
    cr, cro, crl = crackle()
    sb, sbo, sbl = synbass()
    sn, sno, snl = snare()
    ld, ldo, ldl = squarelead()
    bank = [
        ("pluckbass", pl, plo, pll, 48),
        ("kick",      kk, kko, kkl, 48),
        ("padbeat",   pd, pdo, pdl, 18),
        ("hiss",      hs, hso, hsl, 12),
        ("epiano",    ep, epo, epl, 40),
        ("brush",     br, bro, brl, 20),
        ("crackle",   cr, cro, crl, 14),
        ("synbass",   sb, sbo, sbl, 52),
        ("snare",     sn, sno, snl, 40),
        ("squarelead",ld, ldo, ldl, 36),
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
# THE MENU BED - "bw_menu_01": a slow CHICAGO MINOR-BLUES over an 80s drum
# machine, ~94 BPM (speed 8).  16 rows to the bar, 4 bars to the pattern,
# 4 patterns = a 12-bar minor blues in D plus a turnaround tag.  The shuffle
# lives in the row grid: every off-beat sits at beat+3 of 4 (a triplet 8th),
# which is the whole difference between a metronome and a blues.
#   ch0 synth bass (the 80s timbre walking a 60s line)
#   ch1 e-piano 7th-chord comps pushed off the one + answers
#   ch2 the drum machine: kick 1&3, snare 2&4, swung brush-hats
#   ch3 pad root under each pattern + square-lead blues licks
# =============================================================================
ARP_MIN, ARP_MAJ = 0x37, 0x47            # minor / major triad arpeggio
ARP_M7, ARP_D7 = 0x3A, 0x4A              # m7 (+3,+10) / dom7 (+4,+10) colour

# PITCH CEILING (real-hardware feedback: "piercing beeps").  Nothing melodic
# sits above A2 (~660 Hz through a 32-sample cycle), and every arpeggio ROOT
# stays low enough that root+10 semitones never leaves the period table (an
# out-of-range arp is exactly the screech that was heard).
def drum_bar(p, base, quiet=False):
    """One bar of the machine on ch2: kick on 1 & 3, snare on 2 & 4, and the
    ride ticks SWUNG - beat+3 of 4 rows is the triplet 'and'."""
    kv, sv, hv = (24, 20, 10) if quiet else (34, 26, 14)
    put(p, base + 0, 2, S_KICK,  "C2", 0xC, kv)
    put(p, base + 4, 2, S_SNARE, "C2", 0xC, sv)
    put(p, base + 8, 2, S_KICK,  "C2", 0xC, kv)
    put(p, base + 12, 2, S_SNARE, "C2", 0xC, sv)
    for off in (3, 7, 11, 15):
        put(p, base + off, 2, S_BRUSH, "C2", 0xC, hv)

def menu_pattern(bass, voice, licks, padroot, first=False, quiet_drums=False):
    p = empty_pattern()
    for (r, n) in bass:                           # ch0: the walking synth bass
        put(p, r, 0, S_SYNBASS, n)
    for (r, smp, n, eff, param, vol) in voice:    # ch1: e-piano comps/answers
        put(p, r, 1, smp, n, eff, param)
        if vol and p[r + 1][1] is None:
            p[r + 1][1] = (0, None, 0xC, vol)     # settle the note quieter
    for bar in range(4):                          # ch2: the machine
        drum_bar(p, bar * 16, quiet=quiet_drums)
    put(p, 0, 3, S_PAD, padroot, 0xC, 13)         # ch3: bed, then the licks
    for (r, n, vol) in licks:
        put(p, r, 3, S_LEAD, n, 0xC, vol)
    if licks:                                     # the bed breathes back in
        back = min(56, max(r for (r, _n, _v) in licks) + 8)
        if p[back][3] is None:
            put(p, back, 3, S_PAD, padroot, 0xC, 11)
    if first:
        p[0][3] = (S_PAD, padroot, 0xF, 8)        # speed 8 rides the pad cell
        p[1][3] = (0, None, 0xC, 13)
    return p

def walk(root4):
    """A walking blues bass bar: quarters on the beats, and a swung triplet
    pickup into the next bar on beat4+3."""
    (a, b, c, d), pickup = root4
    bar = [(0, a), (4, b), (8, c), (12, d)]
    if pickup:
        bar.append((15, pickup))
    return bar

def bars(*bs):
    out = []
    for i, b in enumerate(bs):
        out += [(r + i * 16, n) for (r, n) in b]
    return out

def song_menu():
    # D minor blues: Dm7 | Dm7 | Dm7 | Dm7 / Gm7 | Gm7 | Dm7 | Dm7 /
    #                A7 | Gm7 | Dm7 | A7-turn / tag
    DmA = walk((("D1", "F1", "A1", "C2"), None))
    DmB = walk((("D2", "C2", "A1", "F1"), "D1"))
    GmA = walk((("G1", "A#1", "D2", "F1"), None))
    A7A = walk((("A1", "C#2", "E2", "G1"), None))
    p0 = menu_pattern(                            # four bars of home
        bars(DmA, DmB, DmA, walk((("D1", "F1", "G1", "G#1"), "A1"))),
        [(2, S_EP, "D2", 0, ARP_M7, 28), (34, S_EP, "D2", 0, ARP_M7, 26),
         (52, S_EP, "F2", 4, 0x24, 24)],
        [(18, "D2", 26), (21, "F2", 24), (23, "G2", 26), (26, "A2", 22)],
        "D2", first=True)                         # a rising blues lick, swung
    p1 = menu_pattern(                            # up to the iv and back
        bars(GmA, walk((("G2", "F2", "D2", "A#1"), "G1")), DmA, DmB),
        [(2, S_EP, "G1", 0, ARP_M7, 28), (34, S_EP, "D2", 0, ARP_M7, 26),
         (20, S_EP, "A#1", 4, 0x24, 24)],
        [(50, "C2", 26), (53, "A1", 24), (55, "G1", 22)],
        "G2")                                     # the answer walks down
    p2 = menu_pattern(                            # the V bar, and turn it
        bars(A7A, GmA, DmA, walk((("A1", "G1", "F1", "E1"), None))),
        [(2, S_EP, "A1", 0, ARP_D7, 30), (18, S_EP, "G1", 0, ARP_M7, 26),
         (34, S_EP, "D2", 0, ARP_M7, 26), (50, S_EP, "A1", 0, ARP_D7, 28)],
        [(18, "G#1", 22), (20, "A1", 26)],        # the flat-five leans in
        "A2")
    p3 = menu_pattern(                            # tag: home + the turnaround
        bars(DmA, walk((("D1", "F1", "A1", "C2"), "D2")),
             walk((("D2", "C2", "A#1", "A1"), None)),   # the walk-down
             walk((("D1", "A1", "D1", "A1"), None))),
        [(2, S_EP, "D2", 0, ARP_M7, 28), (34, S_EP, "A1", 0, ARP_D7, 26),
         (58, S_EP, "D2", 0, 0, 30)],             # land home on D
        [(32, "D2", 26), (35, "C2", 24), (37, "A#1", 24), (40, "A1", 26)],
        "D2", quiet_drums=True)                   # breathe before the wrap
    return "bw_menu_01", [p0, p1, p2, p3], [0, 1, 2, 3], 0


# =============================================================================
# THE MISSION BED - "bw_tension_01": three self-looping moods (0/1/2), now
# on the blues-electro palette.  CALM is a smoky minor-blues room; TENSE puts
# the 80s ostinato under the heartbeat; ALARM is a driving machine backbeat
# with square-lead stabs climbing the D blues scale.
# =============================================================================
def pat_calm():
    p = empty_pattern()
    p[0][3] = (S_CRACKLE, "C2", 0xF, 6)           # room tone + speed 6
    p[1][3] = (0, None, 0xC, 14)
    for (r, n) in ((0,"D1"),(20,"F1"),(32,"A1"),(52,"C1")):
        put(p, r, 0, S_PLUCK, n)                  # a Dm7 walk, upright, dry
    put(p, 0, 1, S_PAD, "D2", 0xC, 12)            # the bed, barely there
    put(p, 8, 2, S_BRUSH, "C2", 0xC, 12)
    put(p, 11, 2, S_BRUSH, "C2", 0xC, 7)          # swung ghost: the shuffle
    put(p, 40, 2, S_BRUSH, "C2", 0xC, 10)
    put(p, 24, 2, S_EP, "G#1", 0xC, 12)           # the flat five, far away...
    put(p, 26, 2, S_EP, "A1", 0xC, 10)            # ...resolving, uneasy
    put(p, 48, 1, S_EP, "F2", 4, 0x15)            # one worried answer
    p[49][1] = (0, None, 0xC, 18)
    p[63][3] = (0, None, 0xB, 0)                  # hold this mood
    return p

def pat_tense():
    p = empty_pattern()
    p[0][3] = (S_HISS, "C2", 0xF, 5)              # the radio wash + speed 5
    for i, r in enumerate(range(0, 64, 8)):       # the 80s ostinato, walking
        put(p, r, 0, S_SYNBASS, ("D1","D1","F1","D1","D1","C1","F1","G1")[i])
        if i % 2 == 0:
            put(p, r + 5, 0, S_SYNBASS,           # swung ghost push
                ("D1","F1","D1","F1")[i // 2], 0xC, 16)
    for r in range(4, 64, 16):
        put(p, r, 2, S_KICK, "C2", 0xC, 32)       # a heartbeat, not a beat
    for r in (12, 44):
        put(p, r, 2, S_SNARE, "C2", 0xC, 12)      # a rim from the next room
    for r in (9, 25, 41, 57):
        put(p, r, 2, S_BRUSH, "C2", 0xC, 9)       # swung ticks
    put(p, 0, 1, S_PAD, "D#2", 0xC, 18)
    put(p, 32, 1, S_EP, "G#1", 0, ARP_MIN)        # the tritone leans in (low)
    p[33][1] = (0, None, 0xC, 22)
    p[63][3] = (0, None, 0xB, 1)                  # hold this mood
    return p

def pat_alarm():
    p = empty_pattern()
    p[0][3] = (S_HISS, "C2", 0xF, 4)              # driving + speed 4
    runs = ("D1","D1","C1","D1","F1","F1","D1","C1",
            "D1","D1","C1","D1","G1","F1","D1","C1")
    for i, r in enumerate(range(0, 64, 4)):
        put(p, r, 0, S_SYNBASS, runs[i])          # the machine bass, running
    for r in range(0, 64, 8):
        put(p, r, 2, S_KICK, "C2")                # four on the floor...
        put(p, r + 4, 2, S_SNARE, "C2", 0xC, 34)  # ...with the backbeat
    for i, r in enumerate((0, 16, 32, 48)):       # stabs climbing the blues
        put(p, r, 1, S_LEAD, ("G1","A#1","C2","D2")[i], 0, ARP_M7)
        p[r + 1][1] = (0, None, 0xC, 32)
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
