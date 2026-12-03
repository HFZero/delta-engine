# Articulation catalogue: IRCAM Solo Instruments 2 and modelled instruments

Status: research draft, 2026-12-03. Written for the DELTA DAW part model (per-note articulation, one expression lane).
Nothing here was run on hardware. Items marked **UNVERIFIED** must be checked on the Mac before they become contract.

## 1. Goal and requirements (Owner, 2026-12-03)

- A part is one complete player (e.g. "flute 1"), not 20 MIDI tracks. Each note carries an articulation; the engine picks the sound source.
- Extended techniques play automatically from IRCAM; conventional playing comes from the modelled instrument.
- One expression lane per part, on the same controller for modelled and IRCAM sources.
- All instrument reverbs off (Acoustics owns space). Maximum dynamic range. Timbre changes must be driven by modulation/expression, not velocity, in transition patches.
- Harp (VSL, maybe Spitfire) and harpsichord are not in IRCAM.

## 2. IRCAM Solo Instruments 2 (UVI), from the official manual (v2.0)

Source: UVI Soundbank Manual, IRCAM Solo Instruments 2. I read pp. 1-67 verbatim; **NOT read:** rest of Playing Techniques (pp. 67-72), Preset List (pp. 73-75), Multiphonics List (pp. 76-77).

### 2.1 Instruments (16; sounding range, middle C = C4)
Flute C4-C7 · Oboe Bb3-G6 · Clarinet Bb D3-F6 · Bassoon Bb1-Eb5 · Alto Sax Db3-A5 · French Horn B1-F4 · Trumpet F#3-Bb5 · Trombone E2-D5 · Bass Tuba F1-C4 · Accordion E1-A7 · Guitar E2-E5 · Harp C1-G#7 · Violin G3-G7 · Viola C3-C6 · Cello C2-A5 · Contrabass E1-G4.
Mutes: oboe/bassoon/horn/tuba sordina; trumpet cup, harmon, straight, wah-wah; trombone cup, harmon, straight, wah-wah; violin/viola/cello/bass con sordina, plus piombo (lead) variants. Not in IRCAM: harp variants beyond this one, harpsichord, English horn, piccolo, bass clarinet, soprano/tenor/bari sax.

### 2.2 Techniques per instrument (extended ones in bold)
Common to all winds/strings: ordinario (3 dynamic layers, almost no vibrato), sforzando/fortepiano, staccato, trills (maj/min 2nd), note durations (0.5 s, 1 s), crescendo / decrescendo / cresc-decresc transitions, chromatic scale, quarter-tone ordinario (ordinario-1q).

- **Flute:** aeolian, aeolian<->ordinario, flatterzunge (+ transitions), **jet whistle, key click, tongue ram, whistle tones (+sweeping), play-and-sing (unison / glissando), harmonic and discoloured fingering, pizzicato, multiphonics**.
- **Oboe:** vibrato, flatterzunge, double trills, **blow without reed, kiss, key click, lip glissando (up/down, slow/med/fast), harmonic and discoloured fingering, multiphonics**, con sordina.
- **Clarinet:** aeolian, flatterzunge (+high register), glissando (slow/med/fast), **key click, multiphonics**, high register.
- **Bassoon:** vibrato, flatterzunge, **throat glissando (up/down), blow without reed, key click, harmonic fingering, multiphonics**, con sordina.
- **Alto sax:** aeolian, flatterzunge, double tonguing, glissando, **slap (pitched / unpitched / exploding), bell movement (down-up, left-right), bisbigliando, play-and-sing (unison / M2 / glissando), backwards, harmonics glissando, kiss, blow without reed, key click, multiphonics, harmonic and discoloured fingering**.
- **Horn:** cuivre (+transitions), flatterzunge (+stopped), **stopped, open<->stopped, slap pitched**, con sordina.
- **Trumpet:** cuivre, flatterzunge, mutes (cup, harmon, straight, wah-wah open/closed/transitions), **embouchure glissando, half-valve glissando, harmonics glissando, pedal tone, vocalize on harmonics, increasing intervals legato, slap pitched**.
- **Trombone:** cuivre, flatterzunge, glissando, mutes (as trumpet), **no mouthpiece, pedal tone, slap pitched**.
- **Bass tuba:** cuivre, flatterzunge, glissando, **growl, buzz, breath, blow, inhaled, kiss, speak into instrument, filtered by voice, percussion embouchure, slap, exploding slap, play-and-sing (5 intervals), pedal tone, bisbigliando, multiphonics**.
- **Accordion:** register combinations (DBL1-5), **bellows shake, breath, difference tones, key click, tap on body, backwards**.
- **Guitar:** pizzicato, sul ponticello, sul tasto, **dedillo, rasguado, Bartok pizzicato, harmonic fingering, slide, bottleneck, scratch with nail, tap on body/with stick, drum effect, bell effect, behind the frog**.
- **Harp:** ordinario soft/hard, damped, xylophonic, bisbigliando, **glissando (fingers / stick / pedal / nail / near board), near the board, near the pegs, harmonic in wood, tap, scratch, buzzing pedal, clusters, tremolo with fingertips**.
- **Violin / Viola / Cello / Bass:** non-vibrato, tremolo, pizzicato (secco, l.vib, **Bartok**), sul tasto, sul ponticello (+tremolo, +transitions), pressured<->ordinario, **col legno battuto/tratto, artificial harmonics (+tremolo), natural-harmonic glissandi (up/down, 3 speeds), behind the bridge, behind the fingerboard, on the bridge, on the tailpiece, on the tuning pegs, hit on body, on the frog (viola/cello)**, mutes (sordina, piombo). String select (G/D/A/E) keyswitches on the string family.

