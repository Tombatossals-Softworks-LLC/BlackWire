# 06 — The Signature Minigame: THE WIRE BENCH

**Document status:** Director's Cut, canonical. This is the back-of-box
feature.

---

## 1. The ten candidates

Scored on: **Theme** (is it surveillance, not arcade filler), **Tension**,
**Feasibility** (A500/OCS honesty), **Signature** (would people talk about it
in 2026), **Loop-fit** (does it feed evidence/story).

| # | Candidate | Concept | Verdict |
|---|-----------|---------|---------|
| 1 | **The Wire Bench** | Clean, splice, and *certify* surveillance tape; recovered words become court evidence; wrong certifications are false evidence | **WINNER — see below** |
| 2 | Pen-Register Trace | Race a call through mechanical exchange switches before hang-up | Excellent; folded in as the Bench's "trace" variant on TAP channels (M03, M05) |
| 3 | The Darkroom | Develop/enlarge the night's negatives under a chemical timer; choose which frame to blow up | Strong runner-up; shipped as a *lite* beat (one dodge-and-burn choice per photo mission) — full version is AGA stretch |
| 4 | Bug Tuner | Sweep a frequency dial to lock a drifting bug before the sweep team finds it | Good; absorbed into live play (the M05 sweep beat) rather than a separate game |
| 5 | Tail Grid | Follow a car through the Chicago grid on scanner calls only | Good tension, weak hands-on feel; used as a scripted radio set-piece in M05's 2nd objective, not interactive |
| 6 | Shredder Jigsaw | Reassemble shredded memo strips | Feasible but slow and mouse-hungry; the worst of it is "pixel hunting." Cut |
| 7 | Pager Decode | Crack numeric pager codes against a captured code sheet | Cute, thin; becomes Bench flavor content (a code sheet is an evidence item that auto-annotates transcripts) |
| 8 | Voice-Stress Needle | Interrogation: watch the needle, choose press/ease | Kept as a *scripted* 3-use beat (M04 pat-down, two debrief interrogations) — not a repeatable system (see doc 13 cuts) |
| 9 | Scanner Surf | Hop police channels under time pressure to keep a picture of a pursuit | Folded into hot extractions (police channel becomes CH-0 during alarms) |
| 10 | Testimony Cross | Find the lie between contradictory statements on the case board | Becomes the Case Board's "contradiction" mechanic (doc 07), not a minigame |

The pattern in the verdicts is deliberate: **one** deep signature minigame,
with the best rejected ideas absorbed as beats inside it or inside live play.
Ten shallow minigames is a compilation tape; one deep one is an identity.

---

## 2. THE WIRE BENCH — full design

### Name & fiction
**The Wire Bench.** The device is the **Meridian 5-40** — a government-issue
reel-to-reel analysis deck: two reels, a jeweled VU meter, three filter
sliders, a splice block, and a typewriter carriage that prints the certified
transcript line by line. It is the single most rendered object in the game
after the van. The manual gets a two-page fake hardware spec for it (period
manuals did this; players loved it).

