# Dave Abellan's BLACK WIRE: The Cicero Tapes

> A surveillance / tactical-infiltration thriller for the Commodore Amiga 500.
> Chicago, 1988. You are the brain in the van. The rookie is your hands in the dark.

**BLACK WIRE** is an original game — a spiritual successor to the late-80s
"rookie agent + surveillance van" concept, rebuilt as a harder, darker, more
tactical infiltration and evidence-management thriller. It is **not** a remake
and contains no copyrighted assets, names, maps, code, or text from any existing
title.

You command a rookie field agent from an unmarked van. You plant bugs,
photograph meetings, collect physical evidence, tail suspects on foot, avoid
detection, protect civilians, and preserve legal chain of custody. You can win
the firefight and still lose the case.

> **📼 The Director's Cut (creative audit & redesign, 2026-07):** a brutal
> full-spectrum audit of this project and a complete redesign proposal —
> retitle to *BLACK WIRE: The Cicero Tapes*, the live-wire/tape economy, the
> Wire Bench signature minigame, a counts-based evidence model, a named rookie,
> a full story bible, and ten authored operations replacing the generated
> campaign — lives in [`docs/directors-cut/`](docs/directors-cut/00_BRUTAL_AUDIT.md).
> Start with [`00_BRUTAL_AUDIT.md`](docs/directors-cut/00_BRUTAL_AUDIT.md); the
> decision summary is [`15_DIRECTORS_CUT_PROPOSAL.md`](docs/directors-cut/15_DIRECTORS_CUT_PROPOSAL.md).

---

## Target platform

| Spec | Value |
|------|-------|
| Machine | Amiga 500 / 500 Plus |
| RAM | 1 MB (512 KB chip + 512 KB slow/trapdoor) |
| Chipset | OCS / ECS |
| Display | PAL 320×256, 16 colours in-game, 32 on title/static screens |
| Audio | 4-channel ProTracker MOD + 8-bit SFX (Paula) |
| Input | Mouse + keyboard (mouse-driven; no joystick) |
| Media | 2× ADF (880 KB each) |
| Verified on | WinUAE / FS-UAE (cycle-exact A500, 1 MB) |

## Build toolchain

Cross-compiled on a modern host with **vbcc + vasm + vlink** (Amiga m68k
target, NDK 3.x includes), packaged to ADF with **amitools (`xdftool`)**, and
tested in **FS-UAE / WinUAE**. See [`docs/01_TECHNICAL_DESIGN.md`](docs/01_TECHNICAL_DESIGN.md#13-build-strategy)
and the [`Makefile`](Makefile).

---

## Repository layout

```
BlackWire/
├── README.md                    This file
├── Makefile                     Cross-build (vbcc) + ADF packaging
├── docs/
│   ├── 01_TECHNICAL_DESIGN.md   Phase 1 — full technical design document
│   ├── 02_ROADMAP.md            Production roadmap & milestones
│   ├── 03_VERTICAL_SLICE.md     Phase 2 — minimal playable slice spec
│   ├── 04_ASSETS.md             Phase 4 — palette, tiles, sprites, audio, fonts
│   ├── 05_MISSION_M01_CERMAK.md Phase 5 — "Warehouse on Cermak" mission
│   └── FILE_FORMATS.md          Binary on-disk format reference
├── include/                     Public headers (one per subsystem)
├── src/                         Phase 3 — C source skeleton (vbcc-compatible)
├── data/
│   ├── maps/                    ASCII map sources (compiled to .MAP)
│   └── missions/                Mission script sources (compiled to .MSN)
└── tools/                       Host-side asset/mission compilers
```

## Reading order

1. **[Technical Design](docs/01_TECHNICAL_DESIGN.md)** — architecture, memory
   budget, data structures, file formats, rendering/audio strategy. *Start here;
   it is the single source of truth for every constant and struct.*
2. **[Roadmap](docs/02_ROADMAP.md)** — phased production plan and milestones.
3. **[Vertical Slice](docs/03_VERTICAL_SLICE.md)** — the first playable target.
4. **[Source skeleton](src/)** — compiles, runs the main loop, stubs marked.
5. **[Assets](docs/04_ASSETS.md)** and **[Mission 01](docs/05_MISSION_M01_CERMAK.md)**.

## Status

**The Director's Cut is landing — the wire is in (Slice 2 / M3' underway).**
The game is now retitled **The Cicero Tapes** and carries the redesign's core
mechanic: every planted bug is a **channel** on a new WIRE console, only one
channel is monitored at a time, and speech becomes evidence only while the
**finite tape** (M01: six minutes against a 27-minute night) is rolling on it.
The van's right column is re-laid out around the new wire monitor (channel
tabs, blinking REC lamp, signal-quality gauge, a live typewriter transcript
whose `~redacted~` spans render as blocks when the signal is poor), the status
bar counts TAPE beside TIME, and `SPACE` / `1-4` / `M` work the console while
the mouse works the floor. Missions script the wire in the `.mission` source
(`CHANNELS:` / `WIRE:` / `TAPE_SECONDS:`, compiled to a `WIRE` BWAD chunk and
validated: every required `RECORD` objective must be coverable and the tape
must be sufficient); a required element that ends off the wire **fails the
night** — the meet only happens once.

**The signature minigame is in too — the Wire Bench** (`GS_BENCH`, the
Meridian 5-40). Every line you got on tape that came through dirty (a
`~redacted~` word) becomes a segment: tune three filter sliders until the
waveform band settles, then the redaction resolves into candidates — the true
word plus authored decoys — and you **certify** one. A correct certification
firms the evidence; leaving it redacted is always legal and always weaker; and
a **wrong** certification looks identical at the bench and detonates at the
debrief, where the defense catches it — the item reads **FABRICATED**, its
chain is voided, and legal heat spikes. The bench is deterministic (slider
targets derive from the mission seed; it consumes no RNG) and runs between the
operation and the debrief. All of it is portable and covered by `make test`.