### 2.3 How techniques are selected
- Each instrument has **keyswitch layers** ("Classical KS", "Extended KS", "Transitions KS", sub-menus such as Trills, FX, Finger Modes, Glissando Menu), offered as separate presets; the Owner's template loads each as its own part (section 5). Keyswitch note numbers are listed per instrument in the manual (pp. 10-49) and differ by instrument and layer. The same note number means different things in different layers, so the engine must track the active layer.
- Convention: keyswitches 60 = C3 (same as the UVI Workstation and Cubase; see `delta-midi/docs/active-integration/11_REMOTE_ARTICULATION_MAPS_AND_PRESET_CARDS_DRAFT.md`). The manual's instrument ranges use 60 = C4.
- Some items open "menus" (Multiphonics Menu, Glissando Slow/Medium/Fast Menu), i.e. a second selection step. **UNVERIFIED:** whether a menu entry can be chosen by one keyswitch note or needs a second one; check on the Mac.
- Manual typo to watch: trombone Mute Straight and Mute Harmon list different notes on pp. 29 and 30. Verify on the instrument.
- Transposition lines in the manual (clarinet, alto sax, horn, guitar, bass) are score hints only, not MIDI transposition.

### 2.4 Controls (UI page 8-9) and what the manual does not say
- Play modes: Polyphonic, Monophonic, Legato, Poly Legato, Portamento, Poly Portamento (+ Portamento On Pedal, Range, Time, Auto).
- Expression mode: Velocity / Modwheel / Poly Aftertouch / MPE. Dynamic Amount and Curve remap the chosen source. Timbre "Color". Equalizer +-15 dB. **IR Reverb block with Power, Dry, Wet** (this is the reverb to switch off).
- **NOT in the manual text read:** any CC numbers, microphone controls, RAM figures, the velocity-versus-crossfade mechanism. The default expression mode is therefore a Mac check item (the template parts named `KSWh` suggest the wheel is used): set Expression = Modwheel (CC1) or the closest option and measure whether the unified CC scheme can drive it. Disk: 10.53 GB.

## 3. Modelled instruments

Facts below are from public reviews (2012 and 2019) and a vendor knowledge-base page; they may be out of date. The Mac files `delta-m1/HORN_CONTROLS.md` and `FLUTE_CONTROLS.md` are the authoritative CC tables and were not reachable from this session. The Owner's decision of 2026-12-03 for UVI Acoustic Samples instruments is: CC1 vibrato, CC11 dynamics/breath, mics CC109-112, Virtual Space CC113, EQ CC88-90, other controls CC14-18 and CC20-31; CC91/93 and CC102-108 are taken by script/preset.

| Family | Instruments | Articulation selection | Main controllers |
|---|---|---|---|
| Sample Modeling (Kontakt) | Trumpet, Trombone (+valve, bass), Horn/Tuba, Mr Sax A/T/B, Ms Sax S, Flutes, Cello/strings (our M0 cello) | Keyswitches (trombone: falls, doits, growl, flutter, wah, five mutes; horn: sforzando, falls), automatic legato and portamento by note overlap | CC11 dynamics (needs CC11 before notes, as found in M0), mod wheel vibrato. Other CCs UNVERIFIED |
| Audio Modeling SWAM | Flutes (piccolo to bass), clarinet, double reeds, saxes (soprano to bari), solo strings (violin to bass) | Keyswitches plus GUI items mapped to CC (falls, overblow, growl, flutter, strings: arco, pizz, col legno, harmonics, tremolo, sordino) | CC11 or CC7 dynamics, CC2 breath; all remappable on the SWAM MIDI Mapping page. Two legato modes (glissando / expressive) |
| UVI Acoustic Samples | Horn, flute, alto sax, others | Per DELTA decision, see CC scheme above | CC1 vibrato, CC11 dynamics |

Not established: which of these products the Owner owns in which version, and whether SWAM alto sax or the Acoustic Samples alto sax is used. The Owner named "Acoustic Samples alto sax"; I did not find its CC table. **UNVERIFIED.**

## 4. Mapping IRCAM techniques to modelled instruments (proposed rule)

A note's articulation is a token in a small DELTA vocabulary:
- **Core (modelled instrument plays it):** ordinario/sustain, legato, staccato, sforzando, trill, vibrato, tremolo (strings), pizzicato (strings), muted (where the modelled instrument has mutes).
- **Extended (IRCAM plays it):** everything in bold in 2.2 plus per-instrument transitions that the modelled instrument cannot do (sul pont <-> ordinario, flatterzunge transitions, etc.).
The part keeps one expression lane. For a modelled note the lane drives CC1/CC11 as per the unified scheme. For an IRCAM note the engine must translate the same lane into IRCAM's expression source (mod wheel mode, **UNVERIFIED** CC) so a phrase does not jump in level when it switches source.
Level matching between sources is a one-time calibration per instrument (a gain offset stored with the token), measured from sustained ordinario at equal CC value.

## 5. How IRCAM is actually split, and what that means for RAM (revised after the Owner's template)

**Correction (2026-12-03):** my first version recommended one IRCAM instance per instrument driven by keyswitches. That is not workable and the Owner's Cubase template shows why. Source: Mac `~/DELTA-Agent-Lab/reaper-discovery/orchestra_map_draft.tsv` (read-only analysis of `vep_2machines_test_template.cpr`, 2026-11-24).