### When it appears
After every operation (the night's reels), before the Case Board. Sessions are
3–6 segments (~3–5 minutes). Twice, story reels arrive mid-campaign (the 1968
reel in M09 is a *double* session and carries the game's biggest reveal).
The Bench is skippable only on PATROL difficulty (auto-certify at reduced
yield).

### Rules
The night's recordings arrive as a strip of **segments**. Each segment has:
- a **transcript** with words either CLEAR, REDACTED (`██████`), or DAMAGED
  (three noise types: **HUM** 60 Hz mains, **HISS** broadband, **BLEED** a
  second voice on top);
- a **waveform band** drawn above the text (the visual puzzle surface);
- optionally a **splice fault** (segments out of order — reel wound wrong,
  or deliberately pre-cut by the Firm on captured reels).

The player's tools:
| Tool | Effect |
|------|--------|
| **Filter sliders ×3** (LOW-CUT / BAND / HI-CUT) | Each noise type yields to a different slider *setting profile*; sliders visibly reshape the waveform and audibly reshape the playback loop. Correct profile → REDACTED words resolve to candidates. |
| **PLAY / SCRUB** | Plays the segment's murmur audio through the current filter; scrubbing changes Paula period (the pitch bends — pure hardware, pure joy). |
| **SPLICE** | Reorder segments on the block. Context clues (clock references in the text, VU continuity) tell you the true order. Wrong order = wrong meaning ("pay him" / "don't. Pay him" — the game's favorite trick). |
| **CERTIFY** | Stamp a resolved word into the official transcript. The typewriter prints it. **This is testimony.** |

The core bite: a resolved word is shown as 1–3 **candidates** with a
confidence tell (how well the waveform settled). Certifying the right word
builds counts. Certifying a *wrong* word creates **FALSE evidence** — it looks
identical on the Case Board until the defense finds it (probabilistic per
verdict roll, guaranteed on story-critical words) — and a defense-caught false
word poisons the whole count and raises legal_heat *retroactively*.
Leaving it uncertified is always legal — and always weaker. Greed vs. rigor,
every single word.

### Controls
Joystick: move between segments/sliders/words; fire: engage. Keyboard: `1-3`
grab sliders, `←→` nudge, `SPACE` play/pause, `,`/`.` scrub, `S` splice mode,
`C` certify, `ESC` leave word uncertified. Mouse optional (drag sliders —
lovely, never required).

### Visual presentation
A 32-colour static-screen state (no scrolling, no BOBs — the 5-bitplane
budget is free here): the Meridian deck face-on, reels turning (3-frame
rotation), the waveform band as a 240×24 blitter-drawn envelope (32 columns
of amplitude, redrawn only on filter change), the VU needle (7 positions,
pre-shifted), transcript in the 8×8 font with REDACTED blocks as solid
index-9 amber bars, and the typewriter line printing character by character
with the existing teletype effect. Copper does a slow phosphor "breathe" on
the amber. It should look like a machine you could bruise your knuckles on.

### Audio presentation
This is where the A500 shows off. The murmur technique: **speech-shaped
nonsense loops** (4 base loops × 4 filter states = 16 short 8-bit samples,
~28 KB chip, generated offline by filtering real gibberish recordings).
Filter sliders crossfade between filter-state samples (instant swap on Paula
— no CPU mixing) and bend period slightly; HUM adds a 50 Hz-ish drone on a
second channel; scrubbing pitch-bends. The moment a word resolves, the murmur
dips and a **single clear stinger** plays. Players will *swear* they heard
the word. They heard three sine blips and their own imagination — which is
the entire theme of the game, delivered by Paula.

### Difficulty curve
- M01: 3 segments, one noise type, no false candidates (guided).
- Act I: single noise types, generous waveform tells.
- Act II: mixed noise (HUM+HISS on one segment), BLEED introduces two-voice
  separation (band slider isolates one voice per pass — play it twice),
  splice faults, first deliberate decoys (the Firm salts a captured reel).
- Act III: the 1968 reel (long, degraded, emotionally loaded — deliberately
  *easier* mechanically so the reveal breathes); M10's Vale sentence: one
  segment, one word that matters, three candidates, no retry.
- A per-session **deadline** only when the story sets one (Carini's warrant
  clock in M06/M10) — otherwise untimed but tape-bounded. Pressure from
  stakes, not stopwatches.

### Failure consequences
No fail state — only yield. Uncertified words stay redacted (weak counts);
false certifications detonate later (the game's longest fuse); mangled
splices can *invert meaning* and send the player chasing a wrong theory
(recoverable — the Case Board contradiction mechanic flags it when two
elements disagree).

### Evidence & story ties
Every certified word maps to count elements (WHO/ACT/CORROBORATION — doc 07).
The M07 leak twist arrives *through* the Bench (a phrase you certified appears
in enemy chatter). The M09 Sloan reveal is played, not shown. The M10 ending
gate is one certification. The minigame is not attached to the story; it *is*
the story's delivery mechanism.

### Technical feasibility & implementation
- **State:** its own `GS_BENCH` (like GS_DEBRIEF, no sim running). All CPU
  free for UI.
- **Waveform:** precomputed 32-column envelope per (segment × filter-state),
  bytes in the mission BWAD (`BNCH` chunk ≈ 2–4 KB/mission). Drawing = 32
  short vertical blitter fills. Nothing is synthesized at runtime.
- **Word resolution:** table-driven — each redacted slot stores candidate
  strings + the slider profile that resolves it. Pure data.
- **Audio:** sample swap + period changes on Paula. Zero mixing.
- **Cost:** ~12 KB screen art + ~28 KB samples (shared across all missions,
  loaded once) + 2–4 KB data per mission + one new module (`bench.c`,
  est. <1500 lines). Comfortably inside existing headroom (doc 12).
- **Why it feels spectacular anyway:** reels that turn, a needle that dances
  to the audio you're actually hearing, pitch-bending scrub, words surfacing
  out of noise, and a typewriter printing your name onto testimony. Every one
  of those is cheap. Together they are a machine with a soul — the most
  Amiga sentence in this whole design.

### Back-of-box line
> **Work the Wire Bench.** Clean the night's reels, splice the truth back
> together, and certify the words that go to court. Certify wrong, and you've
> manufactured evidence — and somebody will find it.
