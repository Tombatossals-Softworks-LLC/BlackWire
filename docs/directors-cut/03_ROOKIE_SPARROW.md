# 03 — SPARROW: The Rookie as Character and System

**Document status:** Director's Cut, canonical.
**Engineering note:** the existing `RookieState` struct and the
gate → obedience → instinct pipeline (TDD §9) survive **unmodified**. This
document adds the person, the readable player-facing model, and the arc.

---

## 1. The character

**Adam Wróbel** (VROH-bell — Polish for *sparrow*, hence the callsign).
Age 26. Grew up in Back of the Yards, south side of Chicago; second-generation
Polish-American. Four years a Marine radio operator (Beirut rotation, never
talks about it), eighteen months a cop in a suburb that bored him, three weeks
on the task force when the game begins.

**Why him (design reasons, not sentiment):**
- **Radio operator** — justifies flawless comms discipline as his baseline, so
  every lapse in procedure *reads as characterization*, not bad writing.
- **Neighborhood kid** — he knows the wards being wired. His uncle **Stan
  Wróbel** is a steward in Local 617, one ring out from the network. The case
  will eventually make Adam choose between the wire and the family table.
  (This is mission M07's knife — see doc 05.)
- **Green but not stupid** — his instincts are good and his nerve is unproven.
  Exactly the stat block the existing system models.

**Strengths:** comms discipline, patience, genuine street sense, physical
courage he hasn't found yet.
**Flaws:** needs to be trusted more than he needs to be safe (dangerous in a
handler relationship); freezes on gunfire (Beirut) — the panic system's
fictional root; lies by omission when family is involved.

**The arc:** Act I — obedient, over-eager, calls you "sir." Act II — competent,
starts having opinions, starts being *right*; the uncle surfaces. Act III —
depending on the trust you built, he is either the best instrument you'll ever
hold, or a man who has realized he is an instrument. Two of the three endings
turn on which one you made (doc 04 §6).

## 2. The system (player-facing model)

Internally: the existing eight persistent stats + volatiles. **Presented** as
exactly three dials, because eleven meters is a spreadsheet and three is a
person:

| Dial | Fed by (internal) | Reads as |
|------|-------------------|----------|
| **NERVE** | 255 − stress, modulated by nerve/fatigue | "How close is he to breaking *right now*" — the portrait wears it (calm → focused → tense → scared → panic; already built) |
| **TRUST** | trust, morale | "Will he do the hard thing because *you* asked" |
| **INSTINCT** | instinct, street_sense, stealth, search (dominant shown) | "What is he good at without you" — shown as a single word: GREEN / STEADY / SHARP / VETERAN |

Obedience, fatigue, xp remain hidden mechanics; their *effects* surface as
behaviour and radio lines, never as bars. Rule: **the player should learn Adam
the way you learn a partner — by watching him under load, not by reading his
character sheet.**

### 2.1 Trust — the campaign's real currency

Trust moves on **outcomes he experienced**, not on results you scored:

- +: orders that worked; pulling him out *before* it went bad; backing off
  after he refuses; giving him the quiet route when he's shaking; extracting
  him with tape still blank (you chose him over the case — he knows).
- −: near-misses your order caused; overriding a refusal that turns out he was
  right about; leaving him in blackout longer than you had to; the M07 uncle
  order (unavoidable hit, size depends on handling).

Trust gates: at high trust he attempts risky orders without the hesitation
roll, volunteers hunches more often, and holds 15 s longer at panic threshold
("...say something, Nest. Okay. Okay, I'm still here."). At low trust he
second-guesses (adds latency to every order — mechanically brutal), and in
Act III low trust unlocks the worst branches.

### 2.2 Disobedience — kept, sharpened

The existing three behaviours stay: **HESITATE** (delay + line), **REFUSE**
(drop order, auto-safe action), **SUGGEST** (volunteered hunch). Sharpened
rules so it stays *fair and readable*:

1. **Refusals are always explained in one line** naming the concrete reason
   ("Negative — cone on that door" / "That's the third time tonight, Nest.
   No."). Never a silent no-op.
2. **Refusals are usually right.** Target: ≥70% of refusals, if overridden,
   would have gone badly (tunable via the deterministic harness). Disobedience
   must build the player's respect, not their frustration.
3. **When disobedience is useful:** auto-hide on unseen danger; refusing kill-box
   moves; in Act III at VETERAN instinct he may *improvise a capture* (photo
   of opportunity) — the moment the player realizes he's become good.
4. **When it's catastrophic:** panic bolts (existing); the M07 family beat
   (scripted once — he mutes his own wire for 40 seconds; the player watches
   the transcript go dark); low-trust Act III hesitation at the one door where
   hesitation kills.
5. **Readability guarantee:** disobedience only ever draws from states already
   on screen (his dials, visible cones, tonight's history). No hidden dice the
   player couldn't have theorized.

### 2.3 Learning across missions (kept, aimed)

The existing weighted-growth system stands. The presentation gains one line at
debrief, in his voice, tying growth to fiction: *"I've been practicing the
camera. Won't shake next time."* (+search → the stat growth is a character
beat, not a level-up chime.)

## 3. Twenty radio lines under stress (voice reference)

Calibration: terse, procedural surface, fear underneath. He says "Nest," never
"boss." Numbers and compass points when calm; contractions collapse and
sentences shorten as NERVE drops. No quips. Ever.

**Calm (NERVE high):**
1. "Nest, Sparrow. In position, west hatch. It's quiet. Too early to say what kind of quiet."
2. "Two inside. One's the fat man from the photos. Copy the camera over the door?"
3. "Give me thirty seconds on this lock. It's older than my father."
4. "Footsteps — one man, slow, heading away. Holding."
5. "The office light just went on. Somebody's working late on a Tuesday. That's your meeting, Nest."

**Working (NERVE mid):**
6. "Say again. It's loud in here — the compressor keeps cycling."
7. "That guard changed his loop. Nobody changes a loop for nothing."
8. "Wire's in. Tell me you're getting this."
9. "I can make the office in ten seconds flat, or in two minutes alive. Your call."
10. "There's a ledger in that desk. Don't ask me how I know. Back of the Yards knows a counting room."

**Strained (NERVE low):**
11. "Nest — Nest, he stopped. He's looking at the vent. Don't move me. Don't move me."
12. "Copy. Moving. ...Moving. Give me a second. Okay. Moving."
13. "That was a shot. Somewhere south. Nobody's screaming. Why is nobody screaming?"
14. "I lost the exit in my head. Say it back to me. Say the route back to me."
15. "You went dark for two minutes. Don't — don't do that again tonight, okay?"

**Edge of panic:**
16. "There's three of them now, Nest, there's three, you said two—"
17. "I can't— give me something to do. Anything. Give me a task, Nest, I work better with a task."
18. "He's got a radio. He's got a radio and he's not calling patrol, so who's he calling?"
19. "I'm not going in the freezer room. You can write me up. I'm not going in there."
20. "If this goes wrong, somebody tells my mother it was a traffic stop. Promise me that. Okay. Going."

## 4. Failure and injury (the human stakes)

- **Panic** (existing): remains the main lose vector. Fictional framing: never
  "game over" — the log reads like an after-action report.
- **Injury over death:** on DETECTIVE and below, most catastrophes wound —
  Adam plays the next mission with a visible limp (speed −20%), a bandaged
  portrait, and a trust question. Death is reserved for gunfire and the
  ironman mode (doc 08). A wounded partner is a better story and a better
  punishment than a reload.
- **If he dies** (TASK FORCE and up): the campaign continues with **Renata
  "Wren" Okafor**, a transfer with a different stat shape and no history with
  you — mechanically fine, emotionally a hole. The game never says "you lost."
  It gives you a stranger. That's worse, and it's the point.