### 5.1 What the template does
**Source:** the Cubase template, which the Owner confirms mirrors the VEP project 1:1 (2026-12-03): a Cubase track = a VEP channel = one UVI part. Winds have 3 keyswitch presets (classical, extended, transitions); strings have many more because the Owner built the template to use as few instances as possible, and the library is still very large. Per-part RAM and load time were not measured.

IRCAM Solo 2 lives in one VEP slot (with the AS library), and **every IRCAM "technique group" is a separate UVI part on its own MIDI channel**: 159 MIDI tracks for 16 instruments. Track names follow `IR2_<inst>_<group>_<mode>`:
- Winds, brass: 3 parts per instrument: `Cls_KSWh` (classical keyswitches), `Ext_KSWh` (extended), `Trns_KSWh` (transitions). Alto sax has a fourth, `Eff_KS`. Trombone also `Trns_Chrom`. Accordion 5, harp 2, guitar 2.
- Strings: 21-23 parts each. `Cls_KSWh`, `Sord_KSWh` (muted), `Trns_*` (Chrom, cresc_to_dim, Ord_to_Press / SP / ST / Trem, SP_to_ST), and **one part per extended technique**: `Ext_AH_ByStr` (artificial harmonics), `AH_Trem`, `BBridge`, `CLeg_Batt`, `CLeg_Trtt`, `Hit_Body`, `NH_Gliss_KS`, `TunPegs`, `PizzBartok_ByStr`, `SP_ByStr`, `SP_Trem`, `ST_ByStr`, `ST_Trem`.
- Tuba: 16 parts, one per extended technique (AltFing, Bisbig, Cuivre, VoxFilt, Flz_PlaySing, Eff, Altiss, Sord, PedTone, PlaySing, QtrTone, SglTng, Slap).
- Suffixes: `KSWh` = keyswitch part also driven by wheel (mod wheel expression, **UNVERIFIED** reading), `KS` = keyswitch only, `ByStr` = "by string" mode (string choice per note).
- The modelled libraries are the opposite: one part per instrument voice (AS winds/brass: 33 and 18 channels on one port; SM strings 41), articulation inside the instrument.
- A single VEP port has 16 channels, so one string instrument (21 parts) spans two ports.

### 5.2 Why one instance per instrument does not work (what is known, what is inferred)
Known: the Owner states it cannot be done that way, and his template uses one part per technique group. Known from the manual: each preset exposes one keyswitch layer map (pp. 10-49), the same note number means different things in the Classical, Extended and Transitions layers, "ByStr" modes keep string-select state, and menu entries need a second selection. The manual also says a MIDI note can switch layers, so one preset could in principle be keyswitched, but a keyswitch must arrive before the note and changes the layer for everything sounding, which breaks overlapping notes with different techniques (a legato line with a sul pont note on top). **This reason is my inference; confirm it with the Owner.** The robust rule either way: **send each note to the part that holds its technique**, which gives per-note, overlap-safe selection.

### 5.3 Consequences for Delta (proposal)
1. **Articulation -> part routing table per instrument** in the DELTA Registry (the token for a player maps to a set of parts), derived from the template: e.g. `Vc` + `sul_pont` -> `IR2_Vc_Ext_SP_ByStr`. The engine, not the user, picks the part per note. Winds need only 3 parts per instrument (Cls/Ext/Trns), so the routing table is small there and large only for strings. The per-note keyswitch then is only the part's internal setting (string select, etc.).
2. **The cost is RAM**: a string player is about 22 parts, 16 instruments are 159 parts. I have no per-part RAM measurement (the manual gives none; disk 10.53 GB for the whole library). **Lazy loading is the main lever:** Delta knows from the score which articulations a part uses, so it loads only the parts that appear (always `Cls` and `Trns` as needed; extended parts on demand). Loading time of a part is the other unknown.
3. **One expression lane:** every part of one player receives the same CC lane (the wheel/CC the `KSWh` parts follow, matched to CC1/CC11 of the modelled instrument). Parts that are not sounding need no data.
4. **Do not duplicate what modelling does.** Classical IRCAM parts (`Cls`, `Sord`, many `Trns`) overlap with the modelled instrument. Candidate rule: load IRCAM only for `Ext_*` parts and for transitions modelling cannot do; load `Cls` only for instruments with no modelled equivalent (accordion, guitar, harp, tuba, English horn is absent anyway).
5. **To measure on the Mac before fixing the design:** RAM and load time per part (cello: `Cls`, one `Ext_SP_ByStr`, `Trns_Ord_to_SP`); whether a part that is loaded but silent costs CPU; whether the 16-channel-per-port limit applies inside the Delta engine (it should not: the engine addresses parts directly, no VEP).

## 6. Free/downloadable libraries with extended techniques

Licence summary, with confidence. Delta is commercial and the Owner's music is commercial, so two questions matter: (A) may music made with the sounds be released commercially, (B) may the samples ship inside Delta.

