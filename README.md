# OLED Guard

A small Windows utility that reduces OLED burn-in from the parts of the screen that never change: the taskbar, the desktop wallpaper and icons, and anything left open while you are away.

It never auto-hides the taskbar. It draws a click-through black layer over it, so the taskbar stays visible and usable, only darker. Every effect only darkens, and every moving effect is uniform over time, so each pixel gets the same average dimming.

- One file, about 550 KB, no runtime to install. Use the installer or just run the exe.
- Windows 10 version 1809 or later, or Windows 11. 64-bit.
- Settings are kept in `OLEDGuard.ini` next to the exe.

## Install

Get both files from the [latest release](https://github.com/kosherplay-betatester/OLED_GAURD/releases/latest).

- **`OLEDGuardSetup.exe`** installs for your user account only, without administrator rights, into `%LocalAppData%\Programs\OLED Guard`. It adds a Start-menu entry and an entry under *Installed apps* for uninstalling. Three optional tick boxes: start with Windows (ticked), install updates automatically (not ticked), desktop shortcut (not ticked).
- **`OLEDGuard.exe`** is the same program as a portable file. Put it in any folder you can write to and run it.

The files are not code-signed, so Windows SmartScreen may ask for confirmation the first time.

## Quick start

1. Start OLED Guard. The taskbar dims at once and a dark band starts to travel along it.
2. Find the tray icon. Windows puts new icons in the `^` overflow next to the clock; drag it onto the taskbar to keep it visible.
3. Left-click the icon to turn protection off and on. Right-click it for the menu. Choose **Settings…** for everything else.
4. Move the mouse to the taskbar: the dim fades away in 150 ms and returns 1.5 s after you leave.

Running the exe a second time opens the settings window of the copy that is already running.

### The settings window

- Changes in the window are a draft. The preview strip at the top follows at once; the real screen changes only when you press **Apply**.
- Closing the window with unapplied changes asks: **Apply**, **Don't apply**, or **Cancel**.
- **Restore defaults…** asks for confirmation, then resets every setting on all pages for all monitors and applies it at once. "Start with Windows" is not changed.
- Changes made from the tray menu apply immediately.

## What it protects

Five guards, each an independent on/off option (Settings → **Protect**, or tray menu → **Protect**):

| Guard | What it does | Default |
|---|---|---|
| Taskbar – always | Dims the taskbar all the time, with the chosen effect. | on |
| Taskbar – when idle | When you are away, the taskbar goes to the idle dim level. | on |
| Desktop – always | Dims wallpaper and icons all the time. App windows are not touched: the layer sits behind them. | off |
| Desktop – when idle | The same, only while you are away. | on |
| Whole screen – when idle | When you are away, dims the entire monitor, app windows included. | on |

"Idle" and "away" mean no mouse or keyboard input for the time set in **Count as idle after** (default 3 minutes). The idle dim takes 5 seconds to fade in. The first mouse move or key press brings everything back.

### The mouse pointer

The pointer is the one thing a dim layer cannot cover, so OLED Guard hides it while you are idle (**Hide the mouse pointer when idle**, on by default). It works without any idle guard switched on. The pointer returns the moment the mouse moves. If you click without moving the mouse first, that click only wakes the screen and is not passed on to the app under the pointer.

### Video and the whole-screen guard

The whole-screen guard does not start while an app asks Windows to keep the display on. Video players, browsers playing a video, video calls and presentations all do this, so watching a film without touching the PC is not interrupted. The guard starts once playback stops and you are still away.

The taskbar and desktop guards are not held back by video: they do not cover app windows.

### Hide desktop

**Cover it with a colour** puts a flat colour over the wallpaper and icons, behind every app window. Pick the colour with **Colour…** and set **Opacity** from 5 to 100%.

- Black at 100% lights no desktop pixel at all. This is the setting that protects an OLED panel.
- Any other colour or a lower opacity is a matter of looks. A bright colour does not protect the panel.
- Hidden icons can still be clicked and the desktop right-click menu still works: the layer is click-through.

### When OLED Guard steps aside

- **Mouse near the taskbar** (within 12 px): the taskbar dim lifts.
- **Start, Search, Task View, Quick Settings, Notification Center, calendar, tray overflow, or keyboard focus on the taskbar**: the taskbar dim lifts.
- **An app flashes its taskbar button** for attention: the dim lifts for 3 seconds (optional).
- **Mouse moving over bare desktop**: the desktop dim lifts, and returns 4 seconds after the mouse stops or leaves.
- **A fullscreen app** (a game, a fullscreen video, a browser in F11 mode): nothing is drawn on that monitor until the taskbar is visible again.
- **Screen locked, display off, sleep, or a Remote Desktop session**: everything is paused.
- **Auto-hide taskbar**: nothing is drawn on the taskbar. The desktop and whole-screen guards still work.

## Effects

Settings → **Look and timing**. The preview strip at the top of the window shows the result live, before you apply it.

| Effect | What you see | Own settings (defaults) |
|---|---|---|
| Soft Tide | A soft dark band travels along the taskbar. | Band darkness 100%, band width 45%, one pass every 16 s, direction |
| Breathing | The whole dim slowly gets deeper and lighter. | Deepest dim 75%, one breath every 20 s |
| Drift | Soft dark clouds drift slowly. | Darkest cloud 50%, one loop every 40 s |
| Static dim | A constant dim, no motion. | – |

**Base dim** (default 40%) is the constant dim under every effect.

If *Animation effects* is turned off in Windows accessibility settings, the static dim is used.

The line **Estimated light reduction on taskbar: ~NN%** converts the average dimming over one cycle into light output, assuming a display gamma of 2.2. Hover and idle time are not counted. With the defaults it reads ~77%.

## Several monitors

Every monitor gets its own layers: one per taskbar, one for its desktop, one for the whole-screen guard.

- Settings → Protect → **Monitors**: untick a display to leave it alone.
- **Separate settings for each monitor**: each monitor gets its own guards, effect, dim levels and hide-desktop settings. A row of buttons (Display 1, Display 2, …) then chooses which monitor you are editing. A monitor starts with a copy of the shared settings.
- Timing (fades, idle time) and the General options are shared by all monitors.
- Changes made from the tray menu apply to all monitors.

## Updates

Settings → **Updates**.

- **Check for updates** asks GitHub for the latest release and tells you whether it is newer.
- **Update now** downloads the new `OLEDGuard.exe`, replaces the running one and restarts OLED Guard. It works for the installed and the portable copy.
- **Install updates automatically** is off unless you turn it on. When on, OLED Guard checks once a day and installs a newer release by itself. While the settings window is open it only reports the new version and leaves the button to you.

Without the automatic option OLED Guard never contacts the network on its own. A check sends one request to `api.github.com`; nothing about you or your PC is included.

Before the running program is replaced, the download must match the size and SHA-256 checksum that GitHub publishes for the file, and it must be an OLED Guard exe of exactly the announced version. Otherwise it is deleted and the current version keeps running.

## Tray menu

- **Protection on** – same as a left-click on the icon.
- **Protect** – the five guards and Hide desktop.
- **Effect** – Soft Tide, Breathing, Drift, Static dim.
- **Pause for 15 minutes / 1 hour**, then **Resume**.
- **Settings…**
- **Start with Windows** – adds or removes an entry under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`. If you move the folder, tick it again.
- **Exit**

## Settings file

`OLEDGuard.ini` is written when you press Apply in the settings window or change something from the tray menu. It is read once at start. To edit it by hand: exit OLED Guard, edit, start it again. Delete the file to return to the defaults.

```ini
[General]
Enabled=1
LiftOnFlash=1                ; lift for 3 s when an app flashes its taskbar button
ExcludeFromCapture=1         ; keep the dim out of screenshots and recordings
SeparateMonitorSettings=0
HidePointerWhenIdle=1        ; hide the mouse pointer while idle

[Guard]                      ; shared by all monitors
TaskbarAlways=1
TaskbarWhenIdle=1
DesktopAlways=0
DesktopWhenIdle=1
ScreenWhenIdle=1
Effect=SoftTide              ; SoftTide | Breathing | Drift | Static
BaseDim=40                   ; 0..90 %
IdleDimLevel=85              ; 0..100 %, how dark the idle guards go
BandWidth=45                 ; 10..100 % of the taskbar length (Soft Tide)
Direction=RightToLeft        ; RightToLeft | LeftToRight | PingPong
SoftTideDarkness=100         ; 0..100 %
SoftTideCycleSeconds=16      ; 4..120
BreathingDarkness=75
BreathingCycleSeconds=20
DriftDarkness=50
DriftCycleSeconds=40
HideDesktop=0
HideDesktopOpacity=100       ; 5..100 %
HideDesktopColor=000000      ; RRGGBB

[Guard.DISPLAY2]             ; one monitor's own settings, same keys as [Guard];
                             ; used when SeparateMonitorSettings=1

[Hover]
FadeOutMs=150                ; 0..1000
FadeInMs=600                 ; 0..3000
RedimDelayMs=1500            ; 0..10000

[Idle]
AfterSeconds=180             ; 0..1800, 0 = never idle

[Update]
AutoUpdate=0                 ; 1 = check once a day and install newer releases
LastCheck=0                  ; time of the last automatic check (written by the app)

[Monitors]
DISPLAY2=0                   ; this monitor is left alone
```

In a right-to-left Windows language the default direction is `LeftToRight`, because the taskbar is mirrored.

## Command line

| Flag | Effect |
|---|---|
| `--exit` | Asks the running copy to quit and waits until it has. |
| `--log` | Writes `OLEDGuard.log` next to the exe (state changes only). |
| `--capturable` | Lets screenshots see the dim. For debugging. |
| `--updated` | Used by OLED Guard itself when it restarts after an update. |

## Build

You need Visual Studio 2022, or the Build Tools for Visual Studio 2022, with the **Desktop development with C++** workload.

**Option 1 – the script**

```bat
build.bat
```

It finds Visual Studio, stops a running OLED Guard so the exe can be replaced, and writes `bin\OLEDGuard.exe`.

**Option 2 – CMake** (3.20 or later)

```bat
cmake -S . -B build\cmake -G "Visual Studio 17 2022" -A x64
cmake --build build\cmake --config Release
```

Exit OLED Guard first; the output is also `bin\OLEDGuard.exe`.

Both build C++20, x64, static runtime (`/MT`), `/O2 /GL /LTCG`. The exe has no dependencies beyond Windows itself.

**The installer** needs [Inno Setup 6](https://jrsoftware.org/isdl.php):

```bat
build_installer.bat
```

It packs `bin\OLEDGuard.exe` into `dist\OLEDGuardSetup.exe` using [installer/OLEDGuard.iss](installer/OLEDGuard.iss).

### Publishing a release

The updater compares the release tag with the version built into the exe, so the two must agree.

1. Set the new version in [res/version.h](res/version.h) (three numbers and two texts).
2. Run `build.bat`, then `build_installer.bat`.
3. Commit, then publish with the tag `v` + version and both files, keeping their names:

```bat
gh release create v1.2.0 bin\OLEDGuard.exe dist\OLEDGuardSetup.exe --title "OLED Guard 1.2.0" --notes "What changed"
```

Running copies find the release through `OLEDGuard.exe`; the name of that file must not change.

## How it stays cheap

- The layers are DirectComposition visuals. Their bitmaps are painted once, on the CPU, into small surfaces: a plain dim is one 16×16 surface stretched over the area, and a moving effect uses at most 400 000 texels, also for a 4K monitor.
- Motion is a DirectComposition animation that runs inside the Windows compositor (DWM). OLED Guard draws no frames and has no animation timer.
- Window changes arrive as events (WinEvent hooks, shell hook, display and power notifications).
- The only timer checks the mouse position and the idle time: every 30 ms while something is fading or the mouse moves, every 100 ms otherwise, and it stops while the session is locked or the display is off.
- When a maximised window covers the whole desktop, the desktop layer's animation is frozen.

## Measured cost

Measured with version 1.0 on Windows 11 Pro, a 32-thread CPU, one 3840×2160 monitor at 240 Hz, while the PC was in normal use. Version 1.1 adds no continuous work (the update timer fires every 6 hours and does nothing unless automatic updates are on); it was not measured again.

**OLED Guard's own process** (60 s per row, 40 s for Breathing and Drift):

| State | CPU, % of one core | GPU | Working set | Private memory |
|---|---|---|---|---|
| Soft Tide (defaults) | 0.15 | 0.0 % | 1.6 MB | 7.1 MB |
| Breathing | 0.15 | 0.0 % | 1.7 MB | 6.4 MB |
| Drift | 0.04 | 0.0 % | 1.0 MB | 8.8 MB |
| Static dim | 0.10 | 0.0 % | 1.0 MB | 6.5 MB |
| Soft Tide + Desktop always + Hide desktop | 0.03 | 0.0 % | 1.5 MB | 8.7 MB |
| Idle, whole-screen guard up (16 s) | 0.31 | 0.0 % | 1.6 MB | 6.7 MB |

Windows reports CPU time in steps of 15.6 ms, so each of these figures is one to six steps; read them as "under 0.5 % of one core". The working set is about 21 MB right after start and settles at 1–2 MB.

**The Windows compositor (`dwm.exe`)** does the drawing, so its cost counts too. 30 s per sample, alternating:

| State | dwm CPU, % of one core | dwm GPU |
|---|---|---|
| OLED Guard not running | 2.2 – 4.0 | 0.6 – 2.3 % |
| Static dim | 5.4 | 0.6 % |
| Breathing | 14.2 | 2.6 % |
| Drift | 14.2 | 3.9 % |
| Soft Tide | 14.1 – 18.2 | 4.2 – 4.8 % |

A moving effect makes Windows redraw the taskbar strip on every display frame, 240 times a second on this monitor. That costs about 10 % of one core (0.3 % of this CPU) and 2–3 % of the GPU, all inside `dwm.exe`. On a 60 Hz display the cost should be about a quarter of that; this was not measured. **Static dim** adds no measurable compositor cost.

These compositor numbers are rough: the PC was in use and other windows were changing at the same time. One "not running" sample read 16 % and was left out for that reason, and the compositor cost while the whole-screen guard is up could not be measured cleanly for the same reason.

## Known limits

- **Explorer and full-monitor layers.** Windows treats any window that covers a whole monitor as a fullscreen app and lowers the taskbar. OLED Guard avoids this with the window property `NonRudeHWND`, which Explorer honours but Microsoft does not document. If a Windows build ignores it, OLED Guard notices the resulting flicker and leaves one pixel row of the monitor uncovered instead, and if that fails too it switches that layer off until the settings change.
- **Waking with a key.** The key press that wakes the screen also reaches the app that has the keyboard focus. Wake it with the mouse instead. (A click is swallowed while the pointer is hidden; with *Hide the mouse pointer when idle* switched off, a click reaches the app too.)
- **Not code-signed.** SmartScreen and some antivirus programs warn about unsigned downloads, and an update is trusted because it comes from this GitHub repository over HTTPS and matches GitHub's checksum, not because of a signature.
- **Updates need a writable folder.** A portable copy in a folder you cannot write to (for example under `Program Files`) cannot replace itself; it says so and you install the new version by hand.
- **Monitor names.** Per-monitor settings are stored by Windows display name (`DISPLAY1`, `DISPLAY2`, …). Windows can renumber displays when cables or GPUs change; the settings then follow the number, not the physical monitor.
- **Screenshots.** With *Hide the dim from screenshots and recordings* on (the default), captures show the screen undimmed. Screen sharing does too.
- **The light-reduction readout** is an estimate for a gamma 2.2 display, for the taskbar only.

## Test status

Tested on one PC: Windows 11 Pro (build 26200), one 3840×2160 monitor at 150% scaling, taskbar at the bottom.

Checked there, by measuring screen pixels or reading window state: all four effects and three directions, hover lift, Start-menu lift, flash lift, fullscreen hide and return, lock and unlock (simulated session messages), tray toggle and menu, settings window (all pages, colour picker, separate-monitor switch and its ini section), Start with Windows, all five guards including the idle guards (idle simulated in a test build, and once for real), the video hold-back (simulated display request), hide desktop with colour and opacity, layer order above and below other windows, and the fallback for the Explorer limit above.

Added in 1.1 and checked the same way: Apply (nothing changes before it, everything after), the three answers of the close question, Restore defaults with cancel and confirm, the pointer hiding and returning (idle simulated), the updater against a local test server (same version, bad checksum, wrong version, and a successful update with restart), and a silent install and uninstall of the installer.

Not checked: more than one monitor (including the per-monitor selector), an auto-hide taskbar, a vertical or top taskbar, light mode, Windows 10, a real Explorer crash and restart, real sleep and Remote Desktop sessions, graphics device loss, runs of several days, the installer's wizard pages (only the silent mode was run), and an update through a proxy.
