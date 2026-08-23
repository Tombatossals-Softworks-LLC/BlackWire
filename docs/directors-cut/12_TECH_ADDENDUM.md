# 12 — Technical Addendum

**Document status:** Director's Cut, canonical engineering deltas.
**Relationship to the TDD:** `01_TECHNICAL_DESIGN.md` remains the source of
truth for everything it covers. This addendum ratifies its choices and
specifies only what the Director's Cut adds or changes.

---

## 1. Engine choice — ratified, with the rejections on record

**Decision: C + targeted 68000 assembly (vbcc/vasm/vlink), portable host
build, BWAD streaming, ptplayer.** Unchanged — and now *proven* (the repo
cross-compiles, boots, and the planar renderer is host-verified).

Formally rejected:
- **Scorpion Engine** — superb for platformers/action-adventures; this game
  is 70% bespoke UI (van, Bench, Board) and systems sim. We'd fight the
  engine everywhere it helps others.
- **AMOS / Blitz Basic** — iteration-friendly, but the deterministic
  host-test harness, byte-exact planar verification, and CI winnability
  gates already built here outclass what either could give us; runtime
  performance ceilings and OS-takeover awkwardness are real risks at the
  van's UI density.
- **Pure asm** — 1991 macho, 2026 suicide. The hot paths already are asm
  (blitter, copper, audio glue); the sim's value is portable C.

## 2. New/changed game states

```
GS_BENCH      after GS_VAN result, before GS_CASEBOARD   (doc 06)
GS_CASEBOARD  replaces GS_DEBRIEF as the between-mission hub
              (GS_DEBRIEF survives as the immediate post-op verdict card)
GS_ACTION     unchanged
```

## 3. New modules (respecting the portability rule)

| Module | Portable? | Est. size | Owns |
|--------|:---------:|----------:|------|
| `wire.c` | yes | ~900 lines | channels, tape economy, REC/MARK, quality, transcript scheduler |
| `bench.c` | yes | ~1400 | segments, filters, splice, certify, false-word bookkeeping |
| `caseboard.c` | yes | ~1000 | counts, elements, contradictions, mail, board UI logic |
| `vanheat.c` | yes | ~300 | heat, made-events, hold/relocate, blackout |
| (renderer/audio additions) | Amiga-side | ~600 | VU, reels, waveform blits, murmur swaps |

All four new systems are pure portable C — they join the host test harness
and the deterministic replay format on day one.

## 4. New data structures (byte-packed, big-endian, tool-emitted)

```c
/* Wire channel (16 bytes) */
typedef struct {
    u8  id, kind;         /* kind: BUG, BODY, PHONE_TAP, POLICE       */
    u8  room;             /* anchor room (BODY: actor id)             */
    u8  state;            /* DEAD, LIVE, SWEPT, POWERED_DOWN          */
    u8  quality;          /* 0..255 current signal                    */
    u8  persist;          /* survives mission (campaign channel)      */
    u16 sched_head;       /* index into transcript event list         */
    u8  reserved[8];
} WireChannel;

/* Transcript event (streamed, variable):
   { u16 t_start; u16 t_end; u8 channel; u8 speaker; u8 flags;
     u8 word_count; Word words[]; }
   Word: { u8 flags(CLEAR|REDACT|DAMAGE_TYPE|ELEMENT_REF); u8 elem;
           u8 len; char text[]; }                                    */

/* Bench segment (per mission BWAD 'BNCH' chunk):
   { u8 id; u8 noise_mask; u8 true_order; u8 word_count;
     u8 envelope[32];            // per filter-state via delta table
     BenchWord words[]; }
   BenchWord: { u8 slot; u8 n_candidates; u8 truth_index;
                u8 profile[3];   // slider solution
                char candidates[n][12]; }                            */

/* Count (campaign save, 8 of): { u8 status; u8 elem_ev[3]; u8 flags; } */
```

Tape state, heat, and consequence flags fit in the existing
`GameContext`/campaign records (<300 additional bytes; case code +6 chars).

## 5. Mission format extensions (`.mission` grammar)

```
TAPE_MINUTES: 6
CHANNELS:
  - ch_office   BUG    room_office        # armed by PLANT_BUG
  - ch_phone    TAP    junction_east      # armed by TAP verb
WIRE_SCRIPT:
  - 02:00..03:10 ch_office speakers MALONE,COURIER quality GOOD
      text "the ~fixtures~ move tuesday..."   # ~word~ = redact candidate
  - 04:40 sweep ch_office duration 60
BENCH:
  - segment 1 noise HUM order 1 ...
```

`bwmission.py` gains: wire-script validation (no dead air >30 s post-first-
bug — the doc 02 §2 contract), element-reference checks against the counts
table, Bench-solvability check (every REDACT has ≥1 reachable profile).
The winnability smoke-test extends to: *the required count elements are
capturable on the scripted timeline with the mission's tape allowance*.

## 6. Memory re-budget (chip RAM, worst mission)

| Item | Old | New | Note |
|------|----:|----:|------|
| Existing subtotal (TDD §5.1) | ~292 KB | ~292 KB | unchanged |
| Murmur bank (shared, boot-loaded) | — | 28 KB | 16 samples |
| Wire/Bench UI art + widgets | — | 14 KB | deck, reels, VU, lamps |
| HUM/new SFX | — | 6 KB | |
| **New subtotal** | | **~340 KB** | **~172 KB headroom holds** |

Slow RAM: +~40 KB (new code + transcript/Bench data + counts) → ~335 KB of
512 KB. Comfortable. Disk: transcripts/Bench data ≈ +6–10 KB per mission;
two ADFs still close with margin (ten authored missions replace twelve
generated — net payload similar).

## 7. Performance-risk list (Director's Cut additions only)

| Risk | Level | Mitigation |
|------|:-----:|------------|
| Transcript typing during heavy floor frames | LOW | byte-wise text (exists); 1 line per tick max |
| Murmur swap clicks on Paula | LOW | swap on loop boundary; ptplayer channel discipline |
| Bench waveform redraw | NONE | static state, no sim; 32 column fills |
| Wire scheduler complexity creep | MED | it is a sorted event list, not a sim — enforce in review |
| Two-hands input overwhelming joystick-only players | MED | full menu parity + PATROL tape slack; usability-test at slice |
| Save/case-code growth | LOW | +6 chars, checksum extended |

## 8. Testing workflow (extends the existing harness)

Host: unit tests for tape math, certify/false-word bookkeeping, count
resolution, contradiction table. Deterministic replays now include wire
inputs. Emulator: WinUAE/FS-UAE cycle-exact A500 per commit (exists). Real
hardware: monthly soak on A500/1 MB + one 512 KB-chip-only guard build to
catch chip overallocation early. The Bench gets its own screenshot targets
(`make screenshot-bench`) through the host PNG path.