| Library | Extended techniques | Licence as stated on its page | A: music | B: ship in Delta |
|---|---|---|---|---|
| OrchideaSOL (IRCAM Studio On Line subset, 14 instruments, 13,265 notes, mono 44.1k/16) | **Yes**: mutes and many extended techniques (same family as IRCAM Solo) | Audio under the **Ircam Forum License** (registration on Ircam Forum), metadata CC BY 4.0 | **UNVERIFIED**: page says use "for creative purposes" if compliant; licence text not read | **UNVERIFIED, assume NO** until the Forum licence is read |
| University of Iowa MIS | Few (arco, pizz, vibrato / non-vibrato; more techniques announced) | "may be downloaded and used for any projects, without restrictions" | Yes (wording) | Not stated; ask the university |
| Sonatina Symphonic Orchestra | Some (col legno, tremolo, harmonics, spiccato) | CC Sampling Plus 1.0 (text not read); some source samples of unclear origin | Probably yes | **UNVERIFIED**, origin risk |
| VSCO 2 Community Edition | Mostly conventional | **CC0** | Yes | Yes |
| Versilian Community Sample Library (VCSL) | Broad instrument range, mostly conventional articulations | CC0 | Yes | Yes |
| Philharmonia Orchestra samples | Not stated | Free for use in commercial works; **may not be sold or provided as samples or a sampler instrument** | Yes | **NO** (a sampler is exactly what Delta would be) |
| Karoryfer "Vengeful" strings (Cello, Viola, Violin, Bass) | **Yes: "wide range of extended techniques"** | Marked "Commercial" (paid) on the SFZ list; terms not read | Paid licence | Not for free redistribution |
| Karoryfer CC0 strings (Bigcat Cello, Meatbass, String Cyborgs...) | Little | CC0-1.0 | Yes | Yes |

Conclusion: the only broad extended-technique source that is free is OrchideaSOL, and its licence is the gating question. If the Ircam Forum licence permits commercial music but not redistribution, it can be a **private source for Bartek's own sessions** (like IRCAM Solo itself), not something Delta bundles. Delta must not ship any non-CC0 library inside its installer without a separate written licence. For shipped content only CC0 (VSCO, VCSL) is clearly safe.
Next step for licence certainty: read the Ircam Forum licence, the CC Sampling Plus 1.0 text, and the Karoryfer terms.

## 7. Decisions needed from Bartek

1. Confirm the vocabulary split in section 4 (core vs extended) and that the engine, not the user, routes a note to IRCAM.
2. Accept the part-per-technique routing with lazy loading (section 5) and a measured trial on the Mac (cello parts).
3. Name the exact modelled alto sax and flute/oboe/clarinet products in the template (SWAM or Acoustic Samples or Sample Modeling).
4. Decide whether to chase OrchideaSOL: register with Ircam Forum and read the licence (private use only unless the licence says otherwise).
5. Set IRCAM reverb off and expression = mod wheel in the saved state for every IRCAM instance (Mac action).

## 8. Per-instrument matrix: modelling, IRCAM, and what else exists beyond IRCAM

Scope rule (Owner, 2026-12-03): do not duplicate simple techniques. "Beyond IRCAM" lists only what IRCAM Solo Instruments 2 does not have, according to the technique lists in section 2.2.
Modelling column: only what the sources in section 3 state; the unified CC tables on the Mac are authoritative and not yet merged here. **UNVERIFIED** = needs the Mac.

| Instrument | Modelling gives (continuous, legato, vibrato, dynamics) | IRCAM adds (extended) | Beyond IRCAM (found so far) |
|---|---|---|---|
| Flute | SM Flutes / SWAM flutes (piccolo to bass), UVI AS flute: CC1/CC11, legato, vibrato | aeolian, flatterzunge, jet whistle, tongue ram, whistle tones, play-and-sing, multiphonics, key click, pizzicato | Nothing free. Geidai Flute DB (Tokyo Univ. of the Arts) techniques are all inside IRCAM's list; licence CC BY-NC-ND |
| Oboe / English horn | SWAM double reeds (oboe, English horn, bassoon, contra): continuous, legato | multiphonics, blow without reed, kiss, lip glissando, double trills, key click | none found. IRCAM has no English horn |
| Clarinet | SWAM clarinets (Bb, bass): continuous, glissando 18 st | aeolian, flatterzunge high register, glissando, multiphonics, key click | Elastic Sounds Clarinets (paid, technique list not read) |
| Bassoon | SWAM double reeds | throat glissando, blow without reed, multiphonics, harmonic fingering | none found |
| Alto sax | UVI AS / SWAM / SM sax: continuous, falls/growl/key noise (SWAM, SM) | slap (3 kinds), bell movement, bisbigliando, play-and-sing, backwards, kiss, multiphonics | Elastic Sounds tenor sax only (paid); not alto |
| Horn | SM Horn, UVI AS horn: sforzando, falls via keyswitch | cuivre, stopped, open<->stopped, flatterzunge, slap | none found |
| Trumpet | SM Trumpet: dynamics CC11, mod-wheel vibrato, mutes | mutes (cup/harmon/straight/wah-wah + transitions), half-valve, embouchure and harmonics glissando, pedal tone, vocalize on harmonics | T-IPT (IRCAM + Paris 8): valve noises, glissandi, trills, 25 techniques, list not read; CC BY-NC 4.0, research data, not a sampler |
| Trombone | SM Trombone: falls, doits, growl, flutter, wah, five mutes, valve/bass variants | mutes, no mouthpiece, pedal tone, slap, glissando | none found |
| Tuba | SM Horn and Tuba package | growl, buzz, inhaled, speak into instrument, filtered by voice, percussion embouchure, play-and-sing (5 intervals) | none found |
| Violin | SWAM Solo Strings (arco, pizz, col legno, harmonics, tremolo, sordino, polyphonic hold); SM strings (our cello) | non-vibrato, pressured, sul pont/tasto + transitions, col legno, artificial harmonics, harmonic glissandi, behind bridge/fingerboard, on tailpiece/pegs, Bartok pizz, hit on body | **Elastic Violin ET (paid, $99.95):** spiccato, ricochet (3 speeds), seagull effect, pizzicato tremolo, guitar-pick pizzicato, artificial harmonic trills (3rds/4ths/5ths), pizzicato left-hand. **Neo Strings (paid):** extreme sul pont/tasto, pont-tasto cycles, erratic trems, erratic vibrato. Spiccato/ricochet are not in IRCAM at all |
| Viola | SWAM strings | as violin + on the frog | Neo Strings (as above) |
| Cello | SM cello (M0, CC11 first), SWAM | as violin + on the frog | **Elastic Cello ET (paid, $99.95):** aleatoric sounds, creak, chops, ricochet, seagull, ponticello tremolo crescendos, tremolo glissandi, rapid glissandi, long sul pont pulls, artificial harmonic fourths trills. **Sonora Poiesis Cello (paid):** 43 textures: circular bowing, flautando, octave harmonics, rhythmic "motions" reiterations |
| Contrabass | SWAM strings | as violin | Neo Strings (as above) |
| Harp | not IRCAM-modelled; VSL harp (and maybe Spitfire) in the Cubase template | IRCAM harp: damped, xylophonic, glissando (fingers/stick/pedal/nail), near board/pegs, harmonic in wood, tap, scratch, buzzing pedal, clusters | none found |
| Accordion / Guitar | none modelled | bellows shake, difference tones, tap on body / dedillo, rasguado, slide, bottleneck, scratch, drum effect | none found |
| Harpsichord | sampled library in template (not in IRCAM) | not available | none found |

