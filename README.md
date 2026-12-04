


# Steam Deck Motion Cue Dots
https://github.com/user-attachments/assets/168230e9-617b-44dc-973d-01c738e015c8

A small Decky plugin that draws accelerometer-driven cue dots over games. 

## Install

You need [Decky Loader](https://github.com/SteamDeckHomebrew/decky-loader) installed on your Steam Deck.

1. Download `SteamDeckMotionCues-<version>.zip` from the [latest release](https://github.com/matttt/steamdeck-motion-cues/releases/latest). Use that release asset, not GitHub's "Source code" ZIP, which does not contain the built plugin.
2. Put the ZIP on your Deck. Either download it with the browser in Desktop Mode, which saves it to `~/Downloads`, or copy it from another computer over SSH:

   ```sh
   scp SteamDeckMotionCues-*.zip deck@steamdeck.local:Downloads/
   ```

3. In Gaming Mode, open the Quick Access menu (the `...` button), go to the Decky tab and select the gear icon. On the General page, turn on **Developer mode**.
4. Open the **Developer** page, choose **Install Plugin from ZIP File**, browse to the ZIP and confirm the install.
5. Launch a game, open **Motion Cue Dots** from the Decky tab and turn on **Enable**. The toggle stays unavailable until a game is running, including when testing with **Simulate Motion**.

To update, install a newer ZIP the same way. Your settings are kept. To remove the plugin, open Decky's settings, go to **Plugins** and choose **Uninstall** from the plugin's menu.

The plugin runs as the `deck` user and does not ask for root. It reads motion from the controller's built-in IMU, which SteamOS already lets the `deck` user access. The release ships one native executable with GLFW 3.4 linked statically. SteamOS provides libc, libstdc++, OpenGL, X11 and the Wayland client library, so no extra packages are needed.

### Troubleshooting

If the dots do not appear, the plugin panel shows a "Renderer problem" line when the overlay fails to start. To see the full log, SSH into the Deck and run this while you toggle **Enable**:

```sh
journalctl -u plugin_loader -f
```

## Controls

- **Enable** toggles the cue overlay for the current game.
- **Simulate Motion** uses a looping car-like motion pattern for testing.
- **Wave Motion** makes checkerboard dots pulse in size as the field drifts.
- **Dot Style** chooses Inverted dots, the default, which invert the game's colors underneath them so they stay visible on both light and dark scenes, or Transparent dots, drawn in the Dot Color at the chosen Transparency. Dot Color and Transparency only appear for Transparent dots. This uses gamescope's ReShade support, so it replaces any other ReShade effect and keeps gamescope compositing every frame, which costs some battery.
- **Dot Color** offers presets and a custom color picker for Transparent dots.
- **Dot Amount** controls the density of the dots.
- **Dot Size** adjusts the size of each dot.
- **Transparency** adjusts the opacity of Transparent dots.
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

To build directly on Linux x86-64, install CMake 3.14 or newer, C and C++17 compilers, Make, GNU binutils, CA certificates, and pkg-config, the Wayland client development files including `wayland-scanner`, and the GLVND and X11 development headers (Xlib, Xext, Xcursor, Xi, Xinerama and Xrandr).

```sh
pnpm run build:backend
```

Both builds check the executable's direct shared-library dependencies and reject GLIBC versions above 2.35 or GLIBCXX versions above 3.4.30. Only `bin/SteamDeckMotionCues` is exported. The release includes the renderer and frontend license notices in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

After building the frontend and renderer, create the installable ZIP and its SHA-256 checksum.

```sh
pnpm run package
```

The files are written to `release/SteamDeckMotionCues-<version>.zip` and a matching `.sha256` file, where the version comes from `package.json`. Packaging checks that the renderer is a 64-bit x86 ELF executable.


## Attribution
- Huge shoutout to TheLogicMaster on github and their [Overlaid repo](https://github.com/TheLogicMaster/OverLaid), from which I learned how to build an overlay and integrate it into a Decky plugin.
- Another huge shoutout to kmicki for https://github.com/kmicki/SteamDeckGyroDSU for their reverse engineering efforts to sniff the steamdeck's imu data
