# AGENTS.md

Before doing anything else, read `libs/sst/sst-basic-blocks/doc/AGENTS-SHARED.md`
(or https://github.com/surge-synthesizer/sst-basic-blocks/blob/main/doc/AGENTS-SHARED.md
if it isn't checked out): the Surge Synth Team rules for agent-assisted contributions.

## This repo: OB-Xf

- Voices run four at a time. Playing voices fill slots in groups of four, one voice per
  SIMD lane, and `Motherboard::processBlock` runs each group's envelopes, control,
  oscillators and filter back to back on shared `GroupRows`
  (`VoiceControlQuad`, `OscillatorQuad`, `VoiceFinishQuad`). The scalar `Voice` code is
  the reference and the fallback for groups whose voices can't share a setup. A change
  to per-voice DSP goes in both paths, and with `exactExp` / `exactTrig` set the quad
  stages must still match the scalar code bit for bit. Don't add per-sample branching
  or per-lane scalar work inside the quad stages.
- OB-Xf ships on low-power aarch64 (Raspberry Pi, sndstation) as well as desktops, with
  up to 32 voices. Cost per voice is the budget. Work that can be per block or per group
  doesn't go per sample or per lane. If a change makes a dense patch noticeably more
  expensive, say so in the PR with numbers.
- The UI is built from a theme: `theme.xml` plus SVGs. The factory themes are
  `assets/binary/VectorTheme` (embedded) and `assets/installer/.../Themes/`, and users
  make their own. Widgets are found by name and may be absent, so code must cope with a
  missing one. Old user themes must keep loading. A new control needs art and a place in
  every factory theme: discuss it in an issue first, don't hard-code a position.
- Build: `cmake -S . -B ignore/build -GNinja -DCMAKE_BUILD_TYPE=Debug -DOBXF_BUILD_TESTS=ON`,
  then build `obxf-tests` and run it. Test builds of the plugin use `OB-Xf_Standalone`.
- An engine change should also run the hidden `[engine-golden]` test in
  `src/tests/engine.cpp`: with `OBXF_ENGINE_GOLDEN_DIR` set, write renders with
  `OBXF_ENGINE_GOLDEN=write` before the change, compare after, and report any
  difference in the PR.
- Warnings are errors. The format check covers `src/`.
- OB-Xf is GPL3, with no CLA.
