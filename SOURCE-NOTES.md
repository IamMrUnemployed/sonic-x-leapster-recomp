# Building Sonic X (Leapster) from source

You need Windows 10/11, g++ (MinGW-w64, tested with 16.2) in PATH, and your own dumps of:

- the cartridge, `Sonic X (USA).bin`
- the Leapster system ROM, 155-10072-a

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Rom "Sonic X (USA).bin" -Bios bios.bin
```

The result is `build\Sonic-X-Launcher-v2.1-Windows-x64.zip`. The script checks both dumps against `launcher/Leapster.txt` first.

What it does:

1. `recomp/codegen` and `recomp/decoder` translate the ARCompact machine code of the cartridge and the system ROM to C++.
2. That code is compiled with `recomp/runtime` (CPU state), `recomp/hw` (Leapster hardware) and `windows` (window, input, sound).
3. `launcher` packs the result into one exe, which asks players for their own cartridge and system ROM dumps. `recomplauncher.json` goes next to it in the zip.

`recomp/cfg` is a development tool that checks the code discovery against a trace. The build does not use it.

## What is not here

No cartridge or system ROM data and no translated game code: the build makes that from your dumps. `launcher/nvram.bin` only holds default settings.

## License

The port is under the MIT License (`LICENSE`). The decoder, the CPU runtime and the Leapster hardware code are based on MAME, under the BSD 3-Clause License (`BSD-3-Clause.txt`). The artwork in the banners and the icon, and the game itself, belong to their owners and are not covered by either license.
