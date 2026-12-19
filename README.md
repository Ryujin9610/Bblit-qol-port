# Bblit-qol-port

Decompilation project for the PC game "Bugs Bunny: Lost in Time!" (aka BBLiT)
by Behaviour Interactive. Specifically, it supports the two known versions:

- 1.0 (Bugs.exe MD5 = 59731F0354F8A66E63502BD3B521BD82)
- 1.6 (Bugs.exe MD5 = 121DB63D76ED5077D69837B111163CAC)

The decompiled code is built into a DLL; a custom launcher starts the game and
injects the DLL into the game's process, allowing the decompiled functions to be
patched over their original versions without modifying the binary on disk.

# Solution Layout

The VS solution consists of the following projects:

- [BugsDecomp](#bugsdecomp) - DLL containing decompiled code
- [Launcher](#launcher) - CLI game launcher

## BugsDecomp

DLL project which contains all the decompiled code for the game. Will attempt to
detect the version of the game, allowing it to be used in both the 1.0 and 1.6
versions.

In order to register functions to be patched, the header file `CodePatch.h`
provides the macros `PATCH_CODE_1_0` and `PATCH_CODE_1_6` to register patches
for version 1.0 and 1.6, respectively. These macros MUST be used at the global
scope to be registered/applied properly! For convenience, there's also a
`PATCH_CODE` macro for registering the same function for both versions (but with
potentially different addresses).

Decompiled functions do not follow any sort of strict naming conventions, as
there's no knowledge of the original function names (other than a macro or
inline function named `getMem`). That being said, the following are used as
guidelines:

- Names specific to a version should be suffixed with `_major_minor` (e.g.
`_1_6`)
- Names that clash with existing declarations (such as C runtime functions)
should be suffixed with `_bugs`

When decompiling code, any references to C runtime functions that use or modify
global state MUST refer to the existing versions in the game! This is to ensure
the global state is kept consistent between old and new code.

## Launcher

A simple command-line utility for starting the game and injecting the
decompilation DLL.

Launcher options:

- `/help` - shows launcher help and exits
- `/exe:<exe path>` - sets the path to the game to launch
- `/cwd:<work dir>` - sets the working directory for the game
- `/cmdline:<cmdline>` - specifies command line for the game
- `/resolution:<width>x<height>` - sets the render size; `auto` uses the primary display
- `/fullscreen` - starts a borderless fullscreen window using the game's windowed renderer path
- `/windowed` - starts the game in a window (the default)
- `/dll:<dll path>` - set path to the DLL to inject
- `/pause` - pauses launcher before DLL injection

For example, `/resolution:1920x1080` passes `/x1920 /y1080` to the game's
documented resolution options. Without this option, the launcher uses the
primary display's current resolution (falling back to 1024x768 if unavailable).
The original renderer may still constrain the image's aspect ratio.

Currently, the `/exe:` and `/cwd:` options are required; in the future, the
launcher will have the ability to check the registry for an installed copy of
BBLiT to set up defaults.

The default command line is `/b00 /win /opengl` plus the primary display's
resolution, with 1024x768 as a fallback. More information about game options can
be found [here](doc/internals.md#launch-options).

The `/dll:` option is required; while the launcher could be coded to launch the
game without DLL injection, it'd be just as easy to use the vanilla launcher.

The `/pause` option allows a debugger to be attached to the game process before
any code is run (including the DLL's attach code).

The launcher writes `Launcher.log` beside `Launcher.exe` on each start. The log
includes the launch arguments and any argument, process-creation, or injection
errors.

When `/fullscreen` is enabled, the launcher starts the game's `/win` mode and
marks the process for borderless fullscreen. `BugsDecomp.dll` creates each
`BBLiT Game` window as a borderless window on the primary monitor and blocks
later move or resize requests. Using the windowed renderer path avoids the
game's fullscreen focus behavior. The window hooks also keep game windows behind
other apps when focus changes and prevent background hide, minimize, or raise
requests from pulling the game over the app you switched to.
`WindowFix.log` beside the DLL is reset at launch and records the selected
monitor, installed hooks, and background window changes.

XInput controllers are detected automatically. The DLL loads an available
XInput runtime at startup and prefers a connected XInput controller, while
retaining the original DirectInput path as a fallback. The default game button
map follows the conventional Xbox layout; the left stick and D-pad control
movement and menus. `Controller.log` beside the DLL records which XInput
runtime loaded and when a controller connects or disconnects. During active
levels, Start sends Escape once per press to open or close the pause menu, and
its duplicate PSX button bit is suppressed; in front-end menus it remains the
confirm button. Back/Select sends the game's PSX Select input, matching
keyboard Tab. See
[`doc/internals.md`](doc/internals.md) for the virtual button
indices used by the existing joystick map.

The OpenGL pixel format prefers a 24-bit RGB color buffer and a 24-bit depth
buffer. It verifies the format returned by Windows and falls back to 16-bit
color with a 16-bit depth buffer if the preferred format is unavailable. The
OpenGL renderer also scales float vertex RGB by 1.8 for PS1-like brightness,
while leaving alpha unchanged. `Renderer.log` records the selected pixel format,
hook activity, and up to 512 unique draw-state combinations, including texture,
blend, alpha-test, depth, and vertex-alpha state.

NOTE: because the launcher is a DLL injector, it may be incorrectly flagged as a
virus by your AntiVirus. If so, you will need to add the launcher to its list of
exclusions.
