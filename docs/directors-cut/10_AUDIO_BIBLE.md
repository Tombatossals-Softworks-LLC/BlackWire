# 10 — Audio Bible

**Document status:** Director's Cut, canonical for all audio production.
**Baseline ratified:** ptplayer, 31-instrument ProTracker MODs, per-mission
BWAD banks, dynamic pattern-jump intensity, ≤90 KB MOD cap — all kept.

---

## 1. The one-line audio direction

**The city is the orchestra; the wire is the soloist; silence is the
conductor.** The soundtrack's job is to make the player *lean toward the
speaker* — never to fill space.

## 2. Channel doctrine (Paula, 4 channels)

| Situation | Ch 0 | Ch 1 | Ch 2 | Ch 3 |
|-----------|------|------|------|------|
| Van, no live wire | music bass | music perc/pad | music lead (sparse) | SFX |
| **Wire monitored** | music bass | music perc (thinned pattern) | **wire audio (murmur bank)** | SFX |
| **Wire monitored, quality focus** ("lean in") | room-tone loop only | *silent* | wire audio | SFX |
| Alarm/pursuit | music (ALARM pattern) ×2 ch | | SFX | SFX overflow (steal) |
| Wire Bench | murmur/scrub | HUM drone (when present) | UI/typewriter | stinger |
| Relocation blackout | van engine idle loop | SPARROW breathing | — | SFX |

The mission MODs are **authored for decimation**: every track's channel 1–2
patterns must sound intentional when channel 2 is stolen by the wire.
(Composer contract — test each MOD in all three states.)

## 3. The silence policy (the most important rule)

- When the monitored channel's quality is high and speech is printing:
  **music exits** (2-bar fade via volume commands, then pattern-hold on a
  near-silent room-tone pattern). The typing, the VU, the murmur, and the
  reels are the soundtrack. Music re-enters on danger or on REC-stop.
- Panic, the M09 Bench reveal, and the M10 quiet rooms are scored with
  *nothing* — room tone and one sample each (heartbeat / reel hiss / carpet
  silence). If a moment is the game's biggest, the music's job is to leave.

## 4. Twelve track concepts (ProTracker, ≤90 KB each)

| # | Title | Where | Sketch |
|---|-------|-------|--------|
| 1 | *Black Wire Theme* | title | slow 2-note bass under a lonely detuned lead; the spark's arpeggio flourish once per loop; rain-noise sample as percussion |
| 2 | *Fourth Floor* | case board / briefing | fluorescent hum pad, typewriter-tick percussion, patient minor 9ths |
| 3 | *Cermak* | M01 | the teaching groove: muted bass, brushed hats, 92 BPM; CALM/TENSE/ALARM patterns (exists as `bw_tension_01` — retitle, refine) |
| 4 | *Taylor Street* | M02 | a jukebox heard through a wall: filtered oldie fragment (original composition), bass on the beat, menace in the rests |
| 5 | *Dead Records* | M03 | ticking clocks, sub-bass swells, one music-box note every 8 bars |
| 6 | *Local 617* | M04 | industrial 6/8, chain-hoist percussion, DEACON's motif (a 4-note gospel-tinged phrase) introduced |
| 7 | *The Table* | M05 | four voices taking turns over one ostinato — the summit as arrangement |
| 8 | *Green Ink* | M06 / Carini scenes | sparse piano-sample dyads, courthouse reverb faked with a quiet delayed copy |
| 9 | *Kill Floor* | M07 | the loudest track: compressor-rhythm, metal hits, SPARROW's panic motif fragmenting the lead |
| 10 | *Marble & Brass* | M08 | a corrupted waltz — ballroom elegance with the bass a half-step wrong |
| 11 | *1968* | M09 Bench reveal underscore (post-reveal only) | DEACON's motif slowed to a dirge on a warbling "old tape" lead (period-bent sample) |
| 12 | *The Quiet Rooms / Verdicts* | M10 + ending suite | near-ambient tension for the op; three ending variations — A: the theme resolved but hollow (major, too slow); B: the theme on fire (double-time, degrading); C: the theme *comfortable* (lounge voicing — the most sinister mix) |

Motif discipline: the Black Wire theme, DEACON's phrase, and SPARROW's panic
motif are the only three melodies; everything is built from them. On 4
channels, economy *is* identity.

## 5. Thirty SFX concepts (8-bit PCM, ≤8 kHz, target ≤2 KB each unless noted)

Existing bank kept (radio click, shutter, evidence, bug planted, alarm,
suspicion, door, rewind, panic, fail/success stings, UI blips, heartbeat,
objective stinger). Additions to complete the 30:

| # | SFX | Notes |
|---|-----|-------|
| 1 | REC engage/disengage | two-part clunk; the game's most-heard sound — make it *satisfying* |
| 2 | tape counter tick | soft mechanical, every 10 s of tape |
| 3 | reel swap (threading) | 20 s scripted sequence of 3 samples |
| 4 | tape-out flap | the end-of-reel slap — the worst sound in the game by design |
| 5 | murmur loops ×4 filter states | ~28 KB total, shared bank (doc 06) |
| 6 | HUM drone | loopable 50 Hz-ish, 512 B |
| 7 | word-resolve stinger | 3 rising sine blips |
| 8 | typewriter strike / carriage return | Bench + ticker |
| 9 | splice block clack | |
| 10 | VU needle pin | tiny tick on peaks |
| 11 | channel switch | relay click + static burst |
| 12 | sweep-detector chirp | M05 danger signature |
| 13 | van engine idle loop | blackout bed, 1.5 KB loop |
| 14 | van door slide | relocation start |
| 15 | SPARROW breathing loop | blackout / high stress, 2 KB |
| 16 | lock picking (3-stage) | tension → click → give |
| 17 | wedge kick | door held |
| 18 | glass break | rare, catastrophic register |
| 19 | gunshot | 4 KB exception — must be *frightening*: full-scale transient + long city-echo tail |
| 20 | shout/warning | pitched-down vocal grunt, pre-gunfire cue |
| 21 | body fall | dull, no drama |
| 22 | freezer door boom | M07 |
| 23 | kill-floor compressor loop | M07 ambient mask, 2 KB |
| 24 | crowd murmur loop | M02/M08 bed, 2 KB |
| 25 | ballroom string sting | M08 diegetic beat |
| 26 | phone ring (period bell) | events + Sloan's M09 call |
| 27 | pager beep | intel arrivals |
| 28 | L-train pass | exterior beats + title, 3 KB |
| 29 | rain-on-roof loop | van bed, 2 KB |
| 30 | Carini's gavel | verdict screens — one strike, dry |

## 6. Mix rules

- SFX priority classes: CRITICAL (gunshot, alarm, tape-out, REC) always
  play, may steal ch 2; AMBIENT never steals; UI ducks under wire audio.
- Nothing above −3 dB except gunshot and tape-out flap: the two sounds that
  mean *you can't take it back*.
- Every warning has an audio tell **and** a visual tell (deaf-playable and
  a habit the era's best UI already respected).

## 7. AGA/enhanced deltas

Higher-rate murmur bank (11 kHz, more voice-like), 2 extra MODs (side ops),
CD32 red-book option for the title theme only. Core mix untouched — the
silence policy is the identity and it costs nothing.
