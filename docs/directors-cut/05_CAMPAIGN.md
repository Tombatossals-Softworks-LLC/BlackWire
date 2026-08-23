# 05 — The Campaign: Ten Authored Operations

**Document status:** Director's Cut, canonical. Replaces the generated
M02–M12 as shipping content. `gencampaign.py` is demoted to a layout-scaffold
tool for the level designer; every shipping mission is hand-authored and must
still pass the winnability gate (`make smoke`) — the pipeline stays.

**Escalation logic:** each op adds exactly one mechanic, one location type,
and one moral problem. Tape allowance shrinks as channel count grows. The
difficulty curve is: floor pressure (Act I) → attention pressure (Act II) →
moral pressure (Act III).

Format per mission: **Loc** location · **Obj** required objectives ·
**2nd** secondary · **Hid** hidden objective · **Ev** evidence target ·
**Comp** main complication · **Fail** failure conditions beyond the standard
set (SPARROW dead / clock / key evidence destroyed) · **Twist** · **Story** ·
**New** mechanic introduced · **Tape/Ch** tape minutes / channels.

---

## ACT I — THE CIRCUIT

### M01 · "Warehouse on Cermak"
- **Loc:** front-company warehouse, Cermak Rd (existing map, kept).
- **Obj:** plant wire in the office · record the Malone–courier meet (≥1
  usable count element) · extract.
- **2nd:** lift the cash ledger clean.
- **Hid:** the courier's car plate (photo through the dock door during the
  05:00 truck window) — seeds M03.
- **Ev:** first "fixtures" mention on tape.
- **Comp:** the tape allowance (6:00) vs. a meeting that runs long and says
  nothing for the first four minutes. Teaching moment: REC discipline.
- **Fail:** standard set only. Generous.
- **Twist:** none — the teaching op earns the player's confidence.
- **Story:** the frozen bagman's route confirmed; DEACON's tip validated.
- **New:** everything core — floor verbs, wire panel, REC, MARK, Bench intro
  (guided, 3 segments).
- **Tape/Ch:** 6:00 / 1.

### M02 · "The Social Club"
- **Loc:** Taylor Street social club — storefront, back room, cellar. Civilians
  everywhere: card players, a cook, a birthday party.
- **Obj:** photograph Scafidi with the ward bagman *in one frame* · extract.
- **2nd:** plant a wire in the cigarette machine (survives across missions —
  a persistent channel the campaign keeps).
- **Hid:** don't be the reason the birthday party ends (zero civilian alarm =
  bonus trust, Carini approves the next warrant without cost).
- **Ev:** the handshake photo — the case's first WHO+WHO link.
- **Comp:** crowds — civilians as moving cover *and* moving witnesses; camera
  needs a lit subject; SPARROW is a stranger in a room where everyone knows
  everyone.
- **Fail:** photograph blown (flash spotted) = network changes meeting spots
  (campaign flag: M05 harder).
- **Twist:** Muran is *in the club*, off duty. First sight of a cop at the
  table. Photographing him is optional — and radioactive (legal_heat, but
  seeds M07's leak reveal).
- **Story:** the circuit has a social layer; Muran enters the fiction.
- **New:** civilian-density stealth; the photo-framing rules (LOS + light +
  steadiness); persistent channels.
- **Tape/Ch:** 5:00 / 2 (club wire + the M01 warehouse wire still live —
  old channels keep talking; sometimes the best material is on last week's
  bug).

### M03 · "Municipal Records"
- **Loc:** county records office, night. The office tileset's showcase:
  corridors, carpet, filing rows, an elevator, a night guard with a kettle.
- **Obj:** find and photograph the contract file for the Cermak warehouse
  chain-of-title · extract without a trace ("no-trace" flag: nothing moved,
  nobody alerted).
- **2nd:** the 51st Ward's contractor pre-qualification list (second cabinet,
  second floor).
- **Hid:** a misfiled folder — "TILLMAN, M. — 1968" — in the dead-records
  basement. Finding it now (nobody says to) makes M09's reveal land twice as
  hard and unlocks an Adler thread.
- **Ev:** DOCUMENT elements: parcel numbers → the ACT column of count 1.
- **Comp:** the no-trace rule inverts stealth scoring — being *seen* isn't the
  worst outcome; being *suspected after you're gone* is. Guards here are
  harmless; the elevator's floor indicator is the real predator.
- **Fail:** trace left = the Firm re-papers everything; count 1's ACT column
  is lost for two missions.
