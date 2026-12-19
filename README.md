# Bugs Bunny: Lost in Time - QoL Port

A quality-of-life fork of [BugsDecomp](https://github.com/quantumdude836/BugsDecomp), the DLL-based decompilation project for Behaviour Interactive's Windows game Bugs Bunny: Lost in Time (BBLiT). This fork focuses on making the original PC release easier to use on modern displays and with current controllers.

**Disclaimer:** This project modifies the original PC game at runtime by injecting a DLL. It requires the original PC game; the game executable and assets are not included here.

**Warning:** This project was made with AI assistance. Review and verify the code before use.

## What this fork adds

- **Higher-resolution launches:** choose a resolution or use the primary display's current size.
- **Borderless fullscreen and focus handling:** keeps the game on the primary display and prevents window focus changes, Alt+Tab, or background window requests from leaving it minimized or covering other apps.
- **XInput controller support:** uses a connected Xbox-compatible controller, with the original DirectInput path retained as a fallback. The left stick and D-pad work for movement and menus. Start opens and closes the in-game pause menu; in front-end menus it confirms. Back/Select maps to the game's Select input, the same action as keyboard Tab.
- **OpenGL adjustments:** requests a 24-bit RGB color buffer and 24-bit depth buffer, with a 16/16 fallback. The driver-selected pixel format is logged. Float vertex RGB is scaled by 1.8 for brighter colors; alpha is left unchanged.
- **Diagnostic logging:** records launcher and window setup, controller detection, OpenGL setup, and up to 512 unique OpenGL draw-state combinations.

OpenGL transparency is still being investigated. This fork does not yet recreate the PS1 blend modes per texture, so some transparent surfaces can look different from the software renderer. The original renderer can also constrain the image aspect ratio; higher render resolutions do not add widescreen correction.

## Supported game versions

This fork has been tested with the installed PC game reporting file version 1.0:

- Version 1.0 - Bugs.exe MD5: 57FFBFA2A389985341324B12BC199D17

## Game versions with untested fork changes

The base decompilation supports the original version 1.6 game. The QoL changes
added by this fork have not been tested with version 1.6, so their compatibility
is unverified:

- Version 1.6 - Bugs.exe MD5: 121DB63D76ED5077D69837B111163CAC

## Build

Build on Windows with Visual Studio 2022 Build Tools, the MSVC v143 toolset, and a Windows SDK. Open BugsDecomp.sln, select the Release configuration and x86 platform, then build the solution. The launcher and injected DLL are written to the Release folder.

From a Developer Command Prompt, the same configuration can be built with:

    MSBuild BugsDecomp.sln /p:Configuration=Release /p:Platform=x86

## Run

The launcher needs paths to the game executable, its working directory, and BugsDecomp.dll. For example:

    Launcher.exe /exe:"C:\Games\BBLiT\BIN\bugs.exe" /cwd:"C:\Games\BBLiT\BIN" /dll:"C:\Bblit-qol-port\Release\BugsDecomp.dll" /resolution:auto /fullscreen

The default game arguments are `/b00 /opengl`, which select the OpenGL renderer and start at the front end. Use `/cmdline:<arguments>` to pass different game options. See [doc/internals.md](doc/internals.md) for the game's launch options and other reverse-engineering notes.

### Launcher options

| Option | Purpose |
| --- | --- |
| `/exe:<path>` | Game executable path (required) |
| `/cwd:<path>` | Game working directory (required) |
| `/dll:<path>` | Injected DLL path (required) |
| `/resolution:auto` | Use the primary display's current resolution |
| `/resolution:<width>x<height>` | Set a resolution from 320x240 through 7680x4320 |
| `/fullscreen` | Start borderless fullscreen on the primary display |
| `/windowed` | Start in a regular window (default) |
| `/cmdline:<arguments>` | Override the game's default command line |
| `/pause` | Pause before DLL injection |
| `/help` | Show launcher options |

## Logs

Logs are written beside the launcher or DLL:

- Launcher.log - launch arguments, process startup, and injection errors
- WindowFix.log - monitor selection and window-hook activity
- Controller.log - XInput runtime and controller connection status
- Renderer.log - OpenGL pixel format, hooks, and draw-state diagnostics

## About the decompilation

This fork builds on [BugsDecomp](https://github.com/quantumdude836/BugsDecomp). The BugsDecomp project provides the decompiled game functions and patches them into the original process at runtime. The solution contains the BugsDecomp DLL and the launcher.

Version-specific patches are registered with `PATCH_CODE_1_0` and `PATCH_CODE_1_6` in `CodePatch.h`. Use the existing game runtime implementations when decompiled code calls C runtime functions that read or modify global state, so the game's shared state stays consistent.
