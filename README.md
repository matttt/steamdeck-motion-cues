


# Steam Deck Motion Cue Dots
https://github.com/user-attachments/assets/168230e9-617b-44dc-973d-01c738e015c8

A small Decky plugin that draws accelerometer-driven cue dots over games. 

## Install

Download `SteamDeckMotionCues-0.1.0.zip` from the [latest release](https://github.com/matttt/steamdeck-motion-cues/releases/latest) and install it through Decky's ZIP installer. Use the release asset rather than GitHub's source-code ZIP.

Launch a game in Gaming Mode before enabling Motion Cue Dots. The Enable toggle is unavailable until a game is running, including when testing simulated motion.

The release includes GLFW, GLU, and their X11 support libraries beside the renderer. No additional system packages are needed; SteamOS supplies the standard C/C++ runtime and graphics drivers.

## Controls

- Enable: toggles the cue overlay.
- Simulate motion: uses a looping car-like motion pattern instead of sensor input.
- Dot color: hex color field plus presets.
- Dot amount: controls dot density.
- Transparency: controls dot alpha.
- Motion response: scales how strongly acceleration affects flow and pulsing.

## Build

Install frontend dependencies, then build the Decky bundle:

```sh
pnpm install
pnpm run build
```

Build the native renderer and bundle its libraries using Docker (Linux x86-64, including when building on macOS):

```sh
pnpm run build:backend:docker
```

Alternatively, build on Linux x86-64 with CMake, a C++ compiler, Python 3, patchelf, GLFW, GLU, OpenGL, and X11 development packages installed:

```sh
pnpm run build:backend
```

The native executable and its bundled runtime libraries are placed in `bin/`, the runtime path used by the plugin. The native build also copies the executable to `backend/out/SteamDeckMotionCues`. Library copyright notices are included in `bin/licenses/`, and `bin/libraries.json` records their versions and checksums. The loader searches this directory before system library paths; graphics drivers and the standard C/C++ runtime remain supplied by SteamOS.

After building the frontend and native bundle, create the installable ZIP and its SHA-256 checksum:

```sh
pnpm run package
```

The files are written to `release/SteamDeckMotionCues-0.1.0.zip` and `release/SteamDeckMotionCues-0.1.0.zip.sha256`. Packaging validates the x86-64 binaries and bundle checksums and includes only plugin runtime files and license notices.


## Attribution
- Huge shoutout to TheLogicMaster on github and their [Overlaid repo](https://github.com/TheLogicMaster/OverLaid), from which I learned how to build an overlay and integrate it into a Decky plugin.
- Another huge shoutout to kmicki for https://github.com/kmicki/SteamDeckGyroDSU for their reverse engineering efforts to sniff the steamdeck's imu data