### 8.1 What the search found, honestly
- **Free university data does not go beyond IRCAM.** TinySOL is ordinario only (CC BY 4.0). OrchideaSOL is the same recordings as IRCAM Solo's older source (Ircam Forum licence). Geidai Flute DB (11 techniques, all in IRCAM's flute list, CC BY-NC-ND) and T-IPT trumpet (CC BY-NC) are research datasets for recognition, not sampler libraries, and non-commercial. Recommendation: do not use them as sound sources.
- **What actually goes beyond IRCAM is commercial and concentrated in strings:** spiccato/ricochet/jete-family bowing, seagull, creak, chops, aleatoric, guitar-pick pizzicato, artificial-harmonic trills, bow-position cycles and erratic modulation. Winds, brass, harp: IRCAM is already the broadest source I could find.
- **No ensemble- or university-made sample library was found** in the pages I could read. This is not proof that none exists: the VI-Control thread on extended string techniques and the Nick Torretta wind pages could not be loaded. Leads still to try: that thread, and direct contact with the IRCAM Forum, Geidai (Brochec) and McGill groups, who build datasets and may share sampler material.
- Commercial libraries here are Kontakt products. Licence terms for redistribution are not stated; assume "own use only" and no bundling in Delta.

### 8.2 Candidate additions, in order of value to the Owner
1. Elastic Sounds Cello and Violin Extended Techniques (about $100 each): the techniques IRCAM lacks, all in bowed strings. Kontakt 6.8+, runs in our Kontakt host.
2. Insanity Neo Strings (solo violin/viola/cello/bass, 7 extended/FX articulations, 14.4 GB): bow-position modulation, erratic trems.
3. Sonora Poiesis Cello: textures only, lower priority.
Check before buying: our engine hosts Kontakt 8 (M0), so Kontakt-only libraries are loadable. Their articulation selection (keyswitch vs UI) is **UNVERIFIED**.

## 9. Ensemble strings (chamber and symphonic) and the vendor-neutral model

Status: draft, 2026-12-03. Sources: Cubase template map (`orchestra_map_draft.tsv`, inventory only, not design), Sample Modeling product page, Pulse Audio product page. **Spitfire Frozen Strings, Intimate Strings and the VSL patches could not be read from this session; their rows are inventory from the template only.** Nothing was run on hardware.

### 9.1 Design rule (Owner, 2026-12-03): the model is open, libraries are only profiles

The composer works with **one vocabulary and one set of mechanics**, whatever is loaded: Sample Modeling, SWAM, IRCAM, VSL, Spitfire, a sampled solo violin with 30 keyswitch articulations, another composer's library, or a future AI-generated model. Library knowledge lives only in a **profile** (adapter), never in the score or the engine core.

1. **Technique vocabulary (DELTA, vendor-free).** A small open set of tokens (ordinario, legato, staccato, spiccato, ricochet, pizzicato, col legno, tremolo, sul pont, sul tasto, harmonic, flautando, sordino, sweep, glissando, aleatoric/texture...) plus the ability to add tokens. A token says what the music asks, not which patch makes it.
2. **Player/section unit.** A *performer* is a whole player (solo) or a whole section (chamber, symphonic). The score addresses the performer and the technique token, never a patch or channel.
3. **Profile per instrument or library.** Declares: (a) which tokens it can play and how well (native / approximated / unsupported); (b) how a token is selected (keyswitch note, CC value, separate patch/part, parameter, none for models); (c) overlap safety: whether the selection is per-note-safe or global state (keyswitch changes everything sounding), which decides whether a note needs its own part (as IRCAM does, section 5); (d) expression mapping: lane CC1 vibrato, CC11 dynamics onto the instrument's real controls; (e) level offset and size/divisi control; (f) load cost (RAM, load time, which parts are needed).
4. **Resolution when a profile cannot play a token:** nearest-token fallback declared in the profile, otherwise route to another layer of the same performer (the IRCAM rule of section 4), otherwise play ordinario and report it. The composer sees the fallback, nothing is silent.
5. **A sampled solo violin with 30 keyswitches is a normal profile:** a table token -> keyswitch note (or part), nothing else. Import path: a profile can be written by hand or generated from a library's keyswitch list. An AI-generated instrument declares the same fields (tokens it can render, controls it exposes) and plugs in the same way.
6. **Layers.** A performer may hold several profiles at once (modelled base + texture/extended layers), summed before the reverb, as already proposed for solo instruments. The token decides the layer.

