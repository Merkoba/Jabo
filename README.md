# Jabo

A screenshot tool for KDE Plasma on Wayland that stays out of the way.

You press a key, you get a screenshot: saved to disk and copied to the clipboard.
No window opens, nothing asks what to do next.

There are three modes, meant to be bound to keys:

| Mode | What it captures |
| --- | --- |
| `jabo region` | A rectangle you draw on a frozen screen |
| `jabo window` | The active window |
| `jabo monitor` | The active monitor |

A fourth, `jabo all`, captures every monitor into one image.

## Region mode

The only mode with an interface. The screen freezes and sinks into a cold,
drained dark; whatever you drag over is lit back up in full colour inside a
thin bone-white frame. A plaque under the frame shows the size in pixels.

Releasing the button does not capture anything. The rectangle stays up so it
can be moved and resized until it is exactly right, and is captured when you
confirm it.

| Input | Effect |
| --- | --- |
| Drag on the dark | Draw a rectangle, replacing any earlier one |
| Hold `Space` while drawing | Move the rectangle instead of sizing it |
| Drag inside the rectangle | Move it |
| Drag an edge or a corner | Resize it |
| `Enter`, `Ctrl+S`, or double click on the rectangle | Take the screenshot |
| `Esc` or right click | Cancel |

The pointer changes shape to show what a drag would do. `--hints` adds a
reminder of these controls at the bottom of the screen.

The screen is captured *before* the overlay appears, so menus, tooltips and
hover states survive, and the saved pixels are exactly the ones you selected:
the frame is drawn outside the selection, never on top of it. Everything is
done at the monitor's native resolution, so fractional scaling does not blur
or shift anything.

A selection lives on one monitor; it cannot span two.

## Installing on NixOS

Add the flake as an input and put the package in your system packages:

```nix
{
  inputs.jabo.url = "path:/mnt/struct_1/code/jabo";

  outputs = { nixpkgs, jabo, ... }: {
    nixosConfigurations.myhost = nixpkgs.lib.nixosSystem {
      modules = [
        ({ pkgs, ... }: {
          environment.systemPackages = [
            jabo.packages.${pkgs.stdenv.hostPlatform.system}.default
          ];
        })
      ];
    };
  };
}
```

There is also an overlay (`jabo.overlays.default`, which adds `pkgs.jabo`),
and for a quick install without touching the system configuration:

```sh
nix profile install .
```

## Trying it without installing

```sh
./run.sh            # region capture
./run.sh window
./run.sh monitor
./run.sh --help
```

`run.sh` builds the flake and passes its arguments on to `jabo`.

## Binding the keys

In System Settings, open **Keyboard → Shortcuts**, choose **Add New →
Command or Script…** and create one entry per mode:

| Command | Suggested key |
| --- | --- |
| `jabo region` | `Print` |
| `jabo window` | `Meta+Print` |
| `jabo monitor` | `Shift+Print` |

Spectacle owns the `Print` keys by default. Plasma will offer to reassign them
when you pick a key that is taken.

Once the package is installed, Jabo also shows up under **Add New →
Application…**, with each mode as a separate action.

## Options

```
jabo <mode> [options]

  -d, --dir DIR        Save into DIR (default: <Pictures>/Screenshots)
  -f, --file FILE      Save to exactly this file instead
  -n, --no-save        Do not write a file
  -c, --no-clipboard   Do not copy the image to the clipboard
  -m, --monitor NAME   Monitor to capture in monitor mode (e.g. DP-1)
  -p, --pointer        Include the mouse pointer
  -w, --wait SECONDS   Wait before capturing
      --shadow         Window mode: include the window's shadow
      --no-decoration  Window mode: leave out the title bar and borders
      --font FAMILY    Region mode: font of the overlay (default: serif)
      --hints          Region mode: show the controls at the bottom
```

Files are named `ss_20261214_1657.png` and are never overwritten; a second
capture in the same minute becomes `ss_20261214_1657_2.png`.
`<Pictures>` is your XDG pictures folder.

The path of the saved file is printed on standard output, so scripts can pick
it up:

```sh
file=$(jabo region) && some-uploader "$file"
```

Exit status is `0` after a capture, `1` on an error and `2` when a region
selection was cancelled.

## How it works

- **Capture** goes through KWin's own `org.kde.KWin.ScreenShot2` D-Bus
  interface, which hands the raw pixels over a pipe. This is what Spectacle
  uses. There is no portal dialog and no intermediate file.
- **The region overlay** is one `wlr-layer-shell` surface per monitor showing
  that monitor's frozen frame. Only the parts that change are redrawn and sent
  to the compositor.
- **The clipboard** uses `ext-data-control`. On Wayland the program that owns
  the clipboard has to stay alive to hand the data out, so after a capture a
  small `jabo-clipboard` process stays in the background. It exits as soon as
  you copy something else.

This makes Jabo KDE-only. The capture code is isolated in `src/kwin.c`, so
another backend would be a contained piece of work.

### Permissions

KWin restricts its screenshot interface. A program is allowed in when an
installed `.desktop` file has an `Exec=` line naming that exact binary and
lists `X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2`. The package
installs such a file, which is also why the Nix package must not wrap the
binary.

On the system this was developed on (KWin 6.8.4) an unregistered build was
let in as well, so `./run.sh` and development builds work without any setup
there. If yours is refused, Jabo prints the exact `Exec=` line KWin expects;
put it in a file under `~/.local/share/applications/`.

## Building by hand

Jabo needs `wayland-client`, `wayland-protocols` (1.39 or newer), `cairo`,
`libpng` and `libsystemd`, and is built with Meson:

```sh
nix develop            # or install the dependencies yourself
meson setup build
ninja -C build
```

The build also produces `build/jabo-preview`, which renders the overlay into
PNG files without touching the screen. It is the quick way to work on the
look, all of which lives in `src/render.c`:

```sh
./build/jabo-preview /tmp/out        # hover.png, select.png, select-hints.png, ...
./build/jabo-preview /tmp/out 2      # the same at 2x scale
```

## Source layout

| File | Role |
| --- | --- |
| `src/main.c` | Command line, saving, the order of things |
| `src/kwin.c` | Capture through KWin's D-Bus interface |
| `src/region.c` | The overlay: Wayland surfaces, pointer and keyboard |
| `src/render.c` | What the overlay looks like |
| `src/image.c` | Pixel format conversion, cropping, PNG encoding |
| `src/clipboard.c` | The background clipboard owner |
| `src/shm.c` | Shared-memory buffers for the overlay |
| `tools/` | The overlay preview |

## History

Jabo began in 2025 as grim and slurp joined into a single program for
wlroots compositors. Version 2 is a rewrite for KDE Plasma and shares no code
with them, but it owes them the idea.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).

`protocols/wlr-layer-shell-unstable-v1.xml` comes from the wlroots project and
carries its own permissive license in its header.
