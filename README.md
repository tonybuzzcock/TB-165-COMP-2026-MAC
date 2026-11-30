# TB 165 Comp (2026 MAC)

The **dbx 165A Over Easy Compressor/Limiter** as **CLAP, VST3 and AU** for current Macs: universal (Apple Silicon and
Intel), macOS 11 or later, for Reaper, FL Studio, Tape16 and Logic. Personal, non-commercial use.

The same sound, panel and presets as the Mountain Lion build
([TB-165-COMP-MOUNTAIN-LION](https://github.com/tonybuzzcock/TB-165-COMP-MOUNTAIN-LION)): the DSP is the same code and
the CLAP host test checks the output matches it sample for sample. Presets are shared by all three formats.

## The 165A (top unit), left to right


| Control | What it does |
|---|---|
| **BELOW / OVER EASY / ABOVE** | Green below threshold, amber in the Over Easy knee, red above. |
| **THRESHOLD** | -40 to +10 dB (0 dB = 0.775 V). As dbx define it: the level that gives 6 dB of reduction at infinity:1. |
| **COMPRESSION** | 1, 1.5, 2, 3, 4, 6, 10, 20, infinity : 1. |
| **ATTACK** | 400 to 1 dB/msec (clockwise slower). Used only with AUTO out. |
| **AUTO** (light and button) | In: program-dependent timing (15 ms for a 10 dB rise, 5 ms for 20 dB, 3 ms for 30 dB, release about 120 dB/s). Out: ATTACK and RELEASE. |
| **RELEASE** | 4K to 10 dB/sec (clockwise slower). Used only with AUTO out. |
| **PEAKSTOP** light, **STOP LEVEL** | -2 to +24 dBm. A soft, rounded, instant clipper after the output gain; the light flashes when it works. +24 = out. |
| **OUTPUT GAIN** | -20 to +20 dB. |
| **METER** | INPUT / OUTPUT (0 = +4 dBu) or GAIN CHANGE (reads down from 0). |
| **SYSTEM BYPASS** | This plugin only, never the host's own bypass. The dry signal is delayed by the plugin's latency so the two line up. Presets leave it alone. |

## Sidechain unit (bottom unit)

- **SIDECHAIN OFF / INTERNAL**: OFF is the 165A's plain detector. INTERNAL brings in LOW / MID / HIGH.
- **LOW / MID / HIGH**: how much each band drives the detector, 0 to 100 (50 = flat, 0 = ignored, 100 = twice as
  much). Bands split at 250 Hz and 3.5 kHz; the three always add back up to the plain signal, so all at 50 is
  exactly the same as OFF. LOW at 0 stops bass pumping the compressor; HIGH up makes it react to cymbals and S's.
- **MODE**: MONO (both inputs summed into one unit, its output on both sides), STEREO (the two detectors' powers
  summed, like two 165As on the stereo coupler: both sides get the same gain), DUAL MONO (two independent units).
- **DRY / WET**: parallel compression. PeakStop stays the last thing on the output.
- No EXTERNAL key input: Pro Tools 11 through PatchWork may not pass one to a VST 2.4 plugin, and it isn't needed.

## Plugin strip

**PRESETS**: SAVE, then a slot; type a name (up to 40 characters) and press Return. Click the readout to rename the
preset in use. The readout shows the last control touched.

## How it's modelled

Everything runs at 4x the host rate (latency 40 samples, reported to the host). Feed-forward, like the real unit:

1. **Input amp** (OA3, NE5534): clean, clips above +24 dB.
2. **Detector**: true RMS (the BA1-BA3 RMS modules), fed from the input (the rear detector input strapped to the
   signal input, as shipped). AUTO: the RMS averaging alone, which gives the manual's program-dependent times.
   Manual: a short RMS average whose log output may rise at the ATTACK rate and fall at the RELEASE rate, in dB per
   unit time as the knobs are marked. The fastest settings follow the waveform on bass notes and distort, as the
   real unit does.
3. **Over Easy curve**: a wide, smooth knee; at threshold, 3/4 of the 6 dB the manual gives at infinity:1 for 4:1.
4. **dbx 202 VCA**: gain in dB = the control voltage, a trace of even harmonic.
5. **OUTPUT GAIN** and the output amp (OA12): about +23 dBm before clipping.
6. **DRY / WET**, then **PeakStop**.

### Measured (tests)

- 1:1, OUTPUT 0: 0 dBu in, 0.00 dBu out; OUTPUT GAIN reaches exactly ±20 dB
- Threshold: 6.0 dB of reduction at infinity:1 (manual: 6 dB)
- Ratios 30-40 dB over: 2.0 / 4.0 / 9.8 / infinity : 1
- AUTO attack (63 % of the change): 15.7 / 7.0 / 3.2 ms for 10 / 20 / 30 dB (manual: 15 / 5 / 3); release 125 dB/s
  (manual: 120)
- Manual release: 99.6 dB/s at the 100 mark, 9.97 dB/s at 10
- Infinity:1, 0 dBu, 1 kHz, AUTO: 0.05 % THD (manual: 0.05 % 2nd + 0.2 % 3rd)
- PeakStop at +10: a +20 dBu sine held to within 0.3 % of the stop level's peak

## Estimates (named constants in `Source/DSP/Comp165.cpp`, to tune by ear)

| Constant | Value | Notes |
|---|---|---|
| `kAutoTau` | 34 ms | RMS averaging in AUTO; sets both the auto attack times and the 120 dB/s release |
| `kManTau` | 1 ms | RMS averaging under the manual ATTACK / RELEASE rates |
| `kKneeW`, `kKneeB` | 6 dB, 3.25 dB | Over Easy knee width; offset so infinity:1 gives 6 dB at threshold |
| `kVcaH2` | 0.0004 / V | the 202 VCA's even harmonic |
| `kInRail`, `kOutRail` | 13.5 V, 15.5 V | input and output amp clipping (+24 dB in, +23 dBm out) |
| `kStopKnee` | 0.8 | PeakStop's rounding starts 2 dB below the stop level |
| `kLowHz`, `kHighHz` | 250 Hz, 3.5 kHz | sidechain band splits |
| `kVoltsPerUnit` | 8.72 V | 0 dBFS sine = +18 dBu |

## Install

Download: GitHub -> **Actions** -> the newest green run -> **Artifacts** -> `TB-165-COMP-mac`. Unzip it; the
INSTALL.txt inside says the same as this:

```
TB 165 Comp - CLAP, VST3 and AU for macOS 11 or later
(Apple Silicon and Intel)

1. Copy each plugin into ONE of the two Library plug-in folders on your Mac
   (in Finder: Go menu > Go to Folder..., then paste the path):

   Main Library (for every user on the Mac; Finder asks for your password):
     TB 165 Comp.vst3       ->  /Library/Audio/Plug-Ins/VST3/
     TB 165 Comp.component  ->  /Library/Audio/Plug-Ins/Components/
     TB 165 Comp.clap       ->  /Library/Audio/Plug-Ins/CLAP/

   or your own user Library (the path starts with ~):
     TB 165 Comp.vst3       ->  ~/Library/Audio/Plug-Ins/VST3/
     TB 165 Comp.component  ->  ~/Library/Audio/Plug-Ins/Components/
     TB 165 Comp.clap       ->  ~/Library/Audio/Plug-Ins/CLAP/

   Put them wherever your other plugins already are. Create a folder if it
   does not exist. You only need the formats your DAW uses: Reaper and
   FL Studio load VST3 (Reaper also loads CLAP and AU), Logic and GarageBand
   load AU.

2. These plugins are not notarised by Apple, so macOS quarantines them after
   download and will not let a DAW load them. Quit your DAW, open Terminal,
   and paste these lines one at a time, pressing Return after each.

   If you used the main Library (/Library):

     cd /Library/Audio/Plug-Ins
     ls */ | grep -i 165
     sudo xattr -cr */"TB 165 Comp".*
     sudo codesign --force --deep --sign - */"TB 165 Comp".*
     killall -9 AudioComponentRegistrar

   If you used your user Library (~/Library), the same without sudo:

     cd ~/Library/Audio/Plug-Ins
     ls */ | grep -i 165
     xattr -cr */"TB 165 Comp".*
     codesign --force --deep --sign - */"TB 165 Comp".*
     killall -9 AudioComponentRegistrar

   The "ls" line should list the plugin files; if it lists nothing, they are
   in the other folder. "sudo" asks for your Mac login password (nothing
   shows as you type). The lines remove macOS's download tags, re-sign the
   plugins on your Mac, and make macOS look at the AU again.

3. Open your DAW and rescan. In Reaper: Settings > Plug-ins > VST and CLAP,
   "Clear cache/re-scan". The plugin appears as "TB 165 Comp" by TB.

Presets (with their names) are kept in
  ~/Library/Application Support/TB/TB 165 Comp/Presets.txt
and are shared by all three formats.
```

## Build and tests

GitHub Actions on every push to `main`: Linux DSP, preset and CLAP host tests; then on a Mac the universal build
(fails unless `lipo` shows arm64 and x86_64 and `vtool` shows macOS 11.0), ad-hoc signing, the CLAP host test, the
panel test (screenshots on the `gui-preview` branch), auval, clap-validator and pluginval (VST3 and AU). CLAP is
wrapped into VST3 and AUv2 by [clap-wrapper](https://github.com/free-audio/clap-wrapper) v0.17.0 (MIT).
AU: `aufx TB65 TBel`.
