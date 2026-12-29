# CYD-Existence

A small presence living on a Cheap Yellow Display. It wakes up, thinks one
short thought at a time through Groq, remembers the last few things it said,
and types each thought onto the screen. There is no user and it never answers
one — it just quietly exists, notices things, wonders, jokes, and occasionally
gets uneasy.

Built for the classic **ESP32-2432S028R CYD** (ESP32-WROOM, 4MB flash, no
PSRAM) with the ILI9341 320×240 panel — the same board/pinout as the working
`Cosmic-AP-CYD-WiFi-Scanner-Picture-Frame-SD-Transfer-main` project.

## Build & flash

```bash
cd /media/coreymillia/Projects/GroqCYD/CYD-Existence
pio run -t upload
pio device monitor
```

PlatformIO is pinned to `espressif32@6.5.0` (Arduino core 2.0.14), matching
the working display/touch code. Libraries: `GFX Library for Arduino@1.4.7`,
`XPT2046_Touchscreen`, `ArduinoJson`.

## First boot: setup portal

With no settings saved, the device starts a WiFi AP called
**`CYD-Existence-Setup`** (no password) and shows instructions on screen.

1. Join `CYD-Existence-Setup` from a phone.
2. Open `http://192.168.4.1` (captive portal should pop up; otherwise type it).
3. Fill in:
   - **WiFi network (2.4 GHz)** and password
   - **Groq API key**
   - **Wake time** / **Sleep time** (default `08:00` / `23:00`)
   - **Thoughts per day** (default `75`, hard max `75`)
   - **Timezone** POSIX TZ string (default US Eastern with DST)
   - **Demo mode** — offline, fast mock thoughts, no Groq calls
   - **Invert display colours** — if the panel looks negative
4. Save & restart. The device joins your WiFi, syncs time via NTP, and starts
   thinking.

**Reopening setup later:** hold a finger on the screen for ~3 seconds at any
time (also works while the screen is asleep). You can also type `portal` in
the serial monitor.

**If WiFi fails to connect on boot**, the device automatically opens the setup
portal again.

> The default sleep window is 23:00–08:00. If you power it on at night it will
> stay dark until wake time. Set wake and sleep to the same time for
> always-awake, or adjust to taste.

Settings and memory live in NVS (internal flash), so they survive power loss
and reflashing (unless the NVS partition is erased). The Groq key is stored
unencrypted in NVS — normal for a hobby ESP32 project.

## Rate limit

Groq's free tier is **100 requests/day shared per key** across free models.
The device caps itself at **75/day** (25 spare), persists the count, and
reserves the request *before* sending so a reboot or crash can't exceed it.
On a normal awake window (15h) 75 thoughts is roughly one every 12 minutes;
the scheduler spreads `remaining requests / remaining awake time` so it
adapts if you boot mid-day. A small ±8% jitter keeps it from feeling
mechanical.

Request size: roughly 1,000–1,300 prompt tokens + `max_completion_tokens: 320`
with `openai/gpt-oss-20b` (`reasoning_effort: low`, `reasoning_format:
hidden`). That's well under 8K TPM per request and ~110–130K tokens/day,
inside the 200K TPD free limit. The schedule spaces requests far beyond
10 RPM.

Failures: network/other failures back off 5 min; HTTP 429 backs off 30 min;
401/403 backs off 1 hour. Attempts still count toward the local 75 cap.

## How a thought is made

Each request carries a compact persistent memory (NVS):

- birth timestamp, boot count, last-thought timestamp, total thoughts
- last 5 thoughts (newest first)
- current mood and up to 3 open "wonders"
- today's date + request count
- pending screen touches since the last thought

The prompt gives the character three fixed facts (it exists on a small device,
has no direct access to the outside world, can communicate only by displaying
words), a personality (curious, dryly funny, occasionally uneasy, quietly
observant, not a complainer), and strict output rules: never address a user,
never mention being an AI/assistant/prompts, plain ASCII text, 20–45 words,
and a rotating angle — **existential / curiosity / humor / suspicion /
observation** — that never repeats immediately.

It also receives real, grounded context: local time/date, minutes since boot,
days of existence, boot number, time since last thought, a note when a long
gap or reboot occurred ("a gap in your memory"), touches on the glass, WiFi
signal strength, and current free heap as "space available in your mind".

The model answers in three lines:

```
MOOD: curious
THOUGHT: ...
WONDER: ...
```

`THOUGHT` is cleaned, stripped to ASCII, and hard-capped at 250 characters.
`MOOD` drives the text colour and the RGB LED. `WONDER` is added to the
persistent wonder list. If the model ignores the format, the reply is parsed
best-effort and still shown.

## Display / animation

- Thinking pause with a blinking cursor, then one character at a time (about
  36–70 ms per letter, slower on punctuation and spaces) so it feels like
  typing/thinking.
- Word-wrapped 24 chars × 11 lines at built-in font size 2 on black.
- Text colour and RGB LED follow mood (curious cyan, amused amber, uneasy
  orange-red, wistful violet, calm green).
- Backlight dims to ~27% 20 seconds after a thought finishes, full brightness
  while typing, off during sleep.
- Touch is a **sense**, not a control: short taps are counted silently and
  surfaced in a later prompt as "something touched the glass of your screen N
  times." A 3-second hold opens the setup portal.

## Serial commands (115200 baud)

| Command | Effect |
|---|---|
| `help` | list commands |
| `status` | WiFi, time, quota, memory, heap, next-thought countdown |
| `prompt` | print the exact prompt that would be sent next (no request) |
| `think` | force a thought now (bypasses schedule/sleep; still respects quota) |
| `invert` | toggle display colour inversion and save |
| `demo` | toggle offline mock mode and save |
| `portal` | open the setup portal immediately |
| `resetmem` | clear the persistent character memory |
| `reboot` | restart |

## Design notes (from examining the other projects)

- **Cosmic-CYD** supplied the proven board/display pinout and `Arduino_GFX`
  init. SquachWatch confirmed the CYD pinout and the ST7789-vs-ILI9341 batch
  trap; this build targets the ILI9341 that Cosmic already runs on. If another
  board shows a white screen, that is the driver variant, not a logic bug.
- **SquachWatch's on-device keyboard** exists because it has no phone-facing
  portal. A boot AP + web form avoids resistive-keyboard pain entirely for
  entering long WiFi passwords and the Groq key. SquachWatch's 8-bit resistive
  touch handling (works on press, not on the noisy release) informed our
  two-sample debounce.
- **SquachWatch's "movie-like" animations** are not video: they are procedural
  drawings redrawn frame-by-frame on a timer (its SD Theater adds a custom
  replayed frame format). Our typing reveal is the same idea on a much smaller
  scale — incremental drawing instead of full-screen clears, which keeps it
  smooth on the classic CYD's SPI panel. There is room to add a pixel character
  or ambient motion later in `display.cpp`.
- **Inversion** in SquachWatch is a display-mode setting; ours is available in
  the setup portal and via the serial `invert` command.

## Files

- `src/main.cpp` — boot sequence, scheduler, wake/sleep, serial commands
- `src/settings.cpp` — NVS settings + time/schedule helpers
- `src/memory.cpp` — persistent character memory (NVS JSON)
- `src/brain.cpp` — prompt builder, Groq HTTPS call, parser, mock thoughts
- `src/display.cpp` — Arduino_GFX setup, typing animation, mood colours/LED
- `src/touch_sense.cpp` — XPT2046 polling, tap counting, long-hold detect
- `src/portal.cpp` — setup AP, captive DNS, web form, save & restart