Open: the exact profile file format (JSON in the Registry beside the token, proposed), who owns the vocabulary (delta-midi contract, proposed), and how many tokens ship in v1.

### 9.2 Inventory: what the template holds for ensemble strings

| Source (template prefix) | Folder in template | What it is | Parts |
|---|---|---|---|
| Sample Modeling strings (`SM_`) | STRINGS_SM | Modelled strings, see 9.3 | 41 |
| BBC Symphony Orchestra strings (`BBC_`, Spitfire) | BBC_ORCHESTRA/STRINGS_BBC | **Dropped: the Owner no longer uses BBC (2026-12-03). Inventory note only; not carried into Delta** | 10 |
| Liikkuva Strings (`LIK_`), Pulse Audio | TEXTURES/Liikkuva \| PULSE | **This is the "Likuwa Strings"**: Scandi/Nordic string textures, Kontakt 10 GB | 29 (15 high, 14 low) |
| Spitfire Frozen Strings (`FS_`) | TEXTURES/Frozen Strings_SFA | Textural strings | 12 |
| Spitfire Intimate Strings (`IS_`) | TEXTURES/Intimate Strings_SFA | Small intimate section | 8 (+ `HalfSec`) |
| VSL free strings (`EO2_` and `HFI_` prefixes, folder VSL_A) | VSL_A | Traditional patches. Names found: `EO2_ChVln`, `EO2_App_Vln`, `EO2_App_Str`, `EO2_Syn_Str1_All`, `EO2_Syn_FxStr1`, `HFI_VlnRuns`, `HFI_CelStr`. **The product behind `EO2`/`HFI` is not identified; confirm the real names** | ~7 |

IRCAM strings (21-23 parts each, section 5) and VSL/Spitfire harp are covered elsewhere.

### 9.3 Sample Modeling strings: chamber and symphonic

Product page (Solo, Chamber & Ensemble Strings): three modes. **Solo**: one player each of violin, viola, cello, double bass. **Chamber**: violins 1st/2nd, violas, cellos, basses, "from four solo instruments up to a small section". **Ensemble**: the same five sections "from a medium size ensemble to a very large strings orchestra". A continuous CC sets group size from small (4 players) to large (up to 16) in Chamber and Ensemble. Sound is real-time modelled from anechoic recordings; techniques (pizzicato, harmonics, col legno, bichords) by keyswitch; legato, portamento and glissando follow velocity between notes; martele/staccato/spiccato via attack-type and release parameters; runs, trills and ostinatos are automatic. The page gives no CC or keyswitch numbers (the Mac files and the M0 cello experience are authoritative: CC11 before notes, **UNVERIFIED** for sections).

How the template uses it (structure from track names, ~41 parts):
- `SM_<grp>_Ens` (5): Ensemble sections, one part each. **Symphonic.**
- `SM_<grp>_Ch_SecA/B/C` (15): three Chamber section sets, A and B in the first slot and C in the second. **Chamber**, three separate sets (probably three different section sizes or divisi groups: **ask Bartek**).
- `SM_<grp>_p01...pNN` (21: Vln1 6, Vln2 5, Vla 4, Vc 4, Cb 2): individual players, the "solo desk" use: a solo player in turn. **Chamber/solo.**

Sorting proposal (chamber vs symphonic):
- **Symphonic (large sections):** SM Ensemble (large size), plus the VSL free ensemble patches. Used for the broad conventional bed.
- **Chamber (small groups, individual players):** SM Chamber sets, SM individual players p01+, Spitfire Intimate Strings, VSL `EO2_ChVln`. Used for transparent, soloistic or divisi writing.
- **Textures / extended (no conventional role, add to either):** Liikkuva, Frozen Strings, IRCAM string parts (section 5).

### 9.4 What each gives and what is unique

| Source | Gives | Unique vs SM modelling and IRCAM |
|---|---|---|
| SM Chamber/Ensemble | Continuous expression (CC11 dynamics, vibrato), automatic legato/portamento, size 4-16 players by CC, keyswitched techniques | Smooth legato and live gesture; size as a controller; tiny RAM |
| Intimate Strings | Small sampled section: sustain (con sord, flautando, half-section), shorts, pizz, col legno, harmonics | Intimate sampled character modelling does not give. Names from template only |
| Frozen Strings | Textures: flautando/sord, molto sul tasto, col legno tratto, sul tasto-to-sul pont, no-rosin, harmonic tremolo, brushed spiccato, mandolin pluck | Frozen/ambient sounds; partly overlaps IRCAM sul pont/tasto and col legno but as a section |
| Liikkuva (Pulse Audio) | 14 textural articulations per high/low group: harmonics, molto flautando (plain and bowed vibrato), molto sul pont (bowed vibrato and tremolo), octave sweeps, alternating plucks, ricochet and spiccato "soundscape", sirens, sul pont, sul tasto, tremolo soundscape, varied tremolo. Recorded by a small string orchestra in a church in Zagreb; the page describes it as textural ("movement and evolution"), not as aleatoric | Section-wide effects (sirens, sweeps, soundscape ricochet/spiccato, varied tremolo) that neither IRCAM (solo instruments) nor SM provides as a section. Has its own church ambience, so reverb must be turned off. Selection method (keyswitch or patch) not stated |
| VSL free strings | Traditional, high-quality sustain/staccato/pizz patches | Conventional fallback where SM is unwanted; no extended techniques |

Overlap rule: SM already does sustained legato, vibrato, runs, pizzicato, harmonics and col legno by keyswitch. Sampled libraries are chosen for **timbre** (real section sound) or for **textures**, not to duplicate SM's basic techniques.

