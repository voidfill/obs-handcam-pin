# Handcam Tools

An OBS Studio plugin for people who show a handcam (or mouse cam): a camera filming your
mouse hand while you play. It fixes the two things that make handcams look off.

- **[Straighten](#straighten):** film your mousepad from any angle and show it as if the
  camera were right above it. Mount the camera wherever it fits without your monitor
  getting in the way, then drag four corners onto your mousepad.
- **[Anti-lag](#anti-lag):** webcams arrive late, so your hand trails the game. Handcam
  Tools measures how late yours is and delays the game and its sound to match. Only your
  stream and recordings are delayed, never the game you're playing.

![The editor: a mousepad filmed at a steep angle in the live camera view, with a corner handle on each of its corners (left), the straightened handcam (right), and the anti-lag controls below](docs/editor.jpg)

You set both up in a small editor with a live view of your camera, in your browser or as
a dock inside OBS.

**You need** a camera that films your hand and mousepad, already added to OBS 31 or newer
as a source. The plugin is made for handcams only: it isn't designed or tested for
facecams or other cameras.

> **Status:** tested on Windows 11 with OBS 32.2, using both the Direct3D 11 and
> OpenGL renderers. The Linux and macOS builds come from CI and haven't been tried
> on real machines yet. If you run one, please
> [open an issue](../../issues) to say whether it works.

## Install

### Windows

Open PowerShell (press Start, type `PowerShell`, press Enter), paste this line and
press Enter:

```powershell
irm https://github.com/voidfill/obs-handcam-tools/releases/latest/download/install.ps1 | iex
```

(In Command Prompt instead, run
`powershell -c "irm https://github.com/voidfill/obs-handcam-tools/releases/latest/download/install.ps1 | iex"`.)

It downloads the latest release, checks its checksum and installs it into
`C:\ProgramData\obs-studio\plugins\handcam-tools`. That folder works for every
OBS 31+ install: the installer from obsproject.com, Steam, winget and so on. If OBS
is open, it waits for you to close it. If an old copy of the plugin is in OBS's own
program folder (for example from copying files there by hand), it removes that copy,
which may need one admin prompt. It also removes the plugin's old version,
[Handcam Pin](#coming-from-handcam-pin). You can [read the script](install/install.ps1)
first.

### macOS and Linux

Paste this into a terminal:

```bash
curl -fsSL https://github.com/voidfill/obs-handcam-tools/releases/latest/download/install.sh | sh
```

It installs into your own OBS plugin folder, with no `sudo`. On Linux it finds the
regular, Flatpak and Snap OBS and uses the folder that version loads from. On
macOS, files downloaded with `curl` aren't quarantined, so Gatekeeper doesn't
complain. You can [read the script](install/install.sh) first.

Then start OBS and continue with [Straighten](#straighten). In the OBS log you should see
`[handcam-tools] loaded version …`.

**Updating:** run the same command again. Your corners and shape are stored in
your OBS scene collection, so they're kept. **Uninstalling:** switch
[Anti-lag](#anti-lag) off if you use it (see there for why), close OBS and delete the
folder the installer printed.

### Coming from Handcam Pin

Handcam Tools is the new name of Handcam Pin (up to version 0.3.0). Install it with the
command above: it removes the old version, and your corners, shape and scenes are kept.
Your filter keeps the name it has in OBS. Two things to do by hand:

- If you use the editor as a dock, copy the new *Dock URL* from the filter into
  *Docks → Custom Browser Docks*.
- If you install from the zip, delete the old `handcam-pin` folder first. While it's
  there, Handcam Tools doesn't load, because the two would clash.

<details><summary>Manual install from the zip</summary>

Download the zip for your OS from the [Releases](../../releases) page and close OBS.

**Windows:** right-click the zip → *Extract All…* and type `C:\ProgramData\obs-studio\plugins`
as the destination. Windows creates any missing folders, and no admin rights are
needed. (`ProgramData` is hidden in Explorer, but typing the path works.) You should
end up with:

```
C:\ProgramData\obs-studio\plugins\handcam-tools\handcam-tools.dll            ← loaded by OBS 33+
C:\ProgramData\obs-studio\plugins\handcam-tools\bin\64bit\handcam-tools.dll  ← loaded by OBS 31–32
C:\ProgramData\obs-studio\plugins\handcam-tools\data\
```

The DLL is in there twice on purpose, so the same folder works with every OBS
version. Don't also copy it into OBS's program folder (for Steam,
`steamapps\common\OBS Studio`). OBS doesn't need it there, and an old copy there can
be loaded instead of a newer one.

**Portable OBS** ignores `ProgramData`. For OBS 33+, copy the whole `handcam-tools`
folder to `<OBS folder>\plugins\`. For OBS 31–32, use the old layout (this needs
admin rights under `C:\Program Files`):

```
<OBS folder>\obs-plugins\64bit\handcam-tools.dll        ← from handcam-tools\bin\64bit\
<OBS folder>\data\obs-plugins\handcam-tools\            ← contents of handcam-tools\data\
```

**Linux:** extract the zip into `~/.local/share/obs-studio/plugins/` for OBS 33+, or
`~/.config/obs-studio/plugins/` for OBS 31–32. For the Flatpak, use
`~/.var/app/com.obsproject.Studio/data/obs-studio/plugins/` (33+) or
`~/.var/app/com.obsproject.Studio/config/obs-studio/plugins/` (31–32). For the Snap,
use `~/snap/obs-studio/current/.local/share/obs-studio/plugins/` (33+) or
`~/snap/obs-studio/common/.config/obs-studio/plugins/` (31–32). Keep only one copy:
OBS 33 prefers the first location.

**macOS:** copy `handcam-tools.plugin` into `~/Library/Application Support/obs-studio/plugins/`.
The bundle is ad-hoc signed, not notarized. If you downloaded it in a browser and
macOS refuses to load it, run:

```bash
xattr -dr com.apple.quarantine ~/Library/Application\ Support/obs-studio/plugins/handcam-tools.plugin
```
</details>

## Straighten

1. **Add the filter.** Right-click your handcam source → *Filters* → **+** → *Handcam Tools*.
   (The editor can also add it for you, see step 3.)
2. **Turn on obs-websocket.** Tick *Tools → WebSocket Server Settings → Enable WebSocket
   server*. That's all: you don't need to copy the password, the plugin passes it
   to the editor.
3. **Open the editor.** Click *Open editor* at the top of the filter's properties. It
   opens in your browser and connects by itself. To keep it inside OBS instead, copy
   the *Dock URL* shown below the button into *Docks → Custom Browser Docks*.
4. **Pick your handcam** from the *Source* dropdown. Sources that already have the
   filter are listed first. If your handcam doesn't have it yet, press **Add filter**.
   The left pane shows the camera as the filter receives it (unwarped, a few
   frames per second), with the saved corners on top.
5. **Drag the corners** onto the four corners of your mousepad. The right-hand
   pane shows the real OBS output live.
6. **Set the shape.** Enter your mousepad's real size (e.g. 49 × 42 cm) so the
   result isn't stretched, or pick *Square* or *Same as camera*.

Tip: the output's pixel size changes when you change the shape, which resizes the
source in your scene. To keep its box fixed, right-click the source in the scene →
*Transform → Edit Transform*, then under *Bounds* switch the dropdown from
*Automatic* to *Fit* (OBS 32.1+). On OBS 31–32.0 the same setting is called
*Bounding Box Type: Scale to inner bounds*.

## Anti-lag

A webcam needs time to expose, process and send each picture, often around a tenth of a
second. The game is captured almost at once, so your hand visibly moves after the flick it
caused. The camera can't be made earlier, so anti-lag shows everything else later.

In the editor, press **Calibrate**, then **Start**, and move your mouse around in view
of the camera for about 7 seconds. That measures how late your camera is and switches
anti-lag on. From then on everything below the handcam in the source list, and all
sound, comes later by that time, so your hand and the game line up.

- **Fine-tune with − and +**, one frame at a time: + if your hand still trails the game,
  − if it leads. Calibrating compares your hand with the mouse itself, not with the
  game, so games that react slowly may need a frame or two less.
- **No calibration needed:** you can also tick *Anti-lag* and type the delay in ms
  (up to 1000).
- **Nothing to set up in your scenes.** The plugin adds a *Handcam Anti-lag* item right
  below the handcam in every scene that shows it, and removes it when you switch
  anti-lag off. Whatever you put above it (alerts, a frame around the handcam) stays
  live. Scenes without the handcam aren't delayed.
- **Sound** is delayed through OBS's own *Sync Offset* (*Advanced Audio Properties*), on
  top of any offset you set yourself. The camera's own microphone is left alone.
- **Your stream, recordings and replays are delayed, the game you play is not.**
- **In Studio Mode** only the program is delayed. The preview stays live, so you can edit
  the scene as usual.
- **Cost:** one copy in and one copy out per frame on the graphics card, plus video
  memory for the waiting frames. At 1080p60 that's about 8 MB per frame: 58 MB for
  100 ms. The editor shows the current amount.

**Switch anti-lag off before you uninstall the plugin.** Otherwise the sound keeps its
extra sync offset until you reset it in *Advanced Audio Properties*.

**A slower camera is a later camera.** In dim light, many webcams expose for longer and
send only 10–15 pictures a second, whatever OBS says. More light, or a shorter manual
exposure (*Camera settings* → *Configure Video*), makes the picture smoother and less
late. The fps counter next to *Camera settings* shows what the camera really sends, in
yellow below 27 and red below 18. Click it for advice, and calibrate again after changing
the camera.

## FAQ

**How do I fix a handcam that's out of sync with the game?**
Switch on [Anti-lag](#anti-lag) and press *Calibrate*. Your webcam is late, often by around
100 ms, so the plugin shows the game and plays its sound that much later in your stream or
recording. You could do the same by hand, with OBS's *Render Delay* filter on every other
source and a sync offset on every audio source, but you'd have to guess the delay and
keep it all in step yourself.

**How do I straighten a handcam filmed from an angle?**
Add the filter and drag its four corners onto your mousepad, see [Straighten](#straighten).
This is also called perspective or keystone correction. The output keeps your mousepad's
real proportions.

**Does it add input lag to my game?**
No. It only works on the picture and sound OBS records or streams. The game itself is
never touched or slowed down.

**Which games and cameras does it work with?**
Any game OBS can capture, from aim trainers like KovaaK's and Aimlabs to Valorant, CS2 or
Overwatch, and any camera OBS can use as a source.

**Why does my handcam only run at 15 fps?**
In dim light many webcams lengthen their exposure and send fewer pictures, whatever OBS
asks for. More light helps, or set the exposure by hand in *Camera settings* →
*Configure Video*. The editor's fps counter shows what your camera really sends.

## Editor controls

| Action | How |
| --- | --- |
| Move a corner | Drag its handle (a magnifier appears) |
| Move the whole quad | Drag inside it |
| Nudge | Arrow keys move the selected corner or the whole quad by 1 px. Hold *Shift* for 10 px, *Alt* for ¼ px |
| Select a corner | Click it, or press *Tab* while the canvas has focus. *Esc* deselects |
| Rotate 90° | Cycles the corners (TL←BL←BR←TR), turning the output a quarter turn |
| Mirror | Swaps left and right corners |
| Reset | Back to the default 10 % inset |
| Shape | *Mousepad size* (width × height), *Square* or *Same as camera* |
| Camera settings | Opens the source's OBS properties (focus, exposure etc. are under *Configure Video* on Windows) |
| fps counter | Pictures the camera really sends per second. Yellow or red means too few, click it for advice |
| Anti-lag, −, +, Calibrate | See [Anti-lag](#anti-lag) |
| grid / preview | Toggle the perspective grid and the live output pane |
| live | Keep the raw camera view updating. Turn it off to freeze it; *Grab frame* then takes a sharp still (up to 1920 px) |

The thick green edge is the top of the output. Changes are sent to OBS while you
drag, and changes made in OBS (sliders, the buttons in the filter dialog) appear in
the editor within about half a second.

**How the editor gets the connection details.** On every start, and when you press
*Open editor*, the plugin writes a copy of `editor.html` into OBS's
`plugin_config/handcam-tools/` folder with obs-websocket's port and password filled
in. *Open editor* and the *Dock URL* use that copy, so a password change is picked
up after the next OBS start. If the editor can't connect, it tells you to enable the
WebSocket server and retries until you do.

**If the editor takes 20 seconds to connect after OBS starts,** Windows is looking for a
network proxy first, which holds up every connection of OBS's built-in browser, even to
the same PC. Turn off *Windows Settings → Network & internet → Proxy → Automatically
detect settings* (unless your network needs it) and it connects at once.

To connect to OBS on another computer, open the editor's *Connection* section and enter
its address and password.

You can pass settings in the URL, for example
`editor.html?host=127.0.0.1&port=4455&source=Handcam&filter=Handcam%20Tools`.
Connection settings (including the password, unless you untick *remember*) are
kept in the browser's local storage.

## Filter settings

| Setting | Meaning |
| --- | --- |
| `lag_on`, `lag_ms` | Anti-lag on/off and the delay in milliseconds (0–1000, rounded to whole frames). |
| `tl_x` … `bl_y` | The four corners in normalized source coordinates (0–1, origin top-left). Default: 10 % inset. |
| `shape` | `pad` (default): use the mousepad size below. `square`: 1:1. `source`: same ratio as the camera. |
| `pad_width`, `pad_height` | Real mousepad size, labelled cm. Only the ratio matters, so mm or inches work too. Default: 45 × 40. |

You never set pixels. The output is the largest size with the chosen ratio that
fits inside the camera frame, so no pixels are invented. A 1920×1080 camera gives
1920×853 for a 90 × 40 cm pad and 1080×1080 for *Square*. The size only changes
when the shape or the camera resolution changes, never while you drag corners.

The filter dialog also has Rotate 90°, Mirror and Reset buttons and sliders for fine
tweaks. Non-convex or degenerate quads are ignored, and the last valid warp stays
active.

## Building from source

Only the libobs headers are needed, with no OBS install, SDK or CMake. They are not
committed: on the first build, `build.sh` downloads them for the OBS release pinned
in [`OBS_VERSION`](OBS_VERSION) (currently 31.1.2) into the gitignored `vendor/`
folder, so the first build needs `git` and internet. To build against another OBS
release, change `OBS_VERSION`; the next build fetches the matching headers.

```bash
./build.sh            # build into dist/stage/
./build.sh package    # build + zip
./build.sh install    # build + copy into your per-user OBS plugin folder
```

| OS | Needs | Notes |
| --- | --- | --- |
| Linux | `cc` (gcc/clang) | libobs symbols are left undefined and resolved when OBS loads the plugin |
| macOS | Xcode command line tools | Universal binary, `-undefined dynamic_lookup`, ad-hoc signed |
| Windows | [Zig](https://ziglang.org) 0.15+, Git Bash | `zig dlltool` makes `obs.lib` from `windows/obs.def`. If you call a new libobs function, add it there |

CI (`.github/workflows/build.yml`) builds on native Linux, Windows and macOS runners.
Pushing a `v*` tag publishes a GitHub release with the three zips and the two
install scripts from [`install/`](install), with that release's version and zip
checksums filled in. Both scripts also install a local zip if you set
`HANDCAM_TOOLS_ZIP` to its path, which is how CI tests them.

## How it works

- **What it's made of.** A native plugin in plain C that depends only on libobs, with no Qt and
  no obs-shaderfilter.
- **Why "Open editor" isn't a link button.** OBS's URL buttons only open
  `http(s)` links, so the button asks the OS to open the bundled HTML file instead.
- **How the raw view works.** obs-websocket can only screenshot a source with its
  filters applied, so the plugin answers the editor itself (an obs-websocket vendor
  request, `handcam-pin` / `GetRawFrame`; the vendor still has the plugin's old name): it
  copies its own input while rendering,
  scaled down to about the size the editor shows it (up to 1920 px while you drag
  a corner, so the magnifier stays sharp). The filter stays on the whole time, so
  your stream doesn't flicker. Against an older plugin the editor falls back to a
  still taken by briefly switching the filter off.
- **How anti-lag works.** OBS draws a scene from bottom to top, so an item right below the
  handcam sees everything under it as one finished picture. It keeps the last few of
  those in video memory and paints the oldest one back; the handcam is then drawn on
  top, live. The cost doesn't depend on how many sources you have.
- **How calibrating works.** The plugin measures how the picture moves in a tiny copy of
  the camera image and records the mouse at the same time (on Linux and macOS the editor
  page records the mouse). The editor then slides one over the other until they fit. It
  works with any camera angle, because only the timing counts. Nothing is measured or
  recorded outside those few seconds.
- **An idle editor costs nothing.** Both live panes stop polling OBS after a minute
  without mouse or keyboard activity in the editor (handy when it stays open as a
  dock while you stream) and resume as soon as you move the mouse over it. With
  the editor closed and anti-lag off, the plugin only does the warp.

## License

GPL-2.0-or-later (it links against libobs). See [LICENSE](LICENSE).