- **Twist:** someone else has been in the file — pages photostatted, one page
  *removed*. You are not the only one reading the county's mail.
- **Story:** paper layer; first evidence the Firm audits its own trail.
- **New:** trace mechanic; documents as evidence; the elevator (timed vertical
  chokepoint).
- **Tape/Ch:** 3:00 / 1 (a phone TAP on the records-office line — the first
  TAP verb).

### M04 · "The Union Man"
- **Loc:** Local 617 union hall — meeting floor, offices, boiler room.
- **Obj:** DEACON wears a body wire into a payoff meeting. Keep his channel
  alive (relay positioning: SPARROW must stay within relay range), record the
  payoff, get DEACON out on his own feet.
- **2nd:** photograph the envelope changing hands.
- **Hid:** Roan is upstairs. His voice has never been on tape. Ninety seconds
  of him on the hall phone — if you're monitoring the right channel at the
  right time — is worth more than the whole payoff.
- **Ev:** the payoff recording — count 2's ACT; Roan's voiceprint (hidden).
- **Comp:** **the wire can be found.** A pat-down beat: 20 seconds where the
  player must choose — pull DEACON (abort, keep him) or hold (the operator's
  bet). The game's first true handler decision.
- **Fail:** DEACON made = campaign-permanent: he never wears a wire again;
  M07 restructures around a dead drop.
- **Twist:** the payoff isn't cash for silence, it's *instructions* — the
  union is downstream, not upstream. The org chart inverts.
- **Story:** DEACON becomes a person (the pre-mission van scene: he talks
  about Marcus); the Firm has a direction of flow.
- **New:** body wire (mobile channel with signal-strength-by-distance); relay
  positioning; the HOLD/PULL decision grammar.
- **Tape/Ch:** 5:00 / 3.

## ACT II — THE TABLE

### M05 · "The Kedzie Exchange"
- **Loc:** a currency exchange on Kedzie after hours: bulletproof glass,
  back office, alley, an L platform overlooking the lot.
- **Obj:** the summit — cops, crew, ward, union at one table. Record the
  *allocation* conversation AND photograph the table (both-sides-in-one-frame
  is the count's WHO).
- **2nd:** plate every car in the lot (SPARROW on the L platform with the
  long lens — a fixed vantage sub-position).
- **Hid:** Muran arrives early and pockets something from the cash drawer —
  catch it on camera and own him (unlocks the M07 confrontation option).
- **Ev:** the allocation tape — the spine of counts 2–4.
- **Comp:** four channels, one pair of ears, 4:00 of tape, and a meeting that
  moves rooms twice. Pure attention warfare. Floor threat is modest —
  *deliberately*: this is the wire-mastery exam.
- **Fail:** fewer than 2 usable elements from the summit = Act II proceeds
  with WEAK counts (no hard fail; the case just hurts).
- **Twist:** mid-meet, they sweep for bugs (scripted RF sweep beat — the
  player must power down the hot channel for 60 seconds *during the best
  material*).
- **Story:** the table exists; the word "the Firm" said aloud; Vale referenced
  as "counsel" for the first time.
- **New:** multi-channel juggling at full difficulty; the sweep beat
  (channel power-down); fixed vantage positions.
- **Tape/Ch:** 4:00 / 4.

### M06 · "Carini's Basement"
- **Loc:** courthouse sub-basement — evidence intake, records cage, tunnels
  to the jail wing.
- **Obj:** a defense filing threatens to expose DEACON's identity. Find which
  sealed filing names him; photograph the *court copy* legally (Carini's
  narrow after-hours authorization — the warrant is real but the clock on it
  is 20 minutes).
- **2nd:** identify who unsealed the filing (sign-in ledger).
- **Hid:** the same cage holds the 1968 land-clearance case boxes. Ten years
  of the machine's paper, three feet from SPARROW's hand, *not covered by the
  authorization*. Taking any of it is fruit of the poisoned tree — and the
  player can do it anyway.
- **Ev:** the leak's paper trail (LEGAL if inside the 20 minutes; ILLEGAL and
  case-poisoning if not).
- **Comp:** the authorization window — a legality timer *inside* the mission
  clock. Legal for 20 minutes, a burglar afterward.
- **Fail:** caught after the window = Carini burned; all future warrants cost
  double (campaign-wide legal_heat floor).
- **Twist:** the unsealing signature is a court clerk who died in January.
  Someone is signing a dead man's name inside the courthouse.