### 9.5 Fit with the performer/section model

- **One performer = one section or desk** ("Violin 1, symphonic", "Violin 1, chamber", "Cello solo"). Its profile lists layers: the base layer is the conventional source (SM or VSL/BBC); texture layers (Liikkuva, Frozen, IRCAM) are extra layers for tokens the base cannot play.
- **Section size is a performer property, not a patch choice:** SM sets size by CC; sampled libraries have fixed sizes, so "Intimate" and "BBC" are separate performers, and the composer chooses the performer, not the library.
- **Expression lane:** same CC1 vibrato / CC11 dynamics lane as the modelled solos. For sampled layers the profile maps it to that library's dynamic control (Liikkuva exposes a Dynamic slider and mic position; **CC numbers unknown, read from the Kontakt instrument on the Mac**). A one-time level offset per layer is calibrated at equal CC value.
- **Extended-technique parts keep the "send the note to the part that holds its technique" rule** (section 5.3): Liikkuva/Frozen patches are separate parts, so each texture note goes to its part; no keyswitch conflicts.
- **RAM:** the Owner's decision stands: the whole template stays in RAM; reverbs off in all instruments. Per-part RAM for the string libraries was not measured. **UNVERIFIED.**

### 9.6 To verify before it becomes contract

1. Real names and licences of the `EO2_`/`HFI_` VSL patches; Spitfire Frozen/Intimate technique lists (pages not readable from here).
2. SM section CC/keyswitch numbers and whether the CC11-before-notes behaviour holds for Ens/Ch.
3. Liikkuva selection method and CC list (open the Kontakt instrument).
4. What SecA/B/C mean (sizes, divisi, or different mic/room?).

### 9.7 Decisions needed from Bartek

1. Approve section 9.1 as the model: open technique vocabulary + per-instrument profile (adapter), library-neutral; vocabulary owned by the delta-midi contract.
2. Approve the chamber/symphonic sort in 9.3.
3. Tell what SM `Ch_SecA/B/C` are and what `EO2_`/`HFI_` products are.
4. Decide whether texture libraries (Liikkuva, Frozen, IRCAM strings) are layers of every string performer or of a separate "textures" performer.

### 9.8 Addendum (Owner, 2026-12-03): "SA Symphonix extras" and Symphonic Motions

BBC strings are dropped (the Owner no longer uses them); the BBC row in 9.2 is an inventory note only.

**Inventory from the template** (`SA_` and `SMOT_` prefixes; products **not identified**, the manufacturer names were not read, **UNVERIFIED**):
- **`SA_*` in folder TEXTURES/Swarms | SFA (13 parts).** Probably what the Owner calls "SA Symphonix extras" (to confirm). It is **not a string library**: harp swarm and harp glissando parts by scale or chord (`Hp_Gliss` D7th, maj, maj69, mel_min, WhT, Other), mandolin ensembles (`Mand_Ens`, `Mand_EnsChords`, `Mand_SmlEns`), marimba swarms (`Mar_Swarm`, `Mar_Swarm_SoftExt`), vibraphone swarm (`Vib_Swarm`). Folder naming matches the other `_SFA` texture folders (Frozen, Intimate).
- **`SMOT_*` in folder TEXTURES/Symhonic Motions (2 parts):** `SMOT_AGoodStart`, `SMOT_Simple_SP`. The Owner calls it too complex an instrument.

**How they map onto the model (section 9.1).**
1. **Swarms/glissandi are a single-gesture instrument.** A note triggers a pre-built figure whose pitch content is chosen by the part, not by the technique token: `Hp_Gliss_maj` already encodes the scale. Profile mapping: token `glissando`/`swarm` plus a **parameter** (scale/chord name) that selects the part. The vocabulary needs *parameterised tokens* (token + argument), not only flat tokens. They are texture layers of the harp, mandolin, marimba and vibraphone performers, not of the strings.
2. **Symphonic Motions is a pattern/motion instrument**: one key or phrase starts a moving figure over time (it plays its own rhythm and shape). That does **not** fit the per-note technique model, because the note does not say how it sounds, it starts a process. Proposal: a profile may declare itself **`generative`**; the composer then addresses it as a performer that is *triggered* with a few controls (trigger note, intensity via the expression lane, variant selector), and Delta does not try to translate its output into techniques. Its timing is the library's, so it follows the transport clock (tempo sync **UNVERIFIED**) and is excluded from per-note articulation routing and from the "same mechanics" promise. It is treated as a texture source routed to the section bus like any other layer.
3. **The same class covers future AI-generated or procedural instruments:** a generative profile declares trigger, parameters, and whether it is tempo-synced. This is a requirement for the open model, so worth confirming as a profile type.

**To verify:** identify the products behind `SA_` and `SMOT_`; what Symphonic Motions' two parts do (clock sync, what the controls are); whether `SA_` is the Owner's "Symphonix".

### 9.9 Prefixes decoded from `master_registry_taxonomy.yaml` (Owner, 2026-12-03)

Source: Mac `Orchestral_Taxonomy_System/registry/master_registry_taxonomy.yaml` (V_Set vendors, L_Set libraries, S_Set section sizes). This supersedes the guesses in 9.2, 9.3 and 9.8; profiles are built on these registry tokens.

