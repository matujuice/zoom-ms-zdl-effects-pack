# New effects: plan (Luca, 2026-10-23)

Not built yet. Five new effects, built after the stereo port (docs/STEREO.md). All are
stereo in and out, keep docs/SAFE-DSP-RULES.md, get host tests, and use at most 9 knobs.
Costs are estimates: re-measure on the pedal and set `dsp_cost` from that.

**Mix:** every new effect has a Mix knob, and it is the pack's DJ crossfade
(docs/DECISIONS.md, themanro style): dry gain min(1, 2 - 2m), wet gain min(1, 2m), so
dry is full up to 50, wet is full from 50, and both are full at 50 (Luca, 2026-10-24).

**Defaults and names** (Luca, 2026-10-24): every knob that can be off is off at 0 and
defaults to off; Mix defaults to 100; knob names reuse the pack's existing names wherever
one fits (Time, Fdbk, Reso, Mix ...). Effect names on the pedal (`effect_name`, Luca, 2026-10-24): LIMITER = **LOUDER**,
DJFILTER = **DJFilter**, WASH = **Washout**, RISER = **Takeoff**, COMP = **Gooey**. The
section names below are working names only.

**IDs:** all pack effects are in Delay (gid 8): 480-481, 485-497, 501-502 (498-500 are probes,
482/483 reserved). Use the next free number there. Moving to a 900+ range is a proposal for
after v2.0: see [EFFECT-IDS.md](EFFECT-IDS.md).

