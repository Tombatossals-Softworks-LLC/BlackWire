# 15 — The Director's Cut Proposal

**Document status:** the final decision document. Everything here is
decided, not suggested. Details live in docs 00–14; this page is the
contract.

---

## The decisions

| | |
|---|---|
| **Final title** | **BLACK WIRE: The Cicero Tapes** |
| **One-sentence pitch** | You are the voice in a young agent's ear and the ear on a corrupt city's most dangerous conversations — and you can never listen to both at once. |
| **Genre** | Tactical surveillance thriller (command-stealth × attention-management × casework) |
| **Setting** | Chicago, February 1988 — sodium light, analog tape, a machine reassembling itself |
| **Player role** | Case Agent Kessler, callsign NEST — the handler in the van |
| **Core loop** | Brief → the braid (floor orders ⇄ wire monitoring under a finite tape economy, van heat overhead) → the Wire Bench → the Case Board → consequence |
| **Signature mechanic** | **The tape economy** — record everything and run dry; record nothing and own a beautiful empty case |
| **Spectacular minigame** | **The Wire Bench** (Meridian 5-40): clean, splice, certify — certify wrong and you've manufactured evidence |
| **Campaign** | Ten authored operations in three acts (the circuit → the table → the root), 8-count indictment, consequence flags, three endings + the failure epilogue |
| **Technical approach** | C + targeted 68000 asm (vbcc/vasm/vlink), portable host-tested core, BWAD streaming, ptplayer — ratified as built |
| **Art direction** | Equipment, weather, paper · the ratified 16-colour dual-phosphor palette · one-red rule · the wire motif everywhere |
| **Audio direction** | 3 motifs, 12 MODs authored for channel decimation, 30 SFX, murmur-voice technique, **the silence policy** |
| **Vertical slice** | Slice 2 "Night One" — M01 rebuilt around the braid, 6 acceptance tests + the whisper test (doc 14 Part A) |
| **Roadmap** | M3′ slice → M4′ systems → M5′ casework freeze → M6′ campaign alpha → M7′ audio/art → M8′ tuning → M9′ hardening → M10′ gold; AGA post-gold |

## Top 10 reasons this could become a legendary Amiga game

1. **An unowned fantasy.** No Amiga game ever made *listening* the verb.
2. **The tape economy** — a one-page rule that generates dilemmas forever.
3. **The Bench** — a minigame that is also the story's delivery mechanism
   and the platform's showpiece (Paula sells it; the imagination closes it).
4. **The braid** — two cheap systems interleaved into constant pressure,
   perfectly sized for a 7 MHz 68000.
5. **SPARROW** — a partner with a surname, a neighborhood, and the right
   to say no; the era had nothing like him.
6. **"Win the mission, lose the case"** now has a body: counts, custody,
   contradiction, a defense lawyer implied in every screen.
7. **A twist the player performs** — the 1968 reel is cleaned by the
   player's own hands at the game's own signature device.
8. **Engineering already proven** — bootable ADF, verified budgets,
   deterministic harness, winnability CI. The risk that kills most Amiga
   dreams is already retired.
9. **Silence as production value** — the cheapest spectacular decision on
   the platform, and ours is systemic, not scripted.
10. **Replay with teeth** — failure-is-canon, four modes, IA ironman,
    deterministic seeds, and endings gated by *how well you listened*.

## Top 10 risks that could ruin it

1. **The braid doesn't gel** — floor and wire feel like alternating chores.
   *Mitigation: Slice 2's whisper test is a hard gate; text-mode wire proof
   before art.*
2. **Bench feel misses** — if the reels don't sing, the box lies.
   *Mitigation: doc 13's hill #1; polish weeks pre-approved.*
3. **Transcript writing volume** — ten missions of wire script is a book.
   *Mitigation: writing starts at M4′; the register is terse by design.*
4. **Two-hands input alienates joystick purists.** *Mitigation: full menu
   parity, PATROL slack, slice usability pass.*
5. **Tuning trust/refusal wrong** — one unfair refusal and "partner"
   becomes "bug." *Mitigation: ≥70%-right target measured on the harness.*
6. **Story overreach** — a conspiracy plot drowning a systems game.
   *Mitigation: story enters through tickers, tape, and mail — never
   cutscenes; the flag list is the whole plot interface.*
7. **Scope regression** — someone re-proposes driving/disguises/dialogue
   trees. *Mitigation: doc 13 is law; re-read §5.*
8. **False-evidence frustration** — players feel cheated by detonations.
   *Mitigation: confidence tells are honest; uncertified is always safe;
   Carini's notes teach before they punish.*
9. **Disk/memory creep at M6′** — ten authored missions outgrow budgets.
   *Mitigation: per-mission caps already enforced by the compiler; the
   guard build (512 KB-chip-only) runs monthly.*
10. **The ending problem** — three endings from real campaign state is
    combinatorially fragile. *Mitigation: endings read only counts + 5
    flags + trust band; M8′ dedicates a pass to playing all three from
    twenty seeds.*

## Final recommendation as creative director

Green-light the Director's Cut. The audit found a project with the rarest
inversion in this hobby: the *hard* part — a disciplined, verified,
shipping-grade A500 engine — is done, and the *soft* part — a game worth
that engine — is not. This proposal spends no meaningful new hardware
budget: it spends design courage. Retitle it, hand the player the tape,
build the Bench, name the boy, write the city, and cut everything else.

Build Slice 2. Run the whisper test. If a stranger says *"you're
listening,"* finish the game exactly as specified here — and in some other
1991, this is the box the magazines put on the cover.

— The Director