| Template prefix | Registry token | Meaning |
|---|---|---|
| `SM_` | V `SM` | Sample Modeling (vendor) |
| `Ens`, `Ch`, `Solo`, `Div`, `Tutti`, `Sml`, `Big` in track names | S_Set | Section size/scale. `SM_<grp>_Ens` = Ensemble (symphonic), `_Ch_` = Chamber |
| `SecA/B/C` | S_Set `A/B/C` | "A/B/C Section": three named sections of the Chamber size class (separate sections, e.g. for divisi), not three sizes or mic setups |
| `SA_` (Swarms parts) | V `SFA` (Spitfire Audio), L `SWRM` | Swarms (the folder is "Swarms \| SFA"). Template track prefix `SA` is not in the registry as such; the registry vendor token is `SFA` |
| `SMOT_` | L `SMT` | Symphonic Motions (Spitfire Audio, per the folder) |
| `FS_`, `IS_` | L `FS`, L `IS` | Frozen Strings, Intimate Strings (Spitfire Audio, folders `_SFA`) |
| `LIK_` | L `LIK`, V `PLSA` | Liikkuva, Pulse Audio |
| `HFI_` | L `HFI` | Hello Free Instruments (a library; its vendor is not in V_Set) |
| `EO2_` | L `EO` | Epic Orchestra (vendor not in V_Set; "2" read as version, UNVERIFIED) |
| `BBC_` | V `BBC` | Dropped by the Owner, not carried into Delta |

Consequences: (1) the `EO2_`/`HFI_` "VSL free strings" are Epic Orchestra and Hello Free Instruments; the Owner's "free VSL" claim and these vendors' licences still need confirming. (2) Registry tokens (vendor, library, instrument, section size) are the keys for profiles; a profile is addressed as vendor + library + instrument + section. (3) `SA_` should be normalised to `SFA` when the template becomes data. (4) Techniques for these libraries are not in the registry sources read here beyond names; unchanged.

### 9.10 Decision (Owner, 2026-12-03): textures are both a layer and a standalone player

Texture libraries (Liikkuva, Frozen Strings, IRCAM string extended parts, swarms) can be (a) an extra layer of any string performer, used for tokens the base cannot play, and (b) a **standalone texture performer** that plays on its own with no conventional base. A profile must therefore not assume it has a base layer. Still open: acceptance of the vocabulary + profile model of 9.1 (the Owner asked for it to be explained; awaiting his yes or no).

### 9.11 Decision (Owner, 2026-12-03): the vocabulary is the existing taxonomy; gaps only

The Owner accepted the vocabulary + library profile model of 9.1, including the *generative* profile type and parameterised techniques. **The vocabulary is not new: it is `master_registry_taxonomy.yaml` (v1.7.1).** Articulation and technique tokens already exist there, "all or nearly all". This section replaces "a small open set of tokens" in 9.1 point 1.

Mapping of the model onto registry sets:
- **Technique token** = `A_Set` (action: Leg, Spic, Stac, Pizz, Trem, Gliss, Tr, Runs, Eff...) combined with `T_Set` (colour: Sp, St, Cl, Ah, Nh, Sord, Mtd, Bb, Bf...). Example: sul pont tremolo = `Trem` + `Sp`.
- **Parameter of a technique** = `K_Set` (scale, e.g. WhT, MelMin) and `H_Set` (chord, e.g. Maj69, Dom7). This already covers the harp glissando/swarm parts (`Gliss` + `WhT`), so parameterised tokens need no new mechanism.
- **Bank/part selection** = `C_Set` (Cls, Ext, Trns, Shrt, Lng) and `O_Set` (KS, KSWh, ByStr), which is exactly how IRCAM is split (section 5).
- **Section and routing** = `S_Set` (Solo, Ch, Ens, Div, A/B/C...), **player** = `P_Set` (p01...p16), **behaviour** = `B_Set` (legato, stacc, pizz, trem), **descriptor** = `Q_Set`.
- **Profile key** = `V_Set` vendor + `L_Set` library + `I_Set` instrument + `S_Set` section.

**Gaps found** (template names with no registry token; to add, do not invent locally; list from Liikkuva, Frozen, Intimate, Symphonic Motions names, grep-based, so approximate):
- Technique/colour: `Flaut` (flautando), `Molto` (intensifier), `Ric` (ricochet; the string "Ric" matched other words, treat as missing), `Octv_Sweep` (octave sweep), `SirenFX` (could be `Eff` plus a descriptor), `NoRosin`, `Var` (varied, for tremolo), `HalfSec` (half section, an `S_Set` candidate), `Soundscape` (a `Q_Set` or `C_Set` candidate), `Spicc` vs registry `Spic` (spelling normalisation), `CLeg` vs registry `Cl`, `Brsh` (registry has it only as an element, `E_Set`).
- Model needs not covered by the taxonomy: the **`generative` profile type** (Symphonic Motions and future procedural/AI instruments), the technique-to-keyswitch/part table, expression mapping, level offset, load cost. These belong to the profile, not to the taxonomy.
- Registry vendors missing: Epic Orchestra's vendor, Hello Free Instruments' vendor (L_Set has them, V_Set does not).

**Handoff.** Done this stage: ensemble-string inventory and chamber/symphonic sort (9.2-9.4), fit with the performer model (9.5), prefix decoding (9.9), textures as layer and standalone (9.10), taxonomy as vocabulary (9.11). Not done and **UNVERIFIED**: Spitfire (Frozen, Intimate, Swarms, Symphonic Motions) and Epic Orchestra / Hello Free Instruments technique lists and CC numbers (read from the Kontakt instruments on the Mac), SM section CC and keyswitch numbers, per-part RAM, the licences of Epic Orchestra and Hello Free Instruments. Next stage, new thread: write the profile file format (JSON beside the Registry token) with 3 worked profiles (SM chamber strings, Liikkuva as standalone texture, Symphonic Motions as generative) and a contract note for delta-midi listing the taxonomy gaps above.