- **Story:** the Firm reaches into the building where the case will be tried.
  Carini's green notebook scene.
- **New:** the legality window; ILLEGAL evidence as a live temptation
  (mechanically useful — see doc 07 §4 — and never free).
- **Tape/Ch:** 2:00 / 1.

### M07 · "The Packinghouse"
- **Loc:** a South Branch meatpacking plant, night shift: kill floor, freezer,
  catwalks, rail siding. The game's most hostile floor.
- **Obj:** DEACON's dead drop went wrong — he's inside, made, held in the
  foreman's office "until Mr. Fixtures arrives." Get him out. Alive. Tonight.
- **2nd:** Scafidi is coming *personally* — the only scheduled chance in the
  campaign to record his voice giving an order (the "cold room" line — see
  doc 11). Staying to record it risks everything.
- **Hid:** the man guarding the rail gate is **Stan Wróbel** — SPARROW's
  uncle. SPARROW's wire goes quiet for 40 seconds when he sees him (scripted
  — the player watches the transcript die). Handling this without forcing a
  confrontation (route around the rail gate) preserves trust; ordering
  SPARROW through that gate is the biggest trust hit in the game.
- **Ev:** Scafidi's voice (count 5's WHO — if you dared stay).
- **Comp:** the rescue-vs-recording tension is the whole mission. Also: the
  freezer (SPARROW refuses — line 19), the kill floor noise (masks sound both
  ways), and the first drawn guns.
- **Fail:** DEACON dies = Act III proceeds without an informant; ending A
  becomes nearly unreachable. (The campaign continues. It just gets colder.)
- **Twist:** how did they make DEACON? At the Bench, the intercepted crew
  radio chatter includes a phrase *verbatim* from a transcript **you
  certified two missions ago.** The leak isn't ahead of you; it's *behind*
  you — inside the task force's paper trail. (Muran buys Bench transcripts.
  The M02/M05 Muran material determines whether you can prove it.)
- **Story:** the leak reveal; the uncle; violence arrives (One Gun rule,
  doc 08).
- **New:** rescue objective (an actor to escort); firearms on the floor;
  GS_ACTION at full stakes.
- **Tape/Ch:** 3:00 / 2.

### M08 · "The Fundraiser"
- **Loc:** the Marshall Hotel ballroom + service floors. Black ties, steam
  tables, a coat check, a freight elevator.
- **Obj:** Malec falls tonight — the counts are ready, the arrest team waits.
  But Roan will spend the evening *handing off the ward's books* to someone.
  Identify the successor: photograph the handoff, record the introduction.
- **2nd:** SPARROW in a waiter's jacket (staff-area access flags, not a
  disguise system — see doc 13): plant a wire under the head table.
- **Hid:** Roz Adler is working the room. Trading her the seating chart for
  her source's tip (a one-screen dialogue choice) marks the first press
  contact — opens ending B's road, and Sloan finds out either way.
- **Ev:** the successor's face + the introduction tape ("counsel sends his
  regards — he says you'll do fine").
- **Comp:** total no-force environment: 200 civilians, zero acceptable
  incidents, cameras in the service corridors, and the meeting could be in
  any of five rooms. Attention + social navigation, no violence permitted.
- **Fail:** incident in the ballroom = Malec's lawyers get the arrest thrown
  (Act II's summit conviction lost).
- **Twist:** the successor is nobody from the boards — it's the *court clerk
  forger* from M06, promoted. The Firm grows people like a farm system. Vale
  appears in person for 40 seconds — says nothing near any microphone,
  compliments the shrimp, leaves. First and only sight of him before M10.
- **Story:** the false summit — Malec's fall changes nothing; the Firm has a
  bench. Act III's question is asked: what are you actually hunting?
- **New:** staff-area access; camera grid; silent-op scoring.
- **Tape/Ch:** 4:00 / 3.

## ACT III — THE ROOT

### M09 · "Lower Wacker"
- **Loc:** sub-street offices under Wacker Drive — the Firm's records annex.
  Concrete, sodium light, the city humming overhead.
- **Obj:** the 1968 evidence box (tipped by the M03 hidden find or by DEACON's
  last note). Get the box. It cannot be photographed — it must *leave the
  building*, the campaign's only exfiltration-of-an-object.
- **2nd:** the Firm's current ledger index (where every body is buried,
  fiscally).
