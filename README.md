# huruverb — a Pro-R 2-style algorithmic reverb for PipeWire

A clean-room algorithmic reverb: stepless **Space** across 12 room models
(200 ms .. 10 s), Decay Rate, Style (Modern/Vintage/Plate), Predelay,
Character, Thickness, Distance, Brightness, Stereo Width, Ducking, Auto Gate,
Freeze, Mix, input/output level, a 6-band **Decay Rate EQ** (decay per
frequency) and a 6-band **Post EQ**. Three shells over one C DSP core:

- **LADSPA plugin** `huruverb.so` (`huruverb_reverb`, id 23001, 2 in / 2 out /
  Bypass) for a PipeWire filter chain or a hururack slot.
- **CLI** `huruverb` — offline render via ffmpeg, `--raw`, `--print-config`,
  `--emit-conf`, presets.
- **Qt6/QML window** `huruverb-gui` — curves, spectrum, knobs.

## DSP core

- 8-line feedback delay network per channel, Householder feedback matrix,
  4-stage input allpass diffusion, 6 early-reflection taps, 0-500 ms predelay.
- **Decay time** = Space table (log-interpolated 200 ms .. 10 s) × Decay Rate
  (25..400 %). Each line's feedback gain is `10^(-3·D/(T60·fs))`; delay lengths
  scale with the room model and slew smoothly (20 ms) so Space is click-free.
- **Decay Rate EQ** shapes the decay **in the feedback loop**: each bell /
  shelf / notch band is a biquad whose (tiny, per-pass) gain changes the loop
  attenuation at that frequency. +6 dB on a band is an M=2 (double) decay-time
  multiplier at its centre. **Brightness** is the same mechanism as a 2.5 kHz
  high shelf (HF decay 0.25×..4×), and loop gains are compensated so positive
  boosts never exceed unity.
- **Post EQ** is a 6-band biquad cascade on the wet signal (bell, low/high
  shelf, low cut, high cut at 12 dB/oct).
- **Style**: Modern = clean FDN; Vintage = modulated lines + loop saturation;
  Plate = short dense diffusion, bright metallic build-up.
- **Character** sets LFO modulation depth (up to 1.5 ms) and early-reflection
  prominence; **Thickness** diffusion/saturation; **Distance** attenuates and
  low-passes early reflections; **Width** cross-feeds the two banks (0 mono,
  0.5 more cross-feed, 1 independent true stereo) and boosts side above 1.
- **Ducking** keys a 0..24 dB wet reduction off the input envelope (5 ms attack,
  120 ms release); **Auto Gate** mutes the wet after the input falls below
  ~-47 dBFS and the hold time elapses; **Freeze** closes the input and holds
  the tank (loop gain 1, filters bypassed).
- Wet level is not T60-normalised (longer reverbs carry more energy, as in a
  real room); output is finite at all extremes (tested up to T60 40 s with
  +18 dB decay bands, width 2, all styles).

## Live editing

Same hand-off as hurusat/flexeq: the full preset lives in
`$XDG_RUNTIME_DIR/huruverb-<uid>.shared` (`$HURUVERB_SHARED` overrides), written
by the window under a seqlock and read by the LADSPA plugin every block; the
plugin publishes input/output spectrum and levels back. The LADSPA surface is
just Input L/R, Output L/R, Bypass.

## Window

- header: preset ◀ ▶ (popup list from `presets/` + `~/.config/huruverb/presets/`),
  undo/redo, reset, style buttons, freeze
- display: live spectrum, blue **Decay Rate EQ** curve (±18 dB) and yellow
  **Post EQ** curve (±24 dB); drag a dot (freq/gain), wheel for Q
- band strip: add/select/remove bands for both EQs (max 6 each) with shape
  buttons; selected-band freq/gain/Q knobs
- main knobs: Space (room name), Decay Rate %, Predelay, Character, Thickness,
  Distance, Brightness, Width %, Ducking, Gate hold, Mix %, In, Out; auto gate
  toggle
- footer: **chain: on/off** button (runs `huruverb-ctl on|off` asynchronously,
  PipeWire restarts and audio drops ~2 s; polls status every 3 s), a
  **bypass: on/off** button while the chain is on (`huruverb-ctl bypass|use`,
  no restart), **in:/out:** device pickers (from `huruverb-ctl
  sources|sinks`; applying one restarts the chain), chain live
  dot, levels, status line
- `last.verb` in `$XDG_STATE_HOME/huruverb/` restores the last session; presets
  are `key = value` `.verb` files
- `huruverb-gui --demo --shot FILE` renders the window offscreen with seeded
  bands and a synthetic spectrum (used by the GUI tests)

## Rack

`hururack` scans `huruverb.so` automatically (`huruverb_reverb`); its `edit`
button launches `huruverb-gui`. The window edits the shared mmap (live), like
hurusat/flexeq. A hururack slot is a separate config from the
`huruverb-ctl` sink chain; use one or the other.

## Install and use

```bash
make install                 # huruverb, huruverb.so, huruverb-ctl, presets -> ~/.local
bin/gui-build                # builds the window in the Qt build image
bin/gui-test                 # model + QML wiring tests + offscreen render
huruverb-ctl on              # writes 90-huruverb-sink.conf, restarts PipeWire
huruverb-ctl bypass          # true bypass, no restart (use = back in)
huruverb-ctl latency 256     # pin the graph quantum live (latency auto releases)
huruverb-ctl sources|sinks   # selectable inputs / outputs
huruverb-ctl input NAME      # tap that source through the reverb (input system = default)
huruverb-ctl output NAME     # play the reverb to that sink
huruverb-ctl status
huruverb-ctl off             # removes config, restores the default sink
./build/huruverb-gui         # the window (edits apply live)
./huruverb --preset hall in.wav out.wav
```

## Verification

```bash
bash bin/verb-check          # harness + presets + CLI/ffmpeg + host check +
                             # private PipeWire chain-check + ctl dry-run
./tools/verb_harness         # T60 vs Space/Decay Rate, Brightness HF decay,
                             # Decay EQ per band, Post EQ response, predelay,
                             # mix/level, width matrix, freeze, duck/gate,
                             # stability sweep
./tools/hv_host_check ./huruverb.so   # descriptor, plugin==CLI bit-identical,
                             # live shared-file edit, bypass, meters
bash bin/chain-check         # emitted config in a private PipeWire host
bash bin/ctl-check           # huruverb-ctl dry run
bash bin/gui-test            # model/QML tests + real window render
```

## Layout

```
src/huruverb_dsp.{c,h}      DSP core
src/huruverb_presets.c      .verb parser/printer, names, presets
src/huruverb_shared.{c,h}   GUI <-> plugin mmap + spectrum engine
src/huruverb_ladspa.c       LADSPA plugin (id 23001, huruverb_reverb)
src/huruverb_cli.c          offline renderer + --emit-conf
src/gui/                    VerbModel, Theme, Main/VerbCanvas/Knob QML
tools/verb_harness.c        numeric DSP checks
tools/hv_host_check.c       LADSPA wrapper checks
tests/                      model + QML wiring tests
bin/                        huruverb-ctl, chain-check, ctl-check, verb-check,
                            gui-build, gui-test
```
