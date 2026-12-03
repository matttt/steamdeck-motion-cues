


# Steam Deck Motion Cue Dots
https://github.com/user-attachments/assets/168230e9-617b-44dc-973d-01c738e015c8

A small Decky plugin that draws accelerometer-driven cue dots over games. 

## Install

Download `SteamDeckMotionCues-0.1.0.zip` from the [latest release](https://github.com/matttt/steamdeck-motion-cues/releases/latest) and install it through Decky's ZIP installer. Use the release asset rather than GitHub's source-code ZIP.

Launch a game in Gaming Mode before enabling Motion Cue Dots. The Enable toggle is unavailable until a game is running, including when testing simulated motion.

The release ships one native executable with GLFW 3.4 linked statically. SteamOS provides libc, libstdc++, OpenGL and X11, including the X11 extensions GLFW loads at runtime. No additional packages are needed on the Deck.

## Controls

- **Enable** toggles the cue overlay for the current game.
- **Simulate Motion** uses a looping car-like motion pattern for testing.
- **Wave Motion** makes checkerboard dots pulse in size as the field drifts.
- **Dot Color** offers presets and a custom color picker.
- **Dot Amount** controls the density of the dots.
- **Dot Size** adjusts the size of each dot.
- **Transparency** adjusts dot opacity.
- **Motion Response** scales how strongly acceleration moves the dots.

## Build

Install frontend dependencies and build the Decky bundle.

```sh
pnpm install
pnpm run build
```

Build the Linux x86-64 renderer with Docker on Linux or macOS. The Ubuntu 22.04 build fetches the pinned GLFW 3.4 source archive, verifies its SHA-256 and compiles its X11 backend into the renderer.

```sh
pnpm run build:backend:docker
```

To build directly on Linux x86-64, install CMake 3.14 or newer, C and C++17 compilers, Make, GNU binutils, CA certificates, and the GLVND and X11 development headers (Xlib, Xext, Xcursor, Xi, Xinerama and Xrandr).

```sh
pnpm run build:backend
```

Both builds check the executable's direct shared-library dependencies and reject GLIBC versions above 2.35 or GLIBCXX versions above 3.4.30. Only `bin/SteamDeckMotionCues` is exported. The release includes the renderer and frontend license notices in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

After building the frontend and renderer, create the installable ZIP and its SHA-256 checksum.

```sh
pnpm run package
```

The files are written to `release/SteamDeckMotionCues-0.1.0.zip` and `release/SteamDeckMotionCues-0.1.0.zip.sha256`. Packaging checks that the renderer is a 64-bit x86 ELF executable.


## Attribution
- Huge shoutout to TheLogicMaster on github and their [Overlaid repo](https://github.com/TheLogicMaster/OverLaid), from which I learned how to build an overlay and integrate it into a Decky plugin.
- Another huge shoutout to kmicki for https://github.com/kmicki/SteamDeckGyroDSU for their reverse engineering efforts to sniff the steamdeck's imu data
