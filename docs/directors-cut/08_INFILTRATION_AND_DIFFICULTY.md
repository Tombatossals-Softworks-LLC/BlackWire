# 08 — Infiltration, Action, and Difficulty

**Document status:** Director's Cut, canonical. Builds on the existing guard
AI (TDD §10) — room graph, cones, bounded LOS all kept — and specifies the
gaps: doors, sound, pursuit, violence, and the difficulty architecture.

---

## 1. The floor game (top-down infiltration)

### 1.1 Command vs. direct control
- **Default: command from the van.** Orders resolve through SPARROW's
  pipeline (gate → obedience → execute → instinct). The player is never
  puppeting; they are *requesting*.
- **Direct control (`GS_ACTION`)** triggers on: panic, RETREAT under fire,
  scripted emergencies (M07 rescue, M10 finale), and relocation blackout
  *if* danger arrives during it. Direct control is deliberately **worse**
  than Adam's own instincts in ambiguous situations: the joystick drives
  tile-by-tile, but instinct auto-hide is off — you have his legs, not his
  eyes. Message: grabbing the stick is an act of desperation, not power.
  Duration is bounded (threat clears / cover / exit) and always exits back
  to the van.

### 1.2 Guard vision (kept + one addition)
Existing cone/arc/shadow/posture model stands. Addition: **light state per
room** (RF_LIT flag already exists) becomes dynamic in three missions —
cutting a breaker (new `USE` target) darkens a room block, halving vision
ranges but *raising* suspicion of guards entering it. Cheap: a room flag
flip + palette-dim on those tiles via the existing fog ramp.

### 1.3 Sound as a designed system
Replace the bare hearing-radius check with three authored layers:
- **Noise events** carry a loudness (footstep < door < knocked crate < glass
  < gunshot). Loudness → radius; walls halve it (one flood step over the
  room graph, not per-tile).