**Build order:** Limiter, DJFilter, Wash (the v2.0 brief's master chain), then Riser, then Compressor.

## LIMITER: mastering loudness limiter

The limiter for the end of a live set's chain, after `[MIX]`. Modelled on the
transparent look-ahead limiters used to master and play live sets (Pro-L / Ozone
Maximizer class): it pushes the level up and holds it under a ceiling.

- **Linked stereo, always.** One gain for both sides, from the louder side. No Link knob (Luca, 2026-10-24).
- **Look-ahead** about 1.5 ms. The gain reaches its target before the peak arrives,
  so no clipping and no click. The delay doesn't matter at the end of the chain.
- **Release.**
  - Program-dependent: a fast stage for single peaks and a slow stage for sustained
    level, so it doesn't pump.
  - AUTO picks between them.
- **Ceiling:** a hard safety clip at the ceiling after the gain stage.
- **Knobs:**

  | # | Knob | Range |
  |---|---|---|
  | 1 | Gain | 0 to +18 dB |
  | 2 | Ceil | ceiling, -6.0 to 0.0 dB, default -0.1 |
  | 3 | Rels | release, AUTO (default), 1-1000 ms |
  | 4 | Style | CLEAN (default) / PUNCH / LOUD |
  | 5 | Mix | DJ crossfade, default 100 (parallel limiting) |

  The dry path is delayed by the same look-ahead, so a part Mix never comb-filters.
  The ceiling clip runs after Mix, so the ceiling holds at any Mix. MIDISTOMP's own
  output safety limiter stays on after it as a backstop (it does nothing below 0 dB).

  Style sets only the saturation and how much transient gets through (Rels owns the
  release): CLEAN has none, PUNCH lets transients through a little, LOUD is the densest.
- **Cost:** about 10.
- Built 2026-10-29: fxid 481, cost 10 (estimate), ZDL size 22378 bytes (with the live cover meter; was 11954).

## DJFILTER: DJ filter and kick kill

Its own effect (Luca, 2026-10-24), not a Sweep mode. Sweep stays the LFO-modulated
filter. This one is the static filter you ride by hand, CC or Perform: the v2.0 brief's
"master high-pass" and the kick kill for transitions. Modelled on DJ mixer filters
(Xone / DJM style).

- **Three filter knobs, no mode switch** (Luca, 2026-10-24). The knobs are encoders
  with no detents, so each knob is off at 0 and does one thing:
  - **LP** 0-100: 0 is completely off, 100 the most extreme (closes down to about 40 Hz).
  - **HP** 0-100: 0 is completely off, 100 the most extreme (closes up to about 10 kHz).
  - **DJ** -100 ... 0 ... +100: the one-knob DJ mixer filter, left LP, right HP, 0 off;
    -3..+3 is also flat, so centre is easy to find.
  - LP and HP sweep the same way: turning right always means more filtering
    (exponential in frequency).
  - **How they combine:** DJ drives the same two filters, and the more closed setting
    wins: LP amount = max(LP, DJ below 0), HP amount = max(HP, DJ above 0). So LP and HP
    can be parked as a floor and DJ sweeps past them; LP + HP together give a band-pass.
  - A filter whose amount is 0 is skipped, so it costs nothing.
- **Resonance follows the sweep**, like a DJ filter: about none when the filter is
  open, rising as it closes (LP going down, HP going up). The Reso knob sets how much
  it reaches at the far end. Capped below self-oscillation.
- **Kill:** an independent steep low cut (24 dB/oct) at a set frequency. It removes the
  kick and bass, the classic "kill the low end before the drop". Use it on its own or on
  top of the filter.
- **Footswitch:** normal on/off, so a press is the kick kill (for example Kill 120 Hz
  with the filter open). The switch-over is ramped over a few ms so it never clicks.
- **Smoothing:** LP, HP and DJ moves are smoothed (Glide), so a fast CC or Perform jump sweeps
  instead of stepping.
- **Structure:** linked stereo, state-variable or biquad filters (2 per side for 24
  dB/oct), coefficients updated once per block, not per sample.
- **Knobs:**

  | # | Knob | Range |
  |---|---|---|
  | 1 | LP | 0 (off) to 100 |
  | 2 | HP | 0 (off) to 100 |
  | 3 | DJ | -100 (LP) ... 0 (off) ... +100 (HP) |
  | 4 | Reso | 0-100, resonance at the far end of the sweep, default 30 (DJ-filter sound; an exception to the off-by-default rule) |
  | 5 | Kill | OFF, 20-300 Hz, default OFF |
  | 6 | Slope | 12 / 24 dB per octave (filter only), default 24: how steeply sound past the cutoff is cut. 12 is gentle and warm, 24 is the hard DJ-mixer cut |
  | 7 | Glide | 0-1000 ms, how fast LP/HP/DJ follow the knob; default about 20 ms, just enough that knob steps never click |
  | 8 | Level | output trim, -12 to +6 dB |
  | 9 | Mix | DJ crossfade, default 100 |

- **Cost:** about 6 with one filter on, about 9 with LP, HP and Kill all on.
- Built 2026-10-29: fxid 484, moved to 502 on 2026-10-30 (484 clashes with the community effect Gyre), cost 9 (estimate, all on), ZDL size 15978 bytes.
- **Split 2026-11-22** (Luca): to put the filter and the kick kill on different signal paths.
  DJFilter keeps DJ, Reso, Level, Mix, always 24 dB/oct, no Glide (a fixed 3 ms smoothing).
  Kill became its own effect, **KickKill** (fxid 503): Kill (OFF, 20-300 Hz) and Mix, no glide.
  Both sound bit-exact like the old DJFilter (Slope 24, Glide 0; Kill alone). Saved patches with the
  old DJFilter need re-setting: its knobs moved.

## TEKKICK: tekno / tribe kick processor

- Built 2026-11-30 (Luca: "a dedicated effect for processing tekno/tribe kicks"). fxid 504, gid 8, 9 knobs:
  Drive, Type, Punch, Boom, Tok, Click, Decay, Level, Mix.
- Research: tribe kicks are a 909 / TR-8 (or MC-505, Electribe) driven hard, often into a mixer; the
  hardware named most is the Sherman Filterbank, then the OTO Biscuit and SPL Charisma; in the DAW
  Fruity Blood Overdrive, CamelCrusher, OTT and Decapitator. The recipe: distort, EQ, resample, repeat;
  clean mono sub; tail ends before the next hit; reverb rumble ducked under the kick.
- Ideas taken from plugins: mono wet and techno rumble (KFXT-41), Punch / clip / sub (KNOCK), click
  and hit threshold (Sasquatch), the rumble chain (Rumble-style: high-pass, reverb, low-pass, duck; removed in the rework below).
- No Tune knob (Luca tunes kicks on the drum machine): Boom is a plain clean sub.
- 2026-11-30 rework (Luca: "remove rumble, add different types of drives, improve generally the sound"):
  Rumble is gone (state TK03 -> TK04). Type picks the drive circuit, after the Saturn / Decapitator /
  Trash menus: TAPE, TUBE (the old sound, default), CLIP, FOLD, FUZZ, BIT, each trimmed to within
  ~1.5 dB of TUBE (tests/tekkick_sound.c checks 4 dB). Also: a 7 kHz one-pole low-pass before the drive
  (3 kHz for TAPE) against fizz and aliasing, and the clean sub is two poles at 110 Hz instead of one at
  90 Hz, so less knock leaks into Boom. No oversampling (CPU first).
- **Cost:** declared 35 (estimate, not measured; see the manifest). Re-measure with SYSTEM > LOAD.
- Tests: tests/tekkick_arena.c, tests/tekkick_sound.c (synthetic 182 BPM kick). Not pedal-tested.

## KBSHAPER: kick-bass volume shape

- Built 2026-11-30 (Luca: "a kind of transient shaper that can do the classic kickbass envelope shaper
  ... the screen would show the envelope shape. this envelope routes to the volume"). fxid 505, gid 8,
  9 knobs: Attack, Hold, Cut, Depth, Gap, Rise, Curve, Level, Mix.
- Luca's picks: its own effect; a triggered shape (Kickstart / LFOTool), not a follower; triggered by
  hits, with the tempo (MIDI clock, tap or patch tempo) running it when no kicks come.
- Times in ms (Attack, Hold, Cut), the swell in parts of a beat (Gap, Rise), so the pump follows the
  tempo while the kick body stays the same length.
- The envelope is computed once a block (8 samples) and the gain glides across the block: a step at a
  trigger (a swell cut short) is ramped over 8 samples. Attack softens it further.
- Cover: the meter in shape mode (ZM_SNAP, ZM_WAVE overrides): one shape column redrawn a block after
  a change, drawn as a line with a dotted cursor and a 16th-note grid numbered 1..4 (no inverted columns).
- **Cost:** declared 10 (estimate, not measured; see the manifest). Re-measure with SYSTEM > LOAD.
- Tests: tests/kbshaper_arena.c, tests/kbshaper_sound.c (kick + bass at 140 BPM), tests/kbshaper_meter.c.
  Not pedal-tested.

## WASH: dedicated washout

Not a GRDELAY engine: its own effect, built to do one thing well and stay cheap. It
turns the input into a smeared, reverb-like cloud of repeats, the Octatrack-style
"washout" for transitions.

- **Structure:**
  - Tempo-synced stereo feedback delay, 16-bit buffers.
  - A chain of 4 all-pass diffusers inside the feedback loop: each pass smears the
    sound more.
  - Slow modulation on the diffusers.
  - HiCut and LoCut filters in the loop.
  - Feedback can go past 100, with a soft clip.
- **Footswitch:** plain effect on/off with trails (Luca, 2026-10-24): OFF stops new input
  going in and lets the tail ring out; the dry signal is untouched.
- **Knobs:**

  | # | Knob | Range |
  |---|---|---|
  | 1 | Time | same as GRDELAY's Time: 12 ms..1.00 s, then 1/32..1bar, 2bar |
  | 2 | Wash | diffusion amount |
  | 3 | Fdbk | 0-120, as GRDELAY: 100 = 1:1 (holds forever with Send 0 and both cuts off), above 100 grows, soft-clipped |
  | 4 | HiCut | low-pass in the loop: 0 off, 100 darkest |
  | 5 | LoCut | high-pass in the loop: 0 off, 100 thinnest |
  | 6 | Mod | modulation depth |
  | 7 | Width | stereo width |
  | 8 | Send | how much input feeds the wash (0 = only the tail keeps ringing) |
  | 9 | Mix | DJ crossfade, default 100 |

  Defaults: Time 1/4, Wash 70, Fdbk 60, HiCut and LoCut 0 (off), Mod 20, Width 100,
  Send 100 (an exception: at 0 it would make no sound), Mix 100.

  No Freeze knob (Luca, 2026-10-24): the all-pass diffusers lose no level, so Fdbk 100
  with Send 0 and both cuts off already holds the cloud. Knob names and ranges match the
  pack (Time and Fdbk as GRDELAY); every knob that is off is off at 0.

  Send replaces Duck (Luca, 2026-10-23): turning Send up and back down is the "throw"
  move, and it reaches CC and Perform. A washout is meant to take over, so ducking matters
  less here. Send is smoothed so a fast move doesn't click.

- **Cost:** about 25-30.
- Built 2026-10-29: fxid 492, cost 28 (estimate), ZDL size 21430 bytes.
- **Rebuilt 2026-11-12 (Luca):** it played like a delay, and it clicked and slowed the pedal in a busy
  chain. Now one Wash macro (0..100) moves the equal-power send, the decay (short to almost endless),
  diffusion 0.5..0.7, HiCut 12 kHz to 3 kHz and LoCut 25 to 300 Hz together; Tone shifts the HiCut,
  Size sets the loop (27..136 ms). A short diffused loop replaces the synced delay; Time, sync, Fdbk,
  Width and Send are gone. The memory is cleared over the first blocks, never in one go; at Wash 0
  with the tail gone it does no work. Footswitch stays plain on/off with trails (no hold-to-wash).
  Cost 60 (estimate, about 3,400 cycles), ZDL size 10630 bytes.

## RISER: risers and downlifters (Luca, 2026-10-24)

Only adds sound on top, like DubSiren: the input passes through in stereo, never touched
(filtering the mix is DJFilter's job). No Mix knob, Vol instead (as DubSiren).

- **Sounds:** NOISE is white noise through a resonant filter that sweeps with it;
  SAW is 3 detuned saw voices spread left and right; SINE is one sine (with DOWN and a
  low Range, the sub drop). The volume swells with the sweep; the stereo width grows;
  the curve is fixed exponential.
- **Dir:** UP sweeps up and cuts clean at the end (the drop); DOWN starts at the top,
  falls and fades to silence.
- **Space:** a reverb tail on the riser's own sound only, ringing on after the cut.
  Reuse WASH's diffuser code.
- **Key:** always AUTO: listens to the input (strongest note over the last few bars, from a
  decimated chroma) and the sweep starts and ends on that note; with no clear note
  (silence, drums only) it falls back to a free glide. (FREE, C to B and MAN were dropped
  in beta3.)
- **Trigger:** no setting. Any on/off flip fires a sweep. Without a MIDI clock it starts at
  once. QUANT only while the clock runs: it waits for the next Len line from bar 1, so it
  ends on the beat. A flip up to 150 ms late joins the line it just missed; a
  flip while waiting cancels; a flip during a sweep drops it early.
  - **Hold** (transport word 6, MIDISTOMP HOLD FOR MOMENTARY): rises while held at Len's
    speed, sits at the top, drops on release. The release flip (within 40 ms of word 6
    falling) is swallowed, so letting go only drops.
- **Noise shaping:** Color = filter damping (narrow whistle to wide hiss), Wind = slow
  random gusts on filter and level, apart per side, Grain = sample-and-hold noise (smooth
  to gritty, level-compensated).
- **Idle:** when nothing sounds and the tail has died, skip all processing (about zero
  cost); only the key listener keeps running.
- **Knobs:**

  | # | Knob | Range |
  |---|---|---|
  | 1 | Dir | UP / DOWN |
  | 2 | Len | length: 1/2/4/8/16 bars, or FREE seconds |
  | 3 | Sound | NOISE / SAW / NOISE+SAW / SINE / NOISE+SINE |
  | 4 | Color | 0-100, default 25 |
  | 5 | Wind | 0-100, default 40 |
  | 6 | Grain | 0-100, default 0 |
  | 7 | Range | 1-4 octaves |
  | 8 | Space | reverb tail, 0 off |
  | 9 | Vol | level of the added sound |

- **LED (MIDISTOMP v2.0):** through the services block at 0xC00F3000 (word 0 magic
  0x5A4C5301, words 13/14/15 LED on/off/mask, word 22 cursor params pointer). Written only
  when the cursor is on this effect: beat pulse while a sweep waits, PWM fade up with an UP
  sweep (down with DOWN), one off write at the end, nothing when idle. On stock (no magic)
  it never writes.
- Built 2026-10-31 (beta3): fxid 494 v1.10, ZDL size 23762 bytes. Old patches load with
  shifted params (knob order changed).

## COMP: mix bus compressor

Modelled on the classic SSL G-bus style VCA compressor used to glue mixes. One
character, done well. Trimmed to 7 knobs (Luca, 2026-10-23):
no Mode (three characters would triple the tuning work) and no Level (MkUp already
sets the output). Knob names fit the 5-character LCD and match LIMITER (Rels in both).

- **Detector:** linked stereo, feed-forward, RMS/peak blend.
- **Knee:** soft.
- **Sidechain:** high-pass on the detector only (the audio is untouched), so the kick doesn't pump the whole mix. A knob (Luca, 2026-10-23).
- **Knobs:**

  | # | Knob | Range |
  |---|---|---|
  | 1 | Thrsh | threshold, -40 to 0 dB, default 0 (off) |
  | 2 | Ratio | 1.5, 2, 4 (default), 10 |
  | 3 | Attck | attack, 0.1, 0.3, 1, 3, 10 (default), 30 ms |
  | 4 | Rels | release, 0.1, 0.3, 0.6, 1.2 s, AUTO (default) |
  | 5 | MkUp | makeup: AUTO / OFF (default) / +0.5 to +20 dB. AUTO adds back the average gain reduction |
  | 6 | Mix | linear dry/wet like the Digitakt 1 compressor (Luca, 2026-10-29; not the DJ crossfade), default 100 (parallel compression) |
  | 7 | SC HP | sidechain high-pass: OFF (default), 20-300 Hz |

  AUTO release is program-dependent, like the G-bus.
- **Cost:** about 8.
- Built 2026-10-29: fxid 501, cost 8 (estimate), ZDL size 24478 bytes (with the live cover meter; was 15886).

## Covers: not in this build (Luca, 2026-10-23)

Cover art is designed later with Luca, after some back and forth. Until then, each new
effect gets a plain placeholder cover from the existing cover tool (title and knob labels
only).

LIMITER (LOUDER) and COMP (Gooey) have a live meter instead: the whole cover is the meter,
drawn by the effect itself (src/custom/common/zdl_meter.h; see Readouts).

## Readouts (LIMITER and COMP)

Both effects show the level on their own cover (Luca, 2026-10-23), so MIDISTOMP needs no new
code or space for it. Approved look: mockups v12 (LOUDER) and v16 (Gooey) in
CLAUDE/meter-mockups. This builds on themanro's findings (github.com/themanro/ZoomMultistompZDL,
docs/pedal-research/animated-covers.md, from Leemuzhko's SDK).

- **The picture:** the title stays fixed at the top (16 rows on LOUDER, 17 on Gooey). Below it
  is a scrolling level history, where one column is 1/32 beat and the 128 columns cover the last 4 beats.
  It follows the patch TEMPO, or tap tempo and the MIDISTOMP clock. A black box runs down to the
  effect's line, with small tags.
  - **LOUDER:** shows the input after Gain. The line is the ceiling, tagged CEIL (when there is
    room) and GAIN.
  - **Gooey:** shows the output, bypass included. The line is the threshold, tagged THRSH.
- **How it gets on screen (MS-70CDR 2.10):** the firmware reads the cover's RLE pointer
  (imageInfo word 5) on every redraw. The cover data is
  [RLE A, 1536 bytes][RLE B, 1536][title raw, 384] = 3456 bytes; build.py writes
  `<effect>_layout.h` (ZM_TOP, ZM_CAP).
  - While the page is on screen and the picture changed, the effect renders the next frame
    into the buffer the firmware is NOT reading. It renders 32 raw bytes per audio block, so a
    frame takes 32 blocks.
  - It then swaps word 5 and posts the redraw event (`Event_post` `0xC00CBF40`). Since it
    never writes the buffer being shown, there is no tearing.
- **Worst case:** a Zoom RLE frame is at most 1536 bytes (all equal pairs, 3 bytes per 2), so
  each buffer holds any picture. Host tests check this bound, plus 20000 random pictures,
  thousands of random histories and an adversarial frame (largest seen: 1512).

**Rules:**
- At most one frame start every 367 blocks (15 a second), and only when the picture changed.
- **On screen:** `zm_find` reads the current slot and page from firmware RAM every 16 blocks.
  Off screen, or with the knob page shown, there is no level, no tempo and no rendering, only a
  counter per block. Coming back clears the history.
- **Firmware check:** checked once at init (the first 20 bytes of `Event_post` match 2.10, and
  the event handle is in RAM). Without a match, no firmware read or call is ever made, and the
  cover stays frame A (default knobs, empty history). It works on any MS-70CDR 2.10, stock
  included.
- Never use the edit handlers' UI postbox (`state[7]`) from audio code, because it deadlocks.
- **Test on the pedal:**
  - the meter scrolls with tap tempo and with the patch TEMPO;
  - no tearing;
  - DIAGNOSTICS CPU with the effect page on screen and off screen;
  - no clicks or stalls with other effects busy.
