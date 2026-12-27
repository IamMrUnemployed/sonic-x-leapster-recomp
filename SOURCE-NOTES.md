# Sonic X (Leapster) - v2.0 source review

Original Windows port work by MrUnemployed. This is a source-review snapshot of the v2 launcher and native host-side runtime, recovered from the original development folders, not a complete independently reproducible release.

- launcher.cs: shared Windows Forms launcher, v2.0.
- v2build.ps1: historical launcher compilation recipe, with its original resource references.
- Leapster.txt: file validation manifest (names and SHA-256 checksums only).
- arc_cpu.h/.cpp, leapster_hw.h/.cpp: native host-side CPU helpers and hardware support.
- main_win32.cpp, live.hpp, pixel3.hpp: v2 Windows frontend and display/upscale support.
- arc_decoder.h/.cpp, discover_code.cpp, arc_codegen.cpp: original code-discovery and code-generation tools, including the BSD-licensed MAME-derived ARCompact decoder. See BSD-3-Clause.txt.

Original cartridge contents, firmware, game artwork, saved progress, translated game/firmware code, generated object code, resource archives, and executables are not provided in this directory. No original game content is supplied by this source export.

Historical layout: the launcher was in the project root, platform code in recomp/runtime and recomp/hw, decoder in recomp/decoder, discovery in recomp/cfg, generation in recomp/codegen, and the final Windows frontend in Graphics/Leapster (with display headers in Graphics).

Important: the old release's launcher build recipe references a support archive that contains firmware. It is intentionally absent from this source export. A cartridge-only import in the current release does not establish that the existing installer is free of original firmware. A separately audited release that relies on user-supplied legitimate inputs and no bundled proprietary content is required before claiming full compliance. No new license grant is made by publishing the review snapshot; existing third-party notices remain.
