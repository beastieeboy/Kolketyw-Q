# Kolektyw Q

Parametric EQ (VST3 / AU), 24 bands, zero latency. Workflow inspired by the best modern EQs; own name, graphics and code.

- `Source/dsp/Design.*` — filter design: each band is a cascade of biquads matched in magnitude to its analog prototype (no cramping near Nyquist).
- `Source/PluginProcessor.*` — engine: double precision, no allocations on the audio thread, coefficient interpolation on changes, per-band stereo / L / R / M / S.
- `Source/gui/*` — editor: graph with nodes, analyser, band panel, golden glow, logo.
- `tests/Tests.cpp` — offline tests: null test, analog match, stability fuzz, CPU benchmark, editor snapshot.

Build: GitHub Actions (`.github/workflows/build.yml`) → zips on the `builds` branch.