![The Wire Bench (host render)](docs/screenshots/bench.png)

**The van is a piece on the board too — VAN HEAT and the relocation blackout.**
Every order the handler transmits, and the wire radiating while it records,
raises the van's **HEAT** (a new status-bar gauge). Cross the threshold and a
lookout **makes the van**: a modal choice sits over the map — **HOLD** (keep
coverage, but the heat keeps climbing and the building's suspicion jumps) or
**RELOCATE** (45 seconds of total blackout — no camera, no wire, no orders,
while the agent is alone with his last instruction and his instincts). The
world never stops during a blackout: guards patrol, the meet talks, and tape
you can't hear runs out. It's the scariest, cheapest beat in the game — a
countdown over static — and, like everything here, portable, deterministic,
and covered by `make test`.

![The relocation blackout (host render)](docs/screenshots/blackout.png)

**The scoreboard is an indictment now — counts and the Case Board.** The flat
evidence score is replaced by the counts model (Director's Cut doc 07): the
campaign is an eight-count indictment, and each count needs three elements — a
**WHO** (identity), an **ACT** (the crime), and independent **CORROBORATION**
(a *different* evidence type). Evidence captured in any op is ingested at that
op's debrief and slots into whatever counts it satisfies, so a photo from one
night corroborates a tape from another **for free**. A count reads
DISMISSED / WEAK / SOLID / AIRTIGHT from its filled elements, their reliability
(shown as a clerk's annotation — `(clear)`, `(muffled)`, `(disputed)`), and the
campaign's legal heat — and a **FABRICATED** element from the Wire Bench
poisons the whole count. A new **Case Board** screen (`GS_CASEBOARD`, reached
with TAB from the case files) shows the eight charges, the selected count's
elements, and the one line that is the real score: *"THE STATE CAN SUSTAIN 2
COUNTS."* The indictment persists in the save (bumped to `SAVE_VERSION 2`).
This is where "win the mission, lose the case" finally has teeth — a clean
extraction with no corroboration is a WEAK count, and a fabricated word is a
DISMISSED one. And when a fabricated element sits in a charge beside genuine
evidence, the Board flags a **`* CONTRADICTS`** — an amber-pulsing star and
Carini's green-ink margin note (*"THE DEFENSE WILL SEE THIS. WITHDRAW IT OR
LOSE THE WHOLE COUNT."*) — and lets you **withdraw** the forgery with FIRE:
the charge recovers to whatever the honest evidence supports (the legal heat
you already spent on the forgery is not refunded — you tried).

![The Case Board / indictment (host render)](docs/screenshots/caseboard.png)

**The Board has a second face — the wire room.** Press **TAB** on the Case Board
to flip between **THE INDICTMENT** and **THE WIRE ROOM**, where the game breathes
between ops (Director's Cut doc 05 / doc 07 §6). The wires you left alive kept
talking: an intercept off the Cermak dock, a **Beacon** clipping where Roz Adler
fishes for a source, a fourth-floor memo from Sloan, A.D.A. Carini on the state
of the warrant — each **slip** colour-coded by kind (green intercept, amber
clipping, cyan memo), newest on top, scrolling with UP/DOWN. The drawer **fills
as the campaign runs** (each op delivers its fragment) and the mail is **reactive
to what you did**: a couple of memos are gated by the case's standing (a strong
indictment gets Sloan's push, a thin one the file-is-bleeding-out memo), and the
**consequence flags** surface here too — leave a trace on the wire and an
**Internal Affairs file** opens ("IA is watching you now"); blow Carini's warrant
and his memo forks from *"the warrant held, barely"* to *"the warrant cracked —
half of what we built walks in the morning."* That is where the orphan flags find
their home (doc 05: no consequence goes unreferenced). The Cermak dock bug even
**pays out five ops later** ("the old bug outlived the room"), the continuity the
persistent-channel design promised. Portable `mail.c`, deterministic, host-tested
(`make screenshot-wireroom`):

![The wire room — between-op intercepts (host render)](docs/screenshots/wireroom.png)

**The Board's third face — the CASE DOSSIER.** One more TAB and the Board shows
the case *at a glance*: the **consequence flags in plain language** (the 1968
reel SECURED or not, press contact with Adler, a wire trace FLAGGED for Internal
Affairs, Carini's warrant INTACT or CRACKED), the aggregate standing and ops
run, the agent carrying it — and the point: **which roads out of the finale are
open right now.** THE VERDICT is always open; THE FIRE reads *"LOCKED: NO PRESS"*
until you've made the contact; THE QUIET ROOM needs the reel. It's the reactive
campaign made legible in one screen — the counts, the memory, and the endings
they steer toward, all on a card that *moves as you do* (`make screenshot-dossier`):

![The case dossier — flags and reachable endings (host render)](docs/screenshots/dossier.png)

**The rookie is a person now — SPARROW.** The behaviour system already modelled
the relationship (obedience, trust, instinct, panic); this gives it a face and
a voice (Director's Cut doc 03). He is **Adam Wróbel, callsign SPARROW**, named
on the briefing dossier and the case files. The AGENT monitor is rebuilt around
his **three readable dials**: **NERVE** (how close he is to breaking right now —
the inverse of stress, so the gauge falls as he frays), **TRUST**, and
**INSTINCT** shown as one word — GREEN / STEADY / SHARP / VETERAN — that reads
what he's good at without you and grows as he learns across ops. And he *talks*:
a small, deterministic **voice** (`src/sparrow.c`) barks terse, frightened-
underneath lines at the beats that reveal him — in position, waiting out a
patrol, hesitating, refusing a kill-box order, ducking a near miss, capturing,
straining, panicking, coming home — rate-limited so he never chatters, drawn
from fixed pools by a per-cue counter so a run stays reproducible (his voice
consumes no RNG). He says "Nest," never "boss," and his sentences shorten as
things go wrong.

**Violence is an event now — the One Gun rule.** A gunshot is the loudest thing
that can happen on the floor and it is never free (Director's Cut doc 08): a
guard opens fire only when he is already chasing an exposed agent he can see,
at range, and only after **one shouted warning** — so a good player never hears
a gun, and a desperate one hears it once and remembers it. A shot routes through
`src/combat.c` as a single catastrophe: the whole block slams into **lockdown**,
**legal heat** spikes, every capture that follows is **tainted** (chain voided —
the debrief reads *GUNFIRE — CASE TAINTED*), and the agent is **wounded**, not
killed — a limp (half-speed) he carries into the next op, healed only by a clean
success. The *second* shot is fatal. There is no ammo count and no HUD for it —
the manual says six rounds, the game never does. Being cornered at point-blank
is still a hands-on takedown; the gun is the ranged menace that makes you fear
the shot, not just the sighting.

![The One Gun rule — a shot, a wound, a tainted case (host render)](docs/screenshots/gunfire.png)

**Four ways to play — the difficulty modes.** One mode byte drives every knob
through `src/difficulty.c` (Director's Cut doc 08 §4), cycled with left/right on
the case-files screen — and press **F1** there for the **OPERATION PARAMETERS**
briefing, which lays out exactly what each clearance level changes (tape, guard
sight, SPARROW's fate, retries, the Bench, saves) straight off the difficulty
accessors, so it can never drift from what the engine does. It says the hard
part out loud: on **INTERNAL AFFAIRS**, *"a dead agent is gone. Wren takes
over."* (`make screenshot-skill MODE=0..3`):

![Operation Parameters — the clearance levels (host render)](docs/screenshots/skill.png)

- **PATROL** — learn the game: +50% tape, guards see 20% less, the agent
  *never dies* (a takedown captures him — the op fails, but he's alive), the
  Bench offers no forgeries, retry forever.
- **DETECTIVE** (default) — the intended game, as authored; the agent dies
  *only to gunfire* (a hands-on grab captures); two retries, then failure is
  canon.
- **TASK FORCE** — the 1991 hard: −25% tape, guards +15% sight, a takedown
  kills, failure is canon at once.
- **INTERNAL AFFAIRS** — ironman: TASK FORCE plus **permadeath** — a dead
  agent is gone for good and the case continues with a stranger, **Wren**
  (Renata Okafor, a different stat shape and no history with you); no case
  codes (the disk remembers, or nothing does).

The load-bearing idea is **"failure is canon"**: on DETECTIVE and up a lost op
doesn't end the campaign — it *scars* it (the FAIL stands, the counts weaken,
the next op unlocks anyway). Retrying is the assist, not the default; the game
almost never says "again," it says "now live with it." All of it persists in
the save (`SAVE_VERSION 6`) and, like everything here, is portable and covered
by `make test`.

**A second hand-authored operation — M02 "The Social Club."** The first real
proof the redesign carries the systems across a whole second night rather than
one showcase mission: a Taylor Street club (street → card room → back room →
bar → cellar), a crowd of civilians as moving cover *and* moving witnesses,
Angelo "Mr. Fixtures" Scafidi meeting the ward's bagman in the back room, and
Lt. Muran at the bar, off duty (an optional, radioactive photo). You plant the
wire, photograph the handshake, and roll tape for the deal — where the redacted
word (`ARCHER`, with the forgery trap `ASHER`) is a Wire Bench beat that points
at a later op and threads the counts across missions. Authored by hand
(`data/missions/m02.mission` + `data/maps/m02_social_club.map`), excluded from
the generator, winnability-checked, and played end to end by the host sim:

![M02 The Social Club, played (host render)](docs/screenshots/club.png)

**A third hand-authored operation — M03 "Municipal Records."** The paper op, and
the one that inverts the game's own stealth rule (Director's Cut doc 05): in a
county records office at night, being *seen* is survivable — the guards are a
night man with a kettle — but leaving a **trace** is not. You lift the Cermak
chain-of-title **document** from a filing drawer (documents as evidence,
`EV_DOCUMENT`), run the campaign's **first phone TAP** on the night desk's line
(the `WK_TAP` channel — the redacted `CERMAK` is a Bench beat with the forgery
trap `CERAK`), pick the locked **elevator** down to the dead-records basement
where a misfiled *"TILLMAN, M. — 1968"* folder waits (nobody tells you to look —
it seeds the Act III reveal), and get out with **nothing moved and nobody the
wiser**. The no-trace beat is a real mechanic: the moment the block *turns*
(`alarm ≥ 60`) a `GF_TRACE_LEFT` latch trips for good, and the `OBJ_AVOID_ALARM`
objective settles clean or blown as you cross the exit — a soft consequence, not
a hard fail (the Firm just re-papers the file). Authored by hand
(`data/missions/m03.mission` + `data/maps/m03_records.map`), excluded from the
generator, winnability-checked, and played end to end by the host sim — a
document lifted, the tap on tape, no trace:

![M03 Municipal Records, played (host render)](docs/screenshots/records.png)

**Noise is a system, and doors are gameplay.** Every sound the agent makes is a
**noise event** with a loudness (`src/sound.c`, Director's Cut doc 08 §1.3): a
footstep barely reaches the next tile, a picked lock rattles, a clipped crate
carries a room, a **gunshot crosses the whole building**. Loudness falls with
distance, is **halved crossing into another room**, and is **masked by a room's
ambient noise** — a card game or a birthday party swallows a lot. A guard who
hears it gets suspicious in proportion to how loud it reached him and, if it is
loud enough, walks to look; and a noise near a **live wire bug** reaches the van
even when the eye is elsewhere. The load-bearing idea: a good player *spends the
ambient* — moves while the crowd roars — and never makes a sound that outruns the
room. **Doors** (`src/door.c`, doc 08 §1.4) upgrade a plain `TF_DOOR` tile to a
state machine: a **locked** door blocks until the agent **SEARCHes** it (pick
time scales with his `search` stat, and every rattle is a noise event a nearby
guard can hear), and any open door can be **WEDGED** with the DIVERT item to hold
a pursuer for ten seconds while the room graph routes him the long way around.
Door state rides a small per-mission `DOOR` chunk (there is no spare `MapCell`
bit); both systems consume **zero RNG** and are covered by `make test`. M02's
street-side door into the club is bolted — pick it while the card game covers the
noise.

**The wire can walk now — the body-wire channel.** Until now every bug was
nailed to a room; the **body wire** (`WK_BODY`, Director's Cut doc 05 / M04) rides
an *informant* instead, and it lives or dies by **relay range**. Each tick the
wire recomputes a signal from the distance between the informant and SPARROW on
the floor: full within a few tiles, fading through a weak band, **dead air**
past it — so the handler's job becomes *positioning the relay*, keeping the agent
close enough to carry the payoff without being on top of the meeting. A capture
made on a strong relay is clean; one made on a **weak** relay comes in below the
redaction floor — a damaged recording headed straight for the Wire Bench. The van
swaps the monitored channel's **Q** (quality) meter for an **R** (relay) meter
when a body wire is up, and the transcript panel reads `RELAY OK. LISTENING` or
`RELAY LOST-CLOSE IN` so you feel the leash. Compiler support (`- name BODY actor
<who>`), the van readout, and the whole relay model are portable, RNG-free, and
covered by `make test`.

**A fourth hand-authored operation — M04 "The Union Man."** The op that proves
the body wire (Director's Cut doc 05): at Local 617's meeting hall, the informant
**DEACON** walks in wearing the wire and sits at the table where Roan pays out the
month's split. The whole mission is a **leash** — keep SPARROW near enough to
relay DEACON's channel and record the payoff (the `~CICERO~` line, a Bench beat
with the trap `CHICAGO`), far enough not to be the stranger nobody invited — while
a second channel, a **tap on the office phone**, offers Roan's voiceprint minutes
later if you can juggle the two on one pair of ears. Authored by hand
(`data/missions/m04.mission` + `data/maps/m04_union_hall.map`), excluded from the
generator, winnability-checked, and played end to end by the host sim — DEACON's
wire live off the relay, the payoff on tape:

![M04 The Union Man, played (host render)](docs/screenshots/union.png)

**When *not* to listen — the bug sweep.** The wire's counter-move (Director's Cut
doc 05, the RF-sweep beat, and M04's "the wire can be found" pat-down): a mission
can fire a **`SWEEP`** of a room, and any channel still *carrying* there when the
sweep completes is **found and burned** — dead for the op, a legal-heat spike, a
trace they'll remember. The player's answer is to **go dark**: press **D** to
power the channel down (it goes silent, the transcript stops, the VU falls to
nothing) and ride out the sweep, then power it back up — trading coverage for
survival. A body wire whose informant simply *left the swept room* survives too.
It's the first beat that punishes listening at the wrong moment, and it makes the
REC light a liability as often as an asset. New `SWEEP` event (`- at Ns: sweep
<room> <secs>`), the **D**/power-down control, van indicators (dark and burned
channels recolour; a blinking `SWEEP nnS` countdown), and nine self-tests — all
portable and RNG-free. (Ducking dark at the *last* second no longer saves you: a
channel caught carrying at **any** point in the pass is found.)

**A fifth hand-authored operation — M05 "The Kedzie Exchange."** The wire-mastery
exam, and the sweep's centerpiece (Director's Cut doc 05): a currency exchange
after hours where cops, crew, ward and union split the month at one table. **Four
bugs are live at once** — table, office, alley, counter — and you have one pair of
ears, 4:00 of tape, and a meeting that moves rooms. The floor threat is light *on
purpose*; the war is for your attention. Mid-meet, they **sweep the table for
bugs — the very channel carrying the allocation, your best line** — so the exam's
hardest question is a real dilemma: take CH-2 dark and lose the split, or ride it
out and lose the bug (and eat the heat). None of the tape is a hard fail (a thin
summit just makes the counts hurt); the required spine is the frame (both sides at
one table) and a clean exit. Authored by hand (`data/missions/m05.mission` +
`data/maps/m05_kedzie.map`), excluded from the generator, winnability-checked, and
played end to end by the host sim — the split captured on CH-2 *through* the sweep:

![M05 The Kedzie Exchange, played (host render)](docs/screenshots/kedzie.png)

**A sixth hand-authored operation — M06 "Carini's Basement," and the legality
window.** The op that makes the *law* a clock (Director's Cut doc 05): a sealed
defense filing names DEACON, and Carini has signed a narrow after-hours warrant
to photograph the court copy — but the clock on it is **four minutes**. A new
**warrant timer runs inside the mission clock** (`WARRANT_SECONDS`): while it
holds, every seizure is lawful; the moment it lapses, a capture is a **burglary**
— the evidence still lands and is still usable, but its **chain is void and legal
heat spikes** (`src/evidence.c`). The van shows a **`WRT mm:ss`** countdown that
whitens, ambers under a minute, then blinks a red `VOID`. And three feet from the
filing sit the **1968 land-clearance boxes** — tagged `UNWARRANTED`, so taking
them is illegal *even inside the window*, a live temptation that's mechanically
useful and never free (a hidden objective, off the checklist). Break the cage
lock (reusing the door system), lift the filing while it's legal, and get out
before the law runs out. Authored by hand (`data/missions/m06.mission` +
`data/maps/m06_courthouse.map`), excluded from the generator, winnability-checked,
and played end to end — the filing lifted clean with the warrant still live:

![M06 Carini's Basement, played (host render)](docs/screenshots/carini.png)

**A seventh hand-authored operation — M07 "The Packinghouse," and the rescue.**
The op where the case stops being about tape and starts being about a *person*
(Director's Cut doc 05). DEACON's dead drop went wrong — he's inside a South
Branch meatpacking plant, made, held in the foreman's office "until Mr. Fixtures
arrives." Get him out. Alive. A new **escort mechanic** (`src/escort.c`): an
actor authored `escort` starts **captive** — held, immobile, safe — until the
agent reaches him; then he's freed and **follows a step behind**, and you lead
him through the floor to the rail dock, where his `EXTRACT` completes. Let a
hunter reach him once he's loose and **he dies** — `FAIL_ESCORT_LOST`, a lost
rescue that's canon on the campaign. The floor is the game's most hostile (armed
men, the One Gun rule live), the office is locked (pick it noisily to reach him),
and Scafidi arrives to give the order — the only shot at his voice in the whole
case, and staying on the wire for it risks everything. Authored by hand
(`data/missions/m07.mission` + `data/maps/m07_packinghouse.map`), excluded from
the generator, winnability-checked, and played end to end — DEACON freed and
trailing the agent out:

![M07 The Packinghouse, played (host render)](docs/screenshots/packinghouse.png)

**An eighth hand-authored operation — M08 "The Fundraiser," and the camera
grid.** The no-force op (Director's Cut doc 05): a black-tie fundraiser at the
Marshall Hotel where Malec falls tonight — but Roan spends the evening handing
the ward's books to his successor, and you have to photograph the handoff and
record the introduction among **two hundred guests with zero acceptable
incidents**. A new **camera grid** turns the long-dormant `TF_SENSOR` tiles into
live cameras (`src/camera.c`): a camera that catches the agent **operating** in
the open — a photo, a plant, a search, or a panic, not a waiter simply walking
the service corridor — is an **incident** (alarm spike, legal heat, and the
night on the record, `GF_TRACE_LEFT`). You're a waiter tonight: **walk the
floor, work off-camera**. Cameras line the service corridors, the guest floor is
clean, and the successor sits just out of the suite camera's cone — the whole op
is positioning. The silent-op bonus (an `AVOID_ALARM` objective) survives only
with **zero incidents**. Authored by hand (`data/missions/m08.mission` +
`data/maps/m08_marshall.map`), excluded from the generator, winnability-checked,
and played end to end — caught here working a corridor on camera:

![M08 The Fundraiser, played (host render)](docs/screenshots/fundraiser.png)

**A ninth hand-authored operation — M09 "Lower Wacker," and object
exfiltration.** Act III's turn (Director's Cut doc 05): under Wacker Drive, in
the Firm's records annex, the **1968 box** — the thing the whole case has been
circling. It cannot be photographed; it has to *leave the building*. A new
**exfiltration mechanic** (`src/exfil.c`, evidence type `EV_REEL`): SEARCH on the
box **hoists it onto your back** (`RKF_CARRYING`) — and now you move **half
speed** and **can't hide**, so every route re-plans and every guard is a wall.
You win the object only by carrying it **onto the exit**, where its `COLLECT`
completes. Mid-op, **Sloan calls the van on our own line — the first time ever —
and orders the abort**; refuse and the rest runs with no cover (hostile police
respond, because officially you're now a burglar). Authored by hand
(`data/missions/m09.mission` + `data/maps/m09_wacker.map`), excluded from the
generator, winnability-checked, and played end to end — the box hoisted and
hauled into the corridor:

![M09 Lower Wacker, played (host render)](docs/screenshots/wacker.png)

**The finale — M10 "The Quiet Rooms," and the whole campaign, authored.** By
design it adds **no new system** (Director's Cut doc 05): it *braids* everything
the game has taught into one op. On Vale & Croft's tower floor at 02:00 the whole
objective is **one sentence in Vale's voice, on tape, inside the warrant Carini
staked his career to sign** — and getting it means **four channels** on one
earpiece, **Carini's four-minute legality window**, a **sweep team** that comes
for the suite, **cameras** on every service approach, and a demand to be
**procedurally perfect** (no incident, or Vale's counsel unravels the warrant in
the morning). Mid-meet, Vale tells you he knows — *"ask your boss about the
`CICERO`"* — the twist detonating on the wire itself (a Bench beat). One frame
holds the whole game: the `WRT` countdown, four live channels, REC on Vale's
line, the subject in frame. Authored by hand (`data/missions/m10.mission` +
`data/maps/m10_quietrooms.map`), winnability-checked, played end to end:

![M10 The Quiet Rooms, played (host render)](docs/screenshots/quiet.png)

**With M10, the full ten-operation Director's Cut campaign (M01–M10) is
hand-authored, winnable, and playable end to end** — every op proving a distinct
system: the wire (bugs, taps, body wires, go-dark sweeps), doors, the One Gun
rule, no-trace scoring, the legality clock, the rescue/escort, the camera grid,
and object exfiltration — all portable, deterministic, and covered by `make
test` and `make smoke`. And it no longer just stops: the finale hands you the
1968 reel and **one last choice that branches into three endings** (below).

**Silence is the conductor — the audio identity.** The soundtrack's job is to
make you *lean toward the speaker*, never to fill space (Director's Cut doc 10).
The load-bearing rule is the **silence policy**: while the agent is on a clean,
rolling wire — REC on, the line printing clear — or frozen in panic, the **music
steps out** (`audio_music_silence`), and the reels, the typewriter and the
murmur bed carry the moment; it steps back in on danger or when REC stops. An
active chase overrides it — the pursuit pattern is *supposed* to be loud. And the
gun finally has **its own sound**: `SFX_GUNSHOT` is a full-scale crack with a
long city-echo tail (the "you can't take it back" register), no longer borrowing
the alarm bell — with a pitched-down `SFX_SHOUT` as the warning before it, and
`SFX_LOCKPICK` / `SFX_WEDGE` / `SFX_MURMUR` for the new door and wire beats. All
synthesized by `tools/gensfx.py`, embedded per mission, and the policy is a pure,
exhaustively-tested rule (`make test`).

Engine coming together through milestone M2/M3. The portable subsystems
(tilemap, actors, rookie/guard AI, evidence, mission) are implemented and
host-tested; the renderer's **high-level van composition is portable and
verified on the host**, with the Amiga blitter/copper primitives written behind
`TARGET_AMIGA`. Missions **stream from a compiled BWAD** (the in-code
placeholder is gone); **audio is wired** — ptplayer MOD + `mt_playfx` SFX on the
Amiga (drop in `tools/ptplayer/ptplayer.asm`), host trace under test;
**input + the direct-control emergency mode** are in — the Amiga is driven by
**mouse + keyboard** (the game is mouse-first: the left button is SELECT, the
mouse and arrow keys steer the cursor; no joystick is read, so an unconnected
port can't inject phantom input), and a `GS_ACTION` mode where the player
grabs the panicking rookie and drives him out by hand; and **the AI has depth
(M4)** — guards sweep multiple points, look around, and pull nearby guards into
a coordinated search on a sighting — and their **vision cones are drawn on the
map** (the exact tiles `actor_can_see` covers, tinted dim while patrolling,
amber while searching, red while alert), so you read the danger at a glance —
while the rookie's **trust** rises on clean
work and erodes when he has to save himself, surfaces **hunches**, and **learns
across missions** (the stat you lean on grows). His **portrait in the vitals
panel wears it** — a generated 32×32 noir face that shifts from calm to focused
to tense to scared to a wide-eyed panic as his stress climbs. The map now draws
in **real
dithered 16×16 noir tiles** (a generated `industrial_a` tileset) and the actors
as **real 16×16 masked BOB figures that walk** (a generated sprite bank —
rookie, guards, suspect, corrupt cops, civilians — cookie-cut over the map, each
with a STAND/WALK1/WALK2 cycle that plays while the actor moves and settles when
it stops), and each mission BWAD carries a synthesized **8-bit SFX bank**
plus a real ProTracker
**`bw_tension_01.mod`** music bed (a valid `M.K.` module whose CALM/TENSE/ALARM
patterns each **self-loop** via a `Bxx` position-jump, so the engine gets **real
dynamic intensity** — crossing a suspicion/alarm threshold jumps the module to
that mood's pattern and holds it there, not just a volume nudge) — the same planar tile, sample, and module data
the Amiga blitter/Paula will use. The **front-end has sound too**: a persistent
menu SFX bank + music bed loads at boot (bundled on the ADF) so the title and
case-files screens play a music bed and fire **UI blips** — a cursor step on
each move, a rising confirm, a falling back — that swap to the mission's own
audio on deploy and swap back on return.

**The Amiga target really cross-compiles.** With the vbcc/vasm/vlink toolchain
(built by [`tools/setup-amiga-toolchain.sh`](tools/setup-amiga-toolchain.sh)),
`make amiga` produces a valid **AmigaOS hunk executable** and `make adf` packages
a **bootable 880 KB ADF** (game + mission data + startup-sequence) — verified
end to end. The **renderer is a shared portable planar rasterizer**: the exact
4-bitplane drawing code that runs on the Amiga (with a real copper display,
double buffering, and OS takeover) also runs on the host, where it's dumped to
PNG — so the bitplane math is verified pixel-for-pixel without an emulator
(the screenshots above are that planar output). **Audio is integrated** too:
ptplayer 6.4 (public domain) is bundled and linked (`make amiga` assembles it),
and the loader **chip-streams** the MOD/SFX/tiles into CHIP RAM for Paula and
the blitter. The **hot per-frame paths run on the blitter, and the blitter and
the 68000 overlap**: frame buffers are **row-interleaved** (the pro layout), so
each visible 16×16 tile — all four planes — is a **single 64-line blit**, the
whole-frame chrome restore is **one 20-word × 1024-line blit** that is kicked
right after the buffer swap and runs **during the next logic tick**, and blits
are asynchronous with a `blit_sync()` barrier taken only when the CPU actually
touches plane memory. Text (most of what the van redraws) renders **byte-wise
per plane** instead of per pixel — an order of magnitude fewer 68000 ops — with
a self-test proving it pixel-identical to the per-pixel reference at all eight
shifts. All of it is real `$DFF0xx` register programming on the Amiga and a
byte-exact software model on the host, so the same descriptors are verified
without hardware. **Scanline copper bands** add per-line palette changes at
zero draw cost: the status bar **pulses red when the building goes hot**, and
the static screens carry **smooth copper gradient skies** (below) — applied on
the Amiga as WAIT/MOVE pairs and by the host decoder row-by-row, so even the
copper effects are verified. The **keyboard is real** on hardware too: a polled
CIA-A serial reader with the proper ≥85 µs handshake (PORTS masked for the
session, restored on exit) drives the cursor keys, ESC/TAB and every order
hotkey.
*Running* the disk still needs a user-supplied Kickstart ROM in FS-UAE/WinUAE.
See [`docs/BUILD_AMIGA.md`](docs/BUILD_AMIGA.md).

**The title and briefing screens are real 32-colour art, and they're alive.**
Static screens step up to a **5-bitplane / 32-colour** display: a separate wider
copper list on the Amiga, decoded to PNG on the host through the same portable
composition, so the richer bitplane math is verified without an emulator (the
title genuinely uses colours a 4-plane frame can't hold). The title is a
Chicago-1988 night scene — a **smooth copper-gradient sky** (one palette index
swept per scanline from black overhead through night blues and teal haze into
the sodium glow on the horizon — a real Amiga trick, zero draw cost), a lit
skyline, wet-street reflections and the hanging **black wire** under the logo.
It **fades in** (a per-frame palette ramp that carries the gradient with it),
**rain falls through the sky** (each drop restores the exact pixel it covered,
so it never eats the moon or wire), **windows flicker** in the skyline, a
**spark runs along the wire**, and the **PRESS FIRE prompt blinks**
(`make screenshot-title`). The campaign epilogue gets a copper **dawn** the
same way, and the defeat screen a **blood-red wash** around the severed wire:

![32-colour noir title screen (host render)](docs/screenshots/title.png)

The fade-in, frame by frame (dim → mid → full) — a real palette ramp driven on
the copper on the Amiga, verified on the host:

![Title fade-in filmstrip (host render)](docs/screenshots/title_intro.png)

**Pull the stick down at the title** (or press ESC) for a **field-manual
controls card** — movement, the action keys, and every order hotkey — so a
tester who just booted the disk knows the rig without digging through docs
(`make screenshot-controls`):

![Controls / how-to-play screen (host render)](docs/screenshots/controls.png)

Leave the title alone and the disk slips into a 1991-style **attract loop** —
after ~15 seconds it shows the controls card for a few beats and swings back,
until any input reclaims it.  And push **UP** for the **CASE CODE** card: the
campaign issues a **password** (printed on every evidence board and on the case
files screen) packing your unlocked missions, per-mission results and verdicts,
the rookie's stats and a checksum — the length follows the campaign
(`CODE_CHARS`, five-bit-symbol aligned; 18 glyphs for the ten-op cut, carrying
the difficulty mode and consequence flags too) — the
period-correct way back into a campaign on a write-protected disk (`make`
target: the host `code` screenshot mode):

![Case-code entry card (host render)](docs/screenshots/code.png)

The **briefing screen** is a classified dossier that lists the mission's **real
objectives** (required vs. optional, straight from the loaded mission data), so
`make screenshot-brief` on M01 shows plant / photograph / extract as the
required set and collect-evidence as optional:

![32-colour briefing / dossier (host render)](docs/screenshots/brief.png)

**Screens fade between each other.** The same palette-ramp that fades the title
in also carries the 4-bitplane game screens: entering the case-files, a van, or
the evidence board **fades up from black** (the van↔action swap stays instant),
applied on the Amiga by ramping the game copper's colours each frame and on the
host at PPM-decode time — so it never disturbs the stored palette. Here the
case-files screen fades in, black → mid → full:

![Case-files fade-in (host render)](docs/screenshots/transition.png)

**The canonical ten-operation campaign, all hand-authored, playable end to
end.** The Director's Cut is **ten authored operations** (doc 11 §4): **M01–M10
are every one hand-drawn** — Cermak, the Social Club, Municipal Records, the
Union Man, the Kedzie Exchange, Carini's Basement, the Packinghouse, the
Fundraiser, Lower Wacker, and the finale **M10 "The Quiet Rooms."** (The old
M11/M12 procedural scaffold was retired here; `tools/gencampaign.py` now owns
nothing in the shipping campaign and is kept only as prototyping tooling.) Every
mission passes a **winnability smoke-test** — the compiler proves the rookie can
reach each objective and the exit, and `make test` fails the build on any
unwinnable mission. A **mission-select / case-files screen** (`GS_CAMPAIGN`)
tracks each op's verdict, unlocks the next on a win, **carries the rookie's
growth across missions**, and **saves/loads** (round-trip tested). Finish M10
and the case reaches its **final choice and three endings** (above). See
[`docs/06_CAMPAIGN.md`](docs/06_CAMPAIGN.md).

![Mission-select / case-files screen (host render)](docs/screenshots/campaign.png)

**The final choice, and three endings.** Finishing the last op does not just
roll credits — it hands you the **1968 reel** and one decision (`GS_FINALCHOICE`,
Director's Cut doc 04 §6). Vale, who knew all along, has put an offer on the
table, and the ending is the product of three things the whole game built:
**the state of your counts × what you do with the reel × the trust SPARROW
carries out of the van.**

![The final choice — the three roads out of the case (host render)](docs/screenshots/finalchoice.png)

Three roads, each named on the screen so the weight is legible:

- **A — THE VERDICT** (*enter the reel into evidence*): the law, in full — and
  it reaches Sloan too. You win legally and lose personally; Vale catches a noon
  flight with his hands free.
- **B — THE FIRE** (*give the reels to the press*): eleven days of front pages,
  every word true and none of it admissible. The machine survives by *becoming*
  the reform panel.
- **C — THE QUIET ROOM** (*trade the reel for the meeting*): the cleanest
  convictions anyone ever saw — and that is the tell. You won a war and
  preserved the reason wars keep happening.

**The roads you can take are the ones you earned.** The campaign keeps a memory
— **consequence flags** (Director's Cut doc 05), booleans set at debrief from
what you actually did — and the final choice reads them. **THE FIRE** needs both
the **1968 reel** (exfiltrated at Lower Wacker) *and* a **press contact** (traded
to Adler at the Fundraiser); **THE QUIET ROOM** needs the reel to trade. Miss
them and the road is **struck through with the reason** — *"NO REEL TO TRADE
VALE," "NO ONE AT THE BEACON OWES YOU"* — and the cursor won't land on it; only
**THE VERDICT** is always a road out. The reel even reshapes that ending's last
line: enter it and *"the reel reached Sloan — he went too"*; lose it and *"Sloan
was never in it — he stayed."* The epilogue also carries a **procedural note**
from the same memory — a blown warrant (*"the warrant cracked, counts walked"*)
or a trace the defense attacked (*"the chain held"*) — so the case's cleanliness
reads on the final card too. So the ledger of ten ops actually decides how the
case can end:

![The final choice, roads gated by what you secured (host render)](docs/screenshots/finalchoice.png)

Each closes on a **32-colour noir epilogue** (`GS_GAMEOVER`) with the chosen
ending's narration (doc 11 §11), the Cicero case's **aggregate standing**
(computed from every op's verdict), and a **personal coda selected by trust** —
warm if SPARROW still believes in you, cold if he doesn't (Ending C's last line
is the same either way: the game's held breath). `make screenshot-ending
ENDING=verdict|fire|deal`:

![Ending C — The Quiet Room (host render)](docs/screenshots/ending_quietroom.png)

Lose the agent and the wire is cut — a **defeat screen** (`SCREEN_DEFEAT`) with
the severed black wire, why the op collapsed, and where. It closes on **Adler's
three inches on page fourteen**: *unidentified man found, Cicero. The city did
not notice.* That is the punishment (`make screenshot-defeat`):

![Defeat screen (host render)](docs/screenshots/defeat.png)

A **bootable test disk** is rebuilt on every commit at
[`release/blackwire.adf`](release/) (880 KB; boot on an A500 in FS-UAE/WinUAE
with your own Kickstart — see [`release/README.md`](release/README.md)).

When the rookie panics or the player hits `RETREAT` under fire, control flips to
the **direct-control emergency mode** — the joystick drives the agent tile by
tile past the hunters to an exit (`make screenshot-action`):

![Direct-control emergency mode (host render)](docs/screenshots/action.png)

At the end of the operation the **evidence board** delivers the real verdict —
here the agent got the photo and the wire, but the corrupt cops torched the key
ledger and a lift was witnessed, so a tactical **PARTIAL** becomes a legal
**WEAK** case: you won the mission and lost the case (`make screenshot-debrief`):

![Post-mission evidence board (host render)](docs/screenshots/debrief.png)

The campaign now plays across **two tilesets**: the `industrial_a` warehouses
and an `office_a` **downtown set** (carpet squares, panelled walls, walnut
desks, filing cabinets, a ceiling camera and an elevator exit) — missions pick
theirs via the `TILESET:` header, so Cicero's warehouses and the Loop's offices
read as different worlds:

![industrial_a tileset](docs/screenshots/tiles_industrial.png)
![office_a tileset](docs/screenshots/tiles_office.png)

The **camera feed is a phosphor CRT**: a dim monitor carries dark scanlines, and
**video static climbs with suspicion** (and snows over a lost signal) — a
deterministic LFSR that shimmers frame to frame yet verifies on the host.

**The van feels manned.** The active order's target tile carries an **animated
crosshair** (white for movement, amber for fieldwork — gone the moment the
agent arrives, never shown on unexplored ground), a **green sweep beam** scans
the radar continuously, **radio traffic types itself out** character by
character on a wire ticker over the map (with soft key blips, then clears), and
**F1 holds the whole operation** — the world freezes under a SURVEILLANCE HOLD
banner while the monitors keep painting.  You *hear* the op too: once the
rookie is scared his **heartbeat bleeds into the van feed**, tightening as
stress climbs toward panic, and every completed objective lands a **rising
three-note stinger**.

The image below is a **real host render** of the van — the same composition code
that drives the Amiga — captured by `make screenshot` after running the actual
simulation on the **real Cermak map streamed from a compiled BWAD**. The map is drawn
with the generated dithered noir tileset (concrete-crosshatch floors, brick
walls, the office desk), with a **scaled whole-level radar** in the corner (explored
ground only — the rookie, seen guards, evidence and exits as blips) and a
**pulsing glow** on the key evidence and the extraction so the eye finds them.
The rookie
(green **R**) is in the office beside the
suspect (amber **S**) and the cash ledger; he has taken a clean photograph
(chain-of-custody intact, so `EV 125`), the camera shows the **target's face** on
the CRT feed beside "SUBJECT IN FRAME", and the menu lights `BUG`/`PHOTO` in
context:

![BLACK WIRE surveillance van (host render)](docs/screenshots/van.png)

### Try it

```sh
make test         # build the portable engine + run the deterministic self-test
make screenshot   # run the sim, compose the van, write build/van.png
make missions     # compile data/missions/*.mission -> BWAD container
make amiga        # cross-build for A500 (prints how to get vbcc if absent)
```

## Design pillars

1. You are the brain, not the gun.
2. The rookie is a person, not a cursor — he learns, doubts, panics, and can disobey.
3. Evidence outranks kills.
4. You can win the mission and lose the case.
5. Information is always incomplete.
6. Pressure is the antagonist: time, suspicion, civilians, false leads, corrupt cops.
7. It must feel like a serious 1991 Amiga noir thriller.

## Licence

Code and documentation © 2026 Dave Nebot, MIT licensed (see [LICENSE](LICENSE)).
All in-game names, places, and the "BLACK WIRE / Cicero Tapes" fiction are
original to this project.
