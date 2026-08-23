# 09 — Art Bible

**Document status:** Director's Cut, canonical for all art production.
**Baseline:** the existing 16-colour palette and dithering policy
(`04_ASSETS.md` §1) are **ratified** — they are correct and stay. This bible
adds direction, motifs, the two new screens, and the full asset lists.

---

## 1. The one-line art direction

**Equipment, weather, and paper.** Every frame of this game must read as one
of those three. If a screen is not a machine, a night street, or a document,
it is off-brand.

## 2. Palette

- **In-game 16** (kept verbatim): cold concrete ramp, dual phosphor ramps
  (green CRT / amber phosphor), one alarm red pair, hot white. See
  `04_ASSETS.md` §1 — unchanged, now with usage law:
  - **The one-red rule:** at most one red-lit element per frame (alarm bar,
    REC lamp during warnings, blood). Red is a siren, not a paint.
  - **Phosphor discipline:** green = things seen by machines (camera feed,
    radar, map markers); amber = things heard or read (wire panel, paper,
    transcripts). The player's eye learns the taxonomy without being told.
- **Static 32** (kept): night blues, sodium oranges, skin, manila. Additions
  for new screens: 2 walnut/bakelite tones (the Meridian deck), 1 cork, 1
  green-ink (Carini's notes).

## 3. Motifs (the visual signature, enforced in review)

1. **Verticals:** L-pillars, rain, window slats, hanging wires. Chicago
   presses down from above in every static screen.
2. **Wet reflection:** every exterior gets a sodium smear on asphalt (the
   title screen already nails this — that's the standard).
3. **The wire itself:** a black cable appears somewhere in every static
   screen — under the logo, along a ceiling, across a courtroom floor. The
   defeat screen's severed wire is the payoff of a motif the player has
   been living with all game.
4. **Corruption is rendered as comfort:** the Firm's spaces are *warmer*
   than the law's — walnut, brass, carpet (office_a set extends with 12
   "executive" tiles). The van is cold blues and phosphor. The player
   should feel the temperature of money.
5. **Faces at 32×32** (in-game, existing pipeline) carry state; **64×48
   portraits** (static screens) carry story. Nobody smiles with teeth.

## 4. Screens inventory

| Screen | Planes | Status |
|--------|:-----:|--------|
| Title (skyline, wire, rain, spark) | 5 | exists — keep; retitle text only |
| Controls card / attract | 4 | exists — keep |
| Case code card | 4 | exists — extend 6 chars |
| Briefing dossier | 5 | exists — add portrait slot + tape/channel plan block |
| **Van V2** | 4 | rework MON-2/3/4 chrome (doc 02 §5) |
| **Wire Bench** | 5 | NEW — the Meridian deck (doc 06) |
| **Case Board** | 5 | NEW — cork/steel, index cards, red thread (doc 07 §6) |
| Debrief verdict | 5 | exists — re-skin to clerk's-report layout |
| Epilogue / defeat | 5 | exist — keep; three ending variants added |

## 5. Asset lists (deltas over existing `04_ASSETS.md`)

**Tiles:** industrial_a (exists) · office_a (exists) + 12 executive tiles ·
NEW sets: `club_a` (social club: felt, bar, jukebox, party debris ≈ 40 new +
reuse), `packing_a` (kill floor, hooks, freezer, steam ≈ 48), `hotel_a`
(ballroom parquet, service corridor ≈ 40), `court_a` (cage shelving,
tunnels ≈ 32, reuses office). Budget: ≤128 tiles/16 KB per mission — holds.

**BOBs:** existing bank (rookie, guards, suspect, corrupt cops, civilians)
+ waiter/staff variant (M08), DEACON (distinct silhouette: hat), box-carry
rookie cycle (M09), party civilians ×2. All 16×16, existing pipeline.

**Portraits (32×32 in-game):** SPARROW ×6 states (exists) + wounded variant;
Wren ×4. **Portraits (64×48 static):** Sloan, DEACON, Adler, Carini, Muran,
Roan, Malec, Scafidi, Vale (kept in shadow until M10 — two versions), Stan
Wróbel, Wren. Total 12 — the AGA version doubles states, not faces.

**UI art:** Meridian deck face (≈ 200×140, 5 pl), reel rotation ×3 frames,
VU needle ×7, sliders, typewriter carriage; case board chrome, index card,
thread sprites; van V2 chrome deltas; REC lamp, tape counter digits ×10.

**Fonts:** existing 8×8 (kept) + a 5×7 "typewriter" variant for transcripts
(same renderer, second glyph set, 1.5 KB).

## 6. How corruption is visualized (the answer to the brief's question)

Not by gargoyles — by **paperwork and warmth**. The Board's clean index
cards vs. the Firm's walnut rooms; Carini's green ink vs. Vale's unsigned
everything. The most corrupt object in the game, the 1968 reel, is drawn as
the most ordinary: a dusty box with a county sticker. Evil that files
correctly.

## 7. Production notes

All new art flows through the existing generator-then-hand-polish pipeline
(`gentiles.py` / `gensprites.py` / `genportrait.py` scaffolds, artist
replaces). The host PNG renderer remains the review tool: every asset is
reviewed *in the van composition*, never in isolation. Review checklist:
one-red rule · phosphor taxonomy · wire motif present · reads at arm's
length on a 1084 monitor (test: 50% scale squint).