- **Hid:** Sloan calls the van mid-mission — on the van's own line, first time
  ever — and orders the op aborted. Complying is *allowed*. The mission ends,
  relationship with Sloan preserved, and the 1968 reel is lost until M10
  makes it cost triple. Refusing means the rest of the op runs with **no
  cover** (police response now hostile: responding units treat SPARROW as a
  burglar, because officially he is one).
- **Ev:** the 1968 reel. The twist detonates at the Bench (doc 04 §4) — the
  player *plays* the reveal, cleaning the reel with their own hands, word by
  word, until the operator's sign-off line comes up out of the hiss.
- **Comp:** carrying the box: SPARROW moves slow, can't crouch, can't climb —
  every route re-plans. Dropping it to hide costs 10 seconds each way.
- **Fail:** box destroyed (the annex has an incinerator and, on high alarm,
  a man walking toward it) = ending A locked out.
- **Twist:** the Sloan reveal — the biggest in the game, delivered through
  the game's own signature mechanic, not a cutscene.
- **Story:** Layer 3 opens; Sloan exposed to the player (not to the world —
  that choice is M10's).
- **New:** object exfiltration; the abort order; hostile police response.
- **Tape/Ch:** 2:00 / 1 — plus the 1968 reel at the Bench (double session).

### M10 · "The Quiet Rooms"
- **Loc:** Vale & Croft's floor of a Michigan Avenue tower + the civic annex
  suite where the Firm's principals will meet at 02:00. Carpets that eat
  sound. Rooms designed by counsel to have no line of sight and no line of
  law.
- **Obj:** one sentence in Vale's voice, on tape, obtained inside the warrant
  Carini has staked his career to sign. That's the whole objective. Everything
  else is how.
- **2nd:** protect Carini's warrant — the defense will attack the chain on
  every element; tonight's op must be *procedurally perfect* (no-trace + full
  chain + zero legal_heat) or Vale's counsel unravels it in the epilogue.
- **Hid:** SPARROW's moment: at VETERAN instinct + high trust, he will
  volunteer to stay in the ceiling void over the quiet room past the safe
  window — his call, offered once. Accepting risks him for the perfect
  recording; refusing keeps him and takes the lesser tape. The player's whole
  relationship, cashed into one yes/no.
- **Ev:** the Vale sentence. Which sentence you get (there are three
  possible, quality-dependent) shades which endings are reachable.
- **Comp:** everything the game has taught, braided: four channels, 3:00 of
  tape, a sweep team, the van made twice (two relocations scripted into the
  street), and a final direct-control extraction down the tower's service
  core as the building wakes up.
- **Fail:** SPARROW dead in the finale = the failure ending, full stop. No
  partial mercy in M10.
- **Twist:** Vale knows. Mid-meet, conversational, without raising his voice:
  "…and if anyone is listening — and someone is always listening — they
  should ask their supervisor about Cicero. The *first* Cicero." He then
  offers the room the deal that becomes Ending C. He is talking to the table;
  he is negotiating with *you*.
- **Story:** endgame branch — the final choice screen (the reel, the press,
  the deal) resolves per doc 04 §6.
- **New:** nothing new — mastery. The finale earns its difficulty from
  composition, not from novelty. (This is a deliberate 1991 design value.)
- **Tape/Ch:** 3:00 / 4.

---

## Campaign-wide notes

- **Persistent channels:** wires survive between missions where fiction
  allows (M02's cigarette machine pays out through M05). Between-mission
  "wire room days" are compressed into the Case Board screen: 2–3 transcript
  fragments arrive as mail between ops, chosen by which channels the player
  kept alive. Cheap (text), enormous continuity payoff.
- **Consequence flags** (the campaign's memory, all booleans — cheap):
  `photo_blown_m02`, `trace_left_m03`, `deacon_burned`, `carini_burned`,
  `uncle_confronted`, `muran_owned`, `press_contact`, `abort_obeyed`,
  `reel_1968_lost`, plus counts state. Every flag is referenced by at least
  two later missions or an ending; no orphan consequences.
- **The difficulty spine:** tape 6:00→2:00, channels 1→4, and moral cost
  rising as mechanical novelty falls. Act III adds no new systems — pressure
  comes from what the player now understands.
- **AGA/enhanced version** adds two side operations (M4.5 "The River
  Safehouse" — protecting DEACON overnight, defensive surveillance; M8.5
  "The Press Room" — counter-surveilling the *Beacon* to find who's watching
  Adler), plus extended Bench sessions. Core 10 never depend on them.
