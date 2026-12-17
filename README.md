# Dewdrop 1.0 — User Manual

Dewdrop is a lightweight Windows 10/11 tray application that reminds you to drink water,
helps you take guided breathing breaks, shows a compact system monitor on the taskbar,
reports per-process network usage, and keeps selected windows always on top.

It lives in the notification area, draws its own cards with Direct2D/DirectWrite instead of
message boxes, and starts with Windows through a scheduled task.

---

## 1. Requirements

- Windows 10 or Windows 11 (x64)
- Administrator privileges (the executable requests elevation for the per-process TCP
  statistics and the Always on Top watchdog)
- No installer is required; Dewdrop is a single native executable (`Dewdrop.exe`)

---

## 2. Installation and first start

1. Copy `Dewdrop.exe` to a permanent folder, for example
   `C:\Program Files\Dewdrop\Dewdrop.exe`.
2. Run `Dewdrop.exe`. The main window is hidden; look for the cup icon in the system tray.
3. Right-click the tray icon and select **Enable autostart** if you want Dewdrop to launch
   at every logon. Dewdrop creates a scheduled task named `Dewdrop` running with the
   highest privileges. The task is configured not to stop on battery power and has no
   execution time limit.
4. To remove Dewdrop, turn **Enable autostart** off, right-click the tray icon and choose
   **Exit**, then delete the executable.

Settings and counters are stored in `HKCU\Software\Dewdrop`. Diagnostic logs are written to
`%LOCALAPPDATA%\Dewdrop\runs.log`.

---

## 3. Tray icon and countdown

- The tray icon is a cup that shows the remaining time to the next water reminder as a
  number in the bottom-right corner.
- Whole minutes are shown normally; in the last minute the remaining seconds are shown.
- When the countdown reaches zero (default interval: 30 minutes) the reminder card appears
  above the notification area and the icon glows.
- Left-click shows today's glass count card for one second.
- Double-click opens the breathing exercise picker.
- Right-click opens the tray menu.

Up to four automatic pauses can apply, and the menu checkmark reflects the current state:
**Do not disturb** pauses the countdown without losing the remaining time. If a full-screen
game or a busy/presenting session is detected, the menu shows `Do not disturb (game)` and
the reminder steps aside automatically until that state ends. Locking the screen does not
stop the countdown; the reminder is shown when you unlock.

---

## 4. Water reminder card

When the countdown ends, a drop falls into a glass above the tray icon:

- The glass fills in **8 drops**.
- One graduation mark is drawn on the glass for each drop level; longer marks appear every
  second and fourth level.
- When the 8th drop lands and the ripples settle, the card closes automatically, today's
  glass count increases by one, and the next 30-minute countdown starts.
- Press **Space** at any time while the card is showing to acknowledge the reminder
  immediately. The card closes, the glass count increases by one, and the countdown
  restarts. The Space key press is not passed to the active application.

### Daily glass counter

The counter runs on a day boundary of **08:00 to 08:00**, not midnight. The count and date
are stored in the registry (`CountToday`, `CountDay`). Selecting **Now, drinked water** from
the tray menu also adds one glass and restarts the 30-minute countdown.

---

## 5. Tray menu

The tray menu is a compact, rounded menu drawn in the Windows 11 style, following the
system light or dark theme.

Default layout:

| Item | Default shortcut | Description |
|---|---|---|
| **Now, drinked water** | `Alt+Shift+X` | Add one glass and restart the 30-minute countdown |
| **Do not disturb** | `Alt+Shift+C` | Toggle the water reminder pause |
| **Shortcuts** ▸ | — | Configure shortcuts for the three actions below |
| **System monitor position** ▸ | — | Choose left or right side of the taskbar |
| **Enable autostart** | — | Toggle the logon scheduled task |
| **Exit** | — | Close Dewdrop |

The **Shortcuts** submenu contains:

- **Always on Top**
- **Drinked water**
- **Don't disturb**

Each opens the shortcut capture card for that action. The configured shortcut is shown
next to the matching top-level menu item (`Now, drinked water`, `Do not disturb`) and the
menu is rebuilt with the new shortcut after every successful save.

---

## 6. Shortcuts and the capture card

Default shortcuts:

| Action | Default shortcut |
|---|---|
| Always on Top | `Alt+Shift+Z` |
| Drinked water | `Alt+Shift+X` |
| Don't disturb | `Alt+Shift+C` |

To change a shortcut:

1. Right-click the tray icon → **Shortcuts** → choose an action.
2. The shortcut capture card opens showing the current shortcut as key chips (for example
   `Alt`, `Shift`, `Z`).
3. Press the new combination. It must contain at least one modifier (Windows, Ctrl, Alt or
   Shift) and one ordinary key.
4. Click **Save**. The shortcut is registered, stored in `HKCU\Software\Dewdrop`, and the
   tray menu labels update on the next open.
