# Jabo

A screenshot tool for [glue](#glue-and-river), the desktop built on river,
that stays out of the way.

You press a key, you get a screenshot: saved to disk and copied to the clipboard.
No window opens, nothing asks what to do next.

There are three modes, meant to be bound to keys:

| Mode | What it captures |
| --- | --- |
| `jabo region` | A rectangle you draw on a frozen screen |
| `jabo window` | The active window |
| `jabo monitor` | The active monitor |

A fourth, `jabo all`, captures every monitor into one image, and
`jabo color` picks a colour off the screen instead of a picture.

## Region mode

The only mode with an interface. The screen freezes and dims, keeping
its colours; whatever you drag over is lit back up to full brightness inside a
thin bone-white frame. A plain label under the frame shows the size in pixels.

Releasing the button does not capture anything. The rectangle stays up so it
can be moved and resized until it is exactly right, and is captured when you
confirm it.

| Input | Effect |
| --- | --- |
| Drag on the dark | Draw a rectangle, replacing any earlier one |
| Hold `Shift` while dragging | Make the rectangle a square |
| Hold `Space` while drawing | Move the rectangle instead of sizing it |
| Click a window | Select exactly that window |
| Drag inside the rectangle | Move it |
| Drag an edge or a corner | Resize it |
| Arrow keys | Move the rectangle by one pixel |
| `Ctrl` + arrow keys | Resize it by one pixel, from its bottom right corner |
| `Shift` with either | Ten pixels at a time |
| `Enter`, `Ctrl+S`, or double click on the rectangle | Take the screenshot |
| `A`, `P`, `R`, `T` | Take up the arrow, the pencil, the censor or text ([below](#drawing-on-it)) |
| `Esc` or right click | Cancel, or first put down the tool in hand |

The pointer changes shape to show what a drag would do. `--hints` adds a
reminder of these controls at the bottom of the screen.

The window under the pointer is outlined, and a click selects it. The
rectangle that makes can be adjusted like any other, and since the click
counts as the first half of a double click, a double click on a window
captures it outright. `--no-snap` turns this off.

A small magnifier next to the pointer shows the pixels around it enlarged,
with the one being pointed at marked in the middle. It is there while you aim
and while you pull a corner or an edge, and gone once the rectangle is at
rest. `--no-magnifier` turns it off.

The screen is captured *before* the overlay appears, so menus, tooltips and
hover states survive, and the saved pixels are exactly the ones you selected:
the frame is drawn outside the selection, never on top of it. Everything is
done at the monitor's native resolution, so fractional scaling does not blur
or shift anything.

A selection lives on one monitor; it cannot span two.

### Drawing on it

Once there is a rectangle, a small strip of tools sits beside it: four
tools, the colours they draw in, and an undo button.

| Tool | Key | What a drag does |
| --- | --- | --- |
| Arrow | `A` | An arrow from where the drag starts to where it ends |
| Pencil | `P` | A freehand line; a click leaves a dot |
| Censor | `R` | A rectangle that turns what is under it into a mosaic |
| Text | `T` | Nothing; a click starts writing there |

Click a tool or press its key to take it up, and once more to put it down.
While a tool is in hand, drags draw instead of moving or resizing the
rectangle, and `Esc` or a right click puts the tool down rather than
cancelling. The arrow keys still move the rectangle.

| Input | Effect |
| --- | --- |
| Click a colour | The tools draw in it from then on, and text being written takes it too |
| Hold `Shift` while drawing | An arrow in steps of 45 degrees, a straight pencil line, a square mosaic |
| `Ctrl+Z`, or the undo button | Take back the last thing drawn or written |

While text is being written, the keyboard writes it, in your keyboard
layout: `Backspace` takes a character back, `Shift+Enter` starts a new line,
and `Enter` or `Esc` finishes, keeping the text tool in hand. A click
somewhere else finishes too, and starts new text there. `Ctrl+Z` and
`Ctrl+S` still work as ever. Text is bold, in the colour picked, with a rim
that keeps it readable on any background, and sized by `--annotate-width`
(18 pixels at the default 4). Text cannot be edited again once finished;
undo it and write it anew.

What is drawn ends at the frame, and ends up in the picture exactly as it
looks. It belongs to the rectangle: moving the rectangle takes it along,
resizing leaves it where it is, and selecting a new rectangle throws it
away. A mosaic is always made of what is under it now, so one that is moved
censors the place it was moved to.

The mosaic's blocks are never smaller than a line of ordinary text is tall,
and each is the plain average of what it covers. That is enough to make text
unreadable, but an average still says something about what it was made from:
for a secret that matters, cover generously.

`--annotate-color` and `--annotate-width` set the colour that is in hand at
first and how wide the lines are, which also sets how big text is:

```sh
jabo region --annotate-color '#00c2ff' --annotate-width 6
```

A colour that is not one of the eight takes the place of the first of them.

### A set shape or size

`--aspect W:H` keeps the rectangle in one shape while it is drawn and
resized, whichever corner or edge is pulled:

```sh
jabo region --aspect 16:9
```

A window selected with a click keeps its own shape.

`--size WxH` goes further and fixes the size, in the monitor's pixels. The
rectangle follows the pointer until a click puts it down; after that it can
be moved, with the pointer or the arrow keys, but not resized. `Enter`
captures it wherever it is, and so does a double click.

```sh
jabo region --size 1280x720
```

Of the two, the one given last counts.

### Without the overlay

`jabo region --last` captures the region you selected last time again, on the
same monitor, without showing anything. `jabo region --geometry X,Y,WxH`
does the same for a rectangle you name, counted in the pixels of the active
monitor or of the one given with `--monitor`:

```sh
jabo region --geometry 0,0,1280x720 --monitor DP-1
```

## Color mode

`jabo color` freezes the screen like region mode does, but leaves it
undimmed, since it is the colours that matter. A larger magnifier follows
the pointer and names the colour of the pixel in its middle. A click, or
`Enter`, takes it; `Esc` or a right click cancels.

The colour is printed on standard output and copied to the clipboard as
text. No file is written.

```sh
jabo color                       # #1a2b3c
jabo color --color-format rgb    # rgb(26, 43, 60)
jabo color --color-format hsl    # hsl(210, 40%, 17%)
```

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

glue binds them out of the box: `Print` for a region, `Ctrl+Print` for the
window and `Ctrl+Shift+Print` for the monitor. They can be changed in the
`[bindings]` section of `~/.config/glue/config.toml`.

`jabo color` has no key there yet; add one the same way:

```toml
[bindings]
"Shift+Print" = "spawn jabo color"
```

Once the package is installed, Jabo also shows up in the launcher, with each
mode as a separate action.

## Options

```
jabo <mode> [options]

  -d, --dir DIR        Save into DIR (default: <Pictures>/Screenshots)
  -f, --file FILE      Save to exactly this file instead; - writes the
                       image to standard output
  -n, --no-save        Do not write a file
  -c, --no-clipboard   Do not copy the image to the clipboard
  -m, --monitor NAME   Monitor for monitor mode and --geometry (e.g. DP-1)
  -p, --pointer        Include the mouse pointer
  -w, --wait SECONDS   Wait before capturing
      --format FORMAT  File format: png, jpg or webp (default: png, or
                       what the name given to --file ends in)
      --quality N      jpg and webp: 1 to 100 (default: 90); webp at 100
                       is lossless
      --name PATTERN   File name without the extension, as a strftime
                       pattern (default: ss_%Y%m%d_%H%M)
      --notify         Show a notification after a capture too, not only
                       when one fails
      --exec COMMAND   Run COMMAND through sh once the file is saved,
                       with its path as $1 and in $JABO_FILE; a
                       command without a $ gets the path put after it
      --no-decoration  Window mode: leave out the title bar and borders
      --last           Region mode: capture the last selected region
                       again, without asking
      --geometry X,Y,WxH
                       Region mode: capture this rectangle of the monitor
                       (in its own pixels), without asking
      --aspect W:H     Region mode: keep the rectangle in this shape,
                       16:9 for instance
      --size WxH       Region mode: a rectangle of exactly this size, in
                       the monitor's pixels, that is only put in place
      --font FAMILY    Region mode: font of the overlay (default: sans-serif)
      --hints          Region mode: show the controls at the bottom
      --no-magnifier   Region mode: no close-up next to the pointer
      --no-snap        Region mode: a click does not select a window
      --annotate-color COLOR
                       Region mode: the colour annotations start in,
                       #rrggbb or a name (default: red)
      --annotate-width N
                       Region mode: how wide lines are drawn, in
                       pixels, which also sizes text (default: 4)
      --color-format FORMAT
                       Color mode: hex, rgb or hsl (default: hex)
      --config FILE    Read the defaults from FILE instead of
                       <config>/jabo/config
      --no-config      Do not read a configuration file
```

Files are named `ss_20261214_1657.png` and are never overwritten; a second
capture in the same minute becomes `ss_20261214_1657_2.png`. `--name` takes
another pattern, for instance `--name 'shot %F %T'`.
`<Pictures>` is your XDG pictures folder.

The clipboard always gets a PNG, whatever format the file is in. JPEG has no
transparency, so the see-through parts of a window capture are laid over
white.

The path of the saved file is printed on standard output, so scripts can pick
it up:

```sh
file=$(jabo region) && some-uploader "$file"
```

`--file -` sends the image itself down standard output instead, in the
format `--format` names, and no file is written and no path printed:

```sh
jabo region --file - | some-uploader
```

jabo will not do this into a terminal.

### Running a command afterwards

`--exec` runs a command once the file is saved, which is the way to hand a
capture on when jabo is started from a key and there is no script around it:

```sh
jabo region --exec gimp
jabo region --exec 'curl -sF "file=@$1" https://example.org/upload | wl-copy'
```

The command goes through `sh`. The path of the file is its `$1` and is also
in the environment as `JABO_FILE`. A command with no `$` in it, like the
`gimp` above, could not get at either, so the path is put after it as its
last argument.

jabo waits for the command and takes its failure for its own: a status other
than zero makes jabo exit with `1` and say so, as a notification when it was
started from a key. Other captures are not held up while it runs. What the
command prints comes out after the path of the file.

Without a file there is nothing to run it on: with `--no-save` or
`--file -`, and in color mode, the command is left alone. An empty one,
`--exec ''`, is none at all, which turns off the one in the configuration
file for a single capture.

Exit status is `0` after a capture, `1` on an error and `2` when a region
selection was cancelled.

The package comes with a man page, `man jabo`, and with completions for
fish, bash and zsh.

Only one jabo runs at a time. Starting a second one while a capture is still
in progress prints an error and exits with status `1`.

When something goes wrong and jabo was not started from a terminal, which is
how it runs from a key, the error is shown as a desktop notification:
otherwise a failure would look like nothing happened. In a terminal the
message on standard error is all there is, unless `--notify` is given, which
also announces every capture that worked.

## Configuration

Options you always want can go into `~/.config/jabo/config` (or wherever
`XDG_CONFIG_HOME` points), so that the key bindings stay plain `jabo region`.
Each line is one of the long options above without its dashes. An option
that takes a value gets it after an equals sign; a switch stands alone, or
is set to `yes` or `no`. Lines that start with `#` are comments.

```ini
# Where and how captures are kept
dir = ~/Pictures/Shots
format = webp
quality = 95
name = shot_%F_%H%M%S

# The region overlay
hints
font = Noto Sans

# Open every capture in an editor
exec = gimp
```

The command line is read after the file and wins over it. A switch the file
turns on cannot be turned off from the command line, though: for that there
is `--no-config`, which ignores the file, and `--config FILE`, which reads
another one.

`file`, `last` and `geometry` describe a single capture and cannot be set in
the file. A mistake in the file is an error, not something to guess around:
jabo names the line and takes no screenshot.

## How it works

- **Capture** goes through the `ext-image-copy-capture` Wayland protocol:
  the compositor copies a monitor into a shared-memory buffer. There is no
  portal dialog and no intermediate file.
- **The region overlay** is one `wlr-layer-shell` surface per monitor showing
  that monitor's frozen frame. Only the parts that change are redrawn and sent
  to the compositor.
- **The windows** that a click can select are asked from gluewm, which
  places them: one question on its socket. This takes a few milliseconds; if
  it does not work, the overlay simply has no windows to offer.
- **The clipboard** uses `ext-data-control`. On Wayland the program that owns
  the clipboard has to stay alive to hand the data out, so after a capture a
  small `jabo-clipboard` process stays in the background. It exits as soon as
  you copy something else.

### glue and river

On glue nothing has to be set up. [river](https://codeberg.org/river/river)
is a compositor that leaves the windows to a separate program, which on glue
is gluewm, so that is where jabo asks what a Wayland compositor does not tell
its clients: which monitor and which window are the active ones, and where
the windows are. It needs a gluewm that answers the `layout` request
(`gluectl layout` shows what it says).

- `jabo window` is the active window cut out of a picture of the screen, with
  the title bar and the border gluewm draws around it, or with
  `--no-decoration` only what the application draws. Something lying on top
  of the window is in the picture too.
- Under river with another window manager, or on any other compositor with
  `ext-image-copy-capture`, the modes that need no such answer still work:
  `region`, `monitor`, `all` and `color`. `jabo window` says that it cannot
  tell which window is active, a click in region mode selects no window, and
  `jabo monitor` without `--monitor` takes the first monitor.

## Building by hand

Jabo needs `wayland-client`, `wayland-protocols` (1.39 or newer), `cairo`,
`libpng`, `libjpeg`, `libwebp` and `libsystemd`, and is built with Meson:

```sh
nix develop            # or install the dependencies yourself
meson setup build
ninja -C build
meson test -C build
```

The tests cover what can be checked without a screen: pixel format
conversion, cropping, the encoders, colours as text, the lines of the
configuration file, the mosaic and the shapes that are drawn onto a
selection, the arithmetic of rectangles (window positions in a monitor's
pixels, a drag that keeps its shape), setting the picture of a turned
monitor upright, and reading what gluewm answers.

The build also produces `build/jabo-preview`, which renders the overlay into
PNG files without touching the screen. It is the quick way to work on the
look, all of which lives in `src/render.c`:

```sh
./build/jabo-preview /tmp/out        # hover.png, select.png, annotate.png, pick.png, ...
./build/jabo-preview /tmp/out 2      # the same at 2x scale
```

## Source layout

| File | Role |
| --- | --- |
| `src/main.c` | Command line, saving, the order of things |
| `src/capture.c` | Capture through `ext-image-copy-capture` |
| `src/glue.c` | Asking gluewm where the windows are |
| `src/json.c` | Reading its answer |
| `src/region.c` | The overlay: Wayland surfaces, pointer and keyboard |
| `src/render.c` | What the overlay looks like |
| `src/annot.c` | What is drawn onto a selection: arrows, pencil lines, mosaics, text |
| `src/image.c` | Pixel format conversion, cropping, encoding |
| `src/geom.c` | Rectangles: `--geometry`, where the windows are, drags that keep a shape |
| `src/conf.c` | The lines of the configuration file |
| `src/notify.c` | The notification |
| `src/clipboard.c` | The background clipboard owner |
| `src/shm.c` | Shared-memory buffers for the overlay |
| `data/` | The desktop file, the man page, the completions |
| `tools/` | The overlay preview |
| `tests/` | The tests |

## History

Jabo began in 2025 as grim and slurp joined into a single program for
wlroots compositors. Version 2 was a rewrite for KDE Plasma that shares no
code with them, but owes them the idea. It has since left Plasma and gone
back to wlroots, for river and the glue desktop.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).

`protocols/wlr-layer-shell-unstable-v1.xml` comes from the wlroots project and
carries its own permissive license in its header.