- **Ambient masks:** each room has `ambient_noise` (struct field already
  exists, unused) — the packinghouse kill floor (M07) masks everything below
  glass-break, both ways: SPARROW is deaf there too (his hearing feeds the
  danger hints the van receives — the van's radar dims in loud rooms).
- **The van hears what the wire hears:** noise SPARROW makes near a live bug
  is *audible to the player* on that channel — a diegetic feedback loop
  that occasionally lets a good player hear a guard through their own bug
  before SPARROW sees him. This costs one lookup and creates the game's
  best emergent moments.

### 1.4 Doors
`TF_DOOR` upgraded: state machine **open / closed / locked / wedged**.
Locked doors take pick time (search stat) and emit periodic noise events;
`wedge` (an ITEM) holds a door against pursuit for ~10 s (pursuers route
around — room graph handles it). Doors are the pursuit system's speed bumps
and the mission designer's rhythm tool.

### 1.5 Hiding & civilians
Existing HIDE/cover/shadow kept. Civilians get one addition: **the witness
rule** — a civilian who sees something reportable walks to the nearest
`RF_HAS_PHONE` room (existing flag) and *raises suspicion in 60 s unless
intercepted* — a soft, humane pressure (you can have SPARROW reach them
first and talk them down: new context action, trust-gated, one line each).
Harming civilians remains a near-absolute case-killer (existing `civ_harm`).

### 1.6 Cameras & alarms
Camera tiles (`TF_SENSOR`) kept; additions: cameras have a **monitor room**
(a guard must be at the desk for the camera to matter — kill the feed by
drawing him away, classic and cheap), and alarms have **three tiers**:
local search → building alert (existing) → **lockdown** (exits seal except
one, corrupt-police clock accelerates). Lockdown is the "you should have
left" state.

### 1.7 Pursuit
Pursuit ends one of four ways, all legible: SPARROW breaks LOS for 15 s
(search decays), reaches a wedged/locked door line, exits the building
(mission over, evidence keeps what he carries), or is caught. **Caught ≠
dead** except at gunpoint: default is *captured* — mission fails forward
into a story scene (Muran's favor, Sloan's fury, a trust crater) on
DETECTIVE and below. Capture-not-death keeps failure dramatic and the
campaign moving.

## 2. Violence: the One Gun rule

- SPARROW carries a sidearm **from M07 onward only**. Firing it is the
  loudest possible noise event, drops trust in himself (NERVE cap −20 for
  the mission), triggers lockdown in most buildings, and almost always
  poisons the legal case (`legal_heat` spike; any evidence taken after
  gunfire is `(defense will challenge)`).
- Guards shoot only at ALERT+ with LOS, after one shouted warning (audible
  cue). Getting shot = **wounded** (speed/aim penalties, bandaged portrait,
  campaign injury flag) unless it's the second hit of the night.
- There is no ammo count on the HUD. There are six rounds. The manual says
  so, the game never does. (Period-authentic menace.)
- **Design contract:** across a full campaign, a good player fires zero
  rounds; a desperate one fires maybe four, and remembers each. If a
  playtester describes any encounter as "the shooting part," the mission is
  rebalanced.

## 3. Making it go wrong cinematically (without scripting everything)

The systems above are chosen so that failure *compounds legibly*: a noisy
lock → a curious guard → a witness walking to the phone → lockdown → the
corrupt clock → Malone burning the ledger → the van made while you watch.
Each link is a system the player can interrupt. Missions script *only* the
big beats (sweeps, arrivals, the uncle) and let the chain reactions carry
the rest. This is the "cinematic but fair" contract: **drama from dominoes,
not from dice.**

## 4. Difficulty architecture

### 4.1 The four modes

| | **PATROL** | **DETECTIVE** (default) | **TASK FORCE** | **INTERNAL AFFAIRS** |
|---|---|---|---|---|
| Pitch | learn the game | the intended game | the 1991 "hard" | ironman legend |
| Tape allowance | +50% | as authored | −25% | −25% |
| Bench | auto-certify option, no false candidates | full | full, more decoys | full, decoys + audit |
| Guard perception | −20%, slower escalation | as authored | +15%, lockdown earlier | TASK FORCE values |
| SPARROW fate | never dies (capture/injury) | dies only to gunfire | can die | **permadeath, campaign continues with Wren** |
| Saves | anywhere between missions, 3 slots | between missions, 3 slots | between missions, 1 slot | **one save, deleted on load** |
| Mission retry | instant, unlimited | 2 retries then "the case moves on" (failure becomes canon) | failure is canon immediately | failure is canon; injuries persist |
| Legality | legal_heat forgiving | as authored | stricter thresholds | **audit endings: every ILLEGAL tag reviewed at epilogue** |
| Case codes | yes | yes | yes | no (the disk remembers, or nothing does) |

**"Failure is canon"** is the load-bearing idea: on DETECTIVE+, a failed
mission doesn't end the campaign — it *scars* it (counts weaken, flags set,
DEACON warier, Sloan angrier). Retrying is the assist, not the default.
This is how difficulty becomes pressure instead of punishment: the game
almost never says "again"; it says "now live with it."

### 4.2 Expert optimization / beginner survival
- Experts optimize: tape economy (record windows learned across replays),
  persistent-channel farming, no-trace bonuses, AIRTIGHT-only counts, the
  M10 procedural-perfection run. Speedrunners get the deterministic sim as
  a gift (same seed, same night).
- Beginners survive on: PATROL's tape slack, SPARROW's instincts (his
  refusals protect them), capture-not-death, and the Board telling them in
  plain clerk's English what the case still needs.

### 4.3 Save & permadeath plumbing
Existing save + case-code systems carry it: mode byte, injury flags, Wren
swap flag, counts state (doc 07 §7). IA mode's delete-on-load is one flag
and a rewrite. Nothing new on disk beyond the extended record.