5. **Cancel** or Esc closes the card without changes. **Clear** empties the input.
   **Reset** restores that action's default shortcut.

The card refuses to save and shows an amber warning when:

- no modifier or no ordinary key is present;
- the combination is a reserved Windows system shortcut;
- the combination is already assigned to another Dewdrop action
  (for example `Alt+Shift+X is already used by "Drinked water".`);
- another program already owns the shortcut. In that case Dewdrop keeps the previous
  shortcut and reports the conflict.

---

## 7. Breathing exercises

Double-click the tray icon to open the breathing exercise picker. Choose one of six
exercises and press **Start** (or double-click a row):

- Box breathing — inhale 4 · hold 4 · exhale 4 · hold 4
- 4-7-8 relaxing breath — inhale 4 · hold 7 · exhale 8
- Coherent breathing — inhale 5.5 · exhale 5.5
- Physiological sigh — inhale 2 · sip in 1 · long exhale 6
- Calming breath — inhale 4 · exhale 6
- Power breath — inhale 2 · exhale 1

The breathing window shows an animated face, a guide ring, a countdown and wisps of breath.
A `3 · 2 · 1` preparatory countdown appears first. The cycle repeats until **Space** is
pressed. The picker supports the mouse wheel, Up/Down, Enter and Esc.

---

## 8. System monitor

A compact chip sits on the taskbar (left or right side, chosen from the tray menu) and is
refreshed **once per second**:

- CPU usage with a trend arrow when the smoothed value changes by 3 percentage points or
  more (orange up, light blue down)
- Memory usage with the same trend arrows
- Upload and download speed in bits per second (Kbps/Mbps/Gbps)

Values are smoothed with an exponential moving average. Text turns green above 30 % CPU /
50 % RAM and red above 50 % CPU / 70 % RAM; network speed uses 10 Mbps and 20 Mbps
thresholds. Click the monitor to open the Network activity panel.

---

## 9. Network activity panel

The panel lists processes with active TCP connections, sorted by current throughput:

- Process name, PID, optional service name/description, connection count, download/upload
  rates and cumulative bytes since the panel was opened
- Header totals: process count, connection count, current download/upload totals
- **Pause (▶/⏸)** button freezes the live table so it can be read; press it again to resume
  and reset the accumulated totals
- **Double-click a row** (or select and press Delete) to end a process or stop a service
- The confirm dialog and result/error dialog are drawn as Direct2D cards inside the panel
- Esc closes the panel or dismisses a dialog; Up/Down selects rows; mouse wheel scrolls
- Dewdrop never lists or terminates its own process

Per-process byte counters use the Windows TCP extended statistics and require
administrator rights.

---

## 10. Always on Top

Press `Alt+Shift+Z` (or use the tray **Shortcuts → Always on Top** card to change it) to
pin the window under the mouse pointer, or the foreground window when the pointer is over
the desktop or taskbar.

- Up to **4 windows** can be pinned at once.
- Each pin is outlined with a 3 px frame; pin colors in order are green, blue, red, white.
- Pinning a fifth window evicts the oldest pin.
- The frame follows the target window, sits flush against it, and rounds all four corners
  (registry `AotCorners`: 0 auto, 1 top only, 2 all four (default), 3 square).
- Pressing the shortcut again on a pinned window removes its pin.
- A watchdog helper (`Dewdrop.exe --aot-guard <pid>`) clears the topmost flag if Dewdrop
  is killed unexpectedly, so pinned windows are not left stuck on top.
- Full-screen borderless windows and shell windows are ignored, and games/full-screen
  sessions block new pins with a tray notice.

---

## 11. Command-line options

| Argument | Purpose |
|---|---|
| `Dewdrop.exe` | Normal start (second instance exits quietly) |
| `Dewdrop.exe --aot-guard <pid>` | Internal watchdog helper started automatically by Always on Top |

---

## 12. Registry settings (`HKCU\Software\Dewdrop`)

| Value | Meaning |
|---|---|
| `ReminderOff` | 1 when Do not disturb is on |
| `CountToday`, `CountDay` | Today's glasses and the day id (08:00 boundary) |
| `MonitorSide` | 0 = left side of taskbar, 1 = right side |
| `AotMods`, `AotKey`, `DrankMods`, `DrankKey`, `DndMods`, `DndKey` | Shortcut configuration (modifiers + virtual key) |
| `AotCorners` | Always on Top corner style: 0 auto, 1 top only, 2 all four, 3 square |
| `AotPins` | Pinned window handles for the watchdog (managed automatically) |
| `RunCount`, `AbnormalCount`, `Running` | Run/crash diagnostics |
| `TaskPowerFixed` | Marks that the scheduled task battery settings were patched |

---

`src/80_main.cpp` is included by `Dewdrop.cpp`, so it must not be compiled separately.
Before linking, rename the toolchain's `lib\default-manifest.o` (gcc links its own GUI
manifest which clashes with `Dewdrop.rc`'s manifest).
