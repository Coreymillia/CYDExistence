# CYD-Existence

A small presence living on a Cheap Yellow Display. It wakes up, thinks one
short thought at a time through Groq, remembers the last few things it said,
and types each thought onto the screen. There is no user and it never answers
one — it just quietly exists, notices things, wonders, jokes, and occasionally
gets uneasy.

Built for the classic **ESP32-2432S028R CYD** (ESP32-WROOM, 4MB flash, no
PSRAM) with the ILI9341 320×240 panel — the same board/pinout as the working
`Cosmic-AP-CYD-WiFi-Scanner-Picture-Frame-SD-Transfer-main` project.

## Gallery

**Mode 6 — Window at Night (Mote scene)**

![CYD-Existence Mode 6 Mote window scene](images/IMG_20261230_182824937_HDR.jpg)

![CYD-Existence Mode 6 Mote scene, second thought](images/IMG_20261230_182831300_HDR.jpg)

The Mode 6 room/window scene shows Mote, the tiled window sky, speech bubble,
and the next-thought footer. The header shows the selected Groq model's
per-model counter (`20B 71/100` in this photo).

**PixelJoy BLE LED matrix example**

![PixelJoy BLE LED matrix panel example from DaliCam](images/IMG_20261230_161918043.jpg)

This is the PixelJoy BLE LED matrix panel used for the Stage-3 mirror, shown
here with the other project's CardputerZero/DaliCam setup and a different
font. CYD-Existence uses its built-in 5x7 font for the same panel.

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
**`CYD-Existence-Setup`** (no password) and shows instructions on screen,
plus two big neutral-grey touch buttons: **INVERT ON/OFF** and **SKIP AP**.

- **INVERT** flips the panel polarity immediately and saves it — handy if the
  first flash looks like a negative image.
- **SKIP AP** bypasses setup: it turns on demo mode and drops straight into the
  app with mock thoughts. You can configure everything later from the header
  gear → **OPEN AP SETTINGS**.

Or join the AP from a phone and open `http://192.168.4.1`:

1. Join `CYD-Existence-Setup` (captive portal should pop up; otherwise open the IP).
2. Fill in:
   - **WiFi network (2.4 GHz)** — scans nearby networks into a dropdown with
     signal strength/channel/lock; pick one, or type a hidden SSID manually.
     **rescan** link reloads the scan. Password field below.
   - **AI provider** — choose **Groq** (default free 3-model failover) or
     **DeepSeek Flash** (optional paid alternative).
   - **Groq API key**
   - **DeepSeek API key (optional paid provider)** — stored only in device
     flash and used when DeepSeek is selected.
   - **DeepSeek peak saver checkbox** — optional fallback to the saved Groq
     model during DeepSeek peak pricing hours.
   - **MIX settings** — CHATBOT / WIKI / JOKES / QUOTES checkboxes (JOKES off
     by default); NWS remains controlled by NWS SET on Page 7.
   - **Wake time** / **Sleep time** (ON/OFF window; default `08:00` / `23:00`)
   - **Thoughts per day** (default `300`, configurable 1–300)
   - **Latitude / Longitude** — US coordinates enable free **NWS active
     weather alerts** in the character's context; leave blank to disable
   - **Timezone** — dropdown of common zones (plus custom if an old value
     isn't in the list)
   - **Background colour** / **Text colour** dropdowns
   - **Demo mode** — offline, fast mock thoughts, no Groq calls
   - **Invert display colours**
   - **Swap red / blue colour order (RGB/BGR)** — fixes red/green/blue mix-ups
     on different panel batches
3. Save & restart. The device joins your WiFi, syncs time via NTP, and starts
   thinking. The page also has **Skip AP / use demo mode** and **Close AP and
   restart**.

**Reopening setup later:** tap the header gear → **OPEN AP SETTINGS**, or
hold a finger on the screen for ~3 seconds at any time (also works while the
screen is asleep), or type `portal` in the serial monitor.

**If WiFi fails to connect on boot**, the device automatically opens the setup
portal again.

> The default sleep window is 23:00–08:00. Outside wake hours the device runs
> a dimmed **sleep screensaver** with no Groq requests and no quota use. The
> style is selectable in Settings → Page 6: **CANNED** (typed local thoughts,
> the original behavior), **VISUAL** (calm visual savers), or **MIX** (calm
> savers alternating with canned thoughts, default). Set wake and sleep to the
> same time for always-awake.

Settings and memory live in NVS (internal flash), so they survive power loss
and reflashing (unless the NVS partition is erased). The Groq and DeepSeek keys are stored
unencrypted in NVS — normal for a hobby ESP32 project.

## Header, modes, and on-device settings

The top bar is always present during normal operation:

- **◀ back** / **▶ forward** arrows cycle the display mode (persisted in NVS).
  Back also closes the settings screen.
- **History icon** (three lines) opens the saved message log (last 12
  thoughts, stored in internal flash — no SD card needed). Inside the log:
  ◀ older, ▶ newer, X closes; each entry shows its local time, mood and full
  thought.
- **Question `?`** appears when today's A/B question is still unanswered;
  tap to open it.
- **Chat bubble** opens the chat screen with the on-screen QWERTY keyboard
  (hidden while sleeping).
- **Refresh icon** (circular arrow in the gap after the mode label) replays
  the latest generated thought from the top and resets playback to start over
  from newest history entry (history index 0).
- Centre shows a compact **M1**…**M8** mode tag, or **S1/11**…**S11/11** in
  settings.
- **Request counter** right of centre follows the **currently eligible Groq
  model** in preferred → failover order, labelled with its short tag and count
  (`20B 19/100`, `120B 7/100`, `QWEN 3/100`; DeepSeek shows `DS 4/300`). When
  the preferred model reaches SWITCH AT or fails over, the header automatically
  updates to the next model actually being used. Turns amber at 80% of that
  model's limit and red at the cap; demo mode shows `DEMO`.
- **Red exclamation mark** appears when NWS has an active weather alert;
  tap it to jump straight to Mode 4.
- **Sleep icon** — a small crescent moon appears while in the sleep window.
- **Gear** on the right opens/closes the on-device settings screen.

### Mode 1 — Calm words
Large word-wrapped text (24×10 visible grid) with more air between lines
(20 px leading), a blinking cursor, and a short fade/slide-in transition
(guarded so text can never stay hidden). Typing is character-by-character
with punctuation pauses; turning **TYPEWRITER OFF** reveals the whole thought
with a smooth fade instead.

- Thoughts that fit within 10 lines sit static until the next message.
- Thoughts taller than the screen auto-scroll smoothly while typing, hold,
then clear and **replay the same typing from the top** until a new message
arrives (TYPEWRITER OFF: clean one-way scroll with a reset to top).
- When **SUBTLE EFFECTS** is on, idle effects are readability-safe: soft
brightness pulse, slow scanline sweep, and a highlight sweep that briefly
inverts a short selection of text (no opaque blocks over text), then restores
cleanly. Never overlaps typing.

### Mode 2 — Animated robot + replaying thought
A large robot face fills the upper part of the screen (208×88 head in the
upper ~1/3, antenna, ears), and the lower viewport uses the **same large
readable font as Mode 1** (24 chars × 5 visible lines).

- The thought types out in the viewport; the viewport smoothly follows new
  lines while typing.
- After typing, it holds for a readable pause (3.5–9 s depending on length),
  then **clears and replays the same message with the same typewriter
  animation from the top**, repeating until a new message arrives. There is no
  fast reverse scroll.
- If **TYPEWRITER is OFF**, the message is shown in full: short thoughts sit
  static; thoughts taller than 5 lines scroll slowly one-way, pause, then jump
  cleanly back to the top.
- Rendering uses a 1-bit 320×104 canvas in RAM (4 KB) blitted row-by-row in
  RGB565, so updates only when the text moves and no 65 KB framebuffer is
  needed.
- The robot's mouth animates while it talks (including during replay typing);
  eyes blink, look around, and occasionally follow the text as it auto-scrolls.
- **Expressions** are derived from the thought's mood/text: neutral, curious,
  confused, sad, crying (streaming tears), amused, excited, contemplative.
- **Rare local events** (no API calls, visual only): looking around, daydreaming,
  memory lapse, brief screen glitch in the text viewport, a moment of silence
  (eyes closed, antenna dim), and looking directly at the viewer. Normal
  blinking runs continuously. Events are skipped if they would interrupt
  talking, and never touch scheduling or the request quota.

### Mode 3 — Clock + scrolling thought
Uses the same space and scrolling text viewport as Mode 2: the upper area
shows the current **local time** (12-hour with AM/PM by default, or 24-hour
via Settings; seconds can be toggled), today's short date (`Tue Dec 28, 2025`),
and a small **UTC** clock (can be hidden). It ticks once per second. The
timezone is selectable from Settings → Page 5: **US Eastern, Central,
Mountain, Arizona, Pacific, Alaska, Hawaii, or UTC** (the web portal has the
same US/UTC choices plus more). If time hasn't synced it shows `waiting for
time` / `NTP not synced`. The lower viewport types and replays thoughts exactly
like Mode 2, and the clock continues ticking during the sleep screensaver.
It also shows a small **next-thought countdown** (`Next thought in 12 min`, or
`Groq requests are paused`). When the **CLOCK CHIME** setting is on and the
device is awake, the top of each local hour shows a brief canned per-hour
chime with the current time, local forecast, any active alert, and the next
thought countdown for ~12 seconds (no Groq request), then returns to the
current screen.

### Mode 4 — NWS forecast + replaying thought
Another upper-panel mode using the same lower replaying-thought viewport:
the upper area shows the current **NWS forecast** in smaller lettering with a
drawn weather icon (sun, moon, partly cloudy, cloud, rain, snow, storm, fog,
or wind), the period name + temperature (e.g. `TODAY 72F`), short forecast,
wind, and the next period (`TONIGHT: PARTLY CLOUDY 55F`). If NWS has an active
alert for the configured coordinates, an alert triangle and the alert summary
are shown in orange; otherwise `No active weather alerts` is shown. Without
GPS it says `Set GPS in settings`.

Forecast + alerts refresh about every **20 minutes** (5-minute retry after a
failure) while awake and connected; NWS calls are free and do not count toward
Groq. The forecast is also added to the character's prompt context alongside
alerts and position.

### Question of the day (local A/B interaction)
Once per local day the device picks a question from a built-in bank (no Groq
cost) and shows a card with two large touch options **A** and **B** plus
**LATER**. The card auto-shows once for 30 seconds; if missed, a small amber
**`?`** icon stays in the header so it can be answered anytime that day.
Answering stores the choice and shows a 5-second `NOTED` confirmation; the
next Groq thought receives the question + chosen option as optional context so
the character can react to it in passing. Unanswered questions are quietly
replaced when the next local day creates a new question (no penalty), and
question state persists in NVS across reboots.

### Persistent conversation thread
Any chat exchange or check-in acknowledgment opens/updates a persistent
conversation thread in NVS (topic, waiting-for-reply flag, timestamp):

- The thread survives reboots and keeps the latest 8 chat messages. Its topic
  and waiting state are added to private-thought prompts as optional flavor
  (never addressing the user directly) and to the chat prompt's context.
- If the user walks away, nothing extra is requested: the next scheduled
  thought can naturally carry the thread. A later check-in trigger picks up
  the old thread with a continuation opener ("You're back…", "Back again?…")
  instead of the generic question.
- **CLEAR CONVERSATION** in Settings → Page 7 (or serial `clearchat`) clears
  the chat history and thread state; generated-thought history is separate.

### Chat with it (chat bubble icon)
The chat bubble in the header (awake only) opens a chat screen with a
4-row on-screen QWERTY keyboard (letters, SHIFT, symbols page, space, DEL,
SEND):

- A separate conversational prompt lets it actually reply to the person,
  staying in character (curious / dry / observant, plain ASCII, 1–2 short
  sentences, under 35 words) while seeing your recent private thoughts and
  mood for flavor.
- History is stored compactly in NVS (one key per entry, with automatic
  migration/recovery from the older multi-key format; corrupt slots are
  skipped rather than hiding all older entries).
- The last 4 exchanges (8 messages) persist in NVS; reopening chat shows the
  last reply. The most recent exchange is also added to private-thought
  prompts so it remembers conversations.
- Each SEND uses **one request from the same daily quota** and updates the
  header count; PAUSE GROQ, offline WiFi, or daily cap block sending with a
  status message. Input is kept if a send fails so it can be retried.
- On a successful reply, chat closes automatically and the reply is shown on
  the current animated screen (Mote's bubble in Modes 6/7, the normal thought
  view in Modes 1–5) for a short read, then that mode resumes its normal
  thought/playback. Tap the header chat bubble again to continue the
  conversation. Failed sends stay in chat so the error can be seen/retried.
- Back arrow or tapping the chat bubble closes chat; gear closes chat and
  opens Settings. Chat pauses scheduled thoughts, chimes, alerts, savers, and
  the sleep window closes chat.

### Content source rewriter (WIKI / JOKES / QUOTES / MIX)
Settings → Page 7 → SOURCE changes what scheduled thoughts are based on:

- **CHATBOT** — default private-thought prompt.
- **WIKI** — fetches a random Wikipedia summary from Wikipedia's free REST
  API (`en.wikipedia.org/api/rest_v1/page/random/summary`) and asks Groq to
  rewrite/comment on it in Mote's conversational voice.
- **JOKES** — fetches a random dad joke from `icanhazdadjoke.com` and asks
  Groq to retell/react to it in character.
- **QUOTES** — fetches a random quote + author from `zenquotes.io`, optionally
  looks up a short Wikipedia summary for the author as grounded context, then
  asks Groq to weave quote + context naturally without inventing facts.
- **NWS** — standalone weather-chatbot source: rewrites the current NWS
  forecast (period, conditions, temperature, wind, next period, any active
  alert) in Mote's voice. Uses existing free forecast data; if no forecast is
  available it falls back to a CHATBOT thought. No extra Groq cost beyond the
  normal one request per thought.
- **MIX** — uses the **NWS SET** count (Settings → Page 7) to spread that
  many NWS thoughts per day evenly across the daily request budget. Example:
  budget 100, NWS SET 2 → NWS around cycles 25 and 75. The remaining turns
  use the shuffled four-item deck **CHATBOT / WIKI / JOKES / QUOTES** (each
  about 1/4 of non-NWS turns). NWS SET 0 disables NWS in MIX. CHATBOT turns
  are normal memory/thread-driven private thoughts with no external source.

External fetches are free HTTPS calls (no Groq quota). The rewrite uses the
same daily request budget and 2,000-token cap as normal thoughts; source
facts are bounded (~560 chars wiki extract, ~280 chars author context) and
content thoughts are allowed 30–55 words stored up to 360 chars. If a source
fetch fails, the device logs `[content] … using chatbot` and falls back to a
normal private thought so it keeps running offline/outage-safe. Results still
flow through mood/history/playback/scene exactly like normal thoughts.

### Presence check-in (prototype)
A lightweight open-ended interaction layer triggered by CSI presence events
while Mode 7 is showing, by the serial command `presence` (simulated), or by a
timed fallback while Mode 7 is active if CSI is unavailable. It never uses the
Groq quota unless the user types a non-acknowledgment reply.

- A non-blocking check-in card appears in the content area with a rotating
  open-ended question ("Is anyone there?", "Hello? I thought I heard
  something.", etc., or a continuation opener if an old thread exists), an
  **ANSWER** button, an **IGNORE** button, and a 45-second auto-dismiss
  timeout. Ignoring/back/timeout never opens chat, never queries Groq, and
  shows a canned closing line in the animated screen ("I guess we'll talk
  again later." if a thread is open, else "All right. I'll be here."); it
  increments an ignore streak that lengthens the cooldown for real sensor
  triggers. `presence` simulated wake works even during the sleep window
  (temporary 90 s wake override).
- **ANSWER** opens the existing chat keyboard with the question shown as the
  chat status. Simple acknowledgments ("yes", "I'm here", "hello", "still
  here", "someone is here", etc.) get an immediate **local** warm reply with
  no WiFi/Groq/quota use and are persisted in chat history. Simple negative
  replies ("no", "nobody", "not here") get a local gentle reply too.
  Any other message goes through the normal Groq chat with the check-in
  question included as extra prompt context. As soon as a check-in reply is
  produced (local or Groq), the chat closes automatically and the reply is
  shown in the current animated mode (Mote's bubble in Modes 6/7) for a short
  read, then the screen returns to its normal thought/playback. Failed sends
  stay in chat so the error can be seen/retried.
- Local and Groq check-in exchanges both land in the persistent chat history,
  so the existing chat context injection carries the acknowledgment into later
  chat and private-thought context without ever addressing the user directly
  in a private thought.
- Real presence triggers will use a 20-minute minimum cooldown (+5 min per
  consecutive ignore up to 20 min) and are ignored while asleep. The simulated
  `presence` command bypasses cooldown for testing.

### Mode 5 — Window over savers
A centered text window framed by the moving saver. Content area is 320×212
below the header; the panel is **252×148** (global x=34, y=60) with a 2 px
mood-colored rounded border, solid theme background, and the normal size-2
large font at **20 chars × 7 visible lines**. Thoughts type and replay exactly
like Modes 2–4 (type → hold → retype from top; smooth auto-scroll for long
thoughts), and new Groq thoughts appear directly while in Mode 5.

The seven savers are border-aware: they clear and draw only outside the
window rectangle (clipped primitives), so the panel is not redrawn every saver
frame and the animation stays smooth around 20 fps. They advance randomly
every **2–20 minutes**:

- **DEEP STARS** — slow parallax starfield with occasional shooting star.
- **GALAXY** — rotating spiral galaxy with core glow.
- **SONAR** — green radar sweep with pulsing contacts.
- **SPOTLIGHT** — warm moving spotlight over dim objects.
- **GEARS** — slow interlocking mechanical gears.
- **WORMHOLE** — rotating ring tunnel.
- **TOASTERS** — classic flying toasters.

All seven were rewritten for this project as time-based effects below the
header, with no labels/debug text and no extra libraries.

### Mode 6 — Window scene
A full-width 320×212 illustrated scene below the header: a dim room with a
window, a desk, and a steaming mug. **Mote**, our little presence, sits on the
desk — a rounded pebble-robot with a dark visor face, eyes and mouth in the
current mood color, a pulsing antenna, breathing bob, periodic blinks, and a
mouth that flaps while speaking.

**Window sky syncs to local time of day and the current NWS forecast** (no
extra requests; reuses the forecast Mode 4 already fetches):
- **Time-of-day periods** (local clock): night 20:00–05:59, dawn 06:00–07:59,
  day 08:00–17:59, dusk 18:00–19:59. Each has its own sky gradient, hill
  colors, sun/moon position and star visibility. The period is rechecked every
  15 s so the window changes naturally at boundaries. Before NTP sync it falls
  back to clear night.
- **Weather scenes** from NWS `iconKind`: clear (`sun`/`moon`), partly cloudy,
  overcast, rain, snow, storm, fog and wind. Without GPS/forecast it falls back
  to clear sky.
- **Clear night:** twinkling stars, moon, hills, distant lights and an
  occasional subtle shooting star (the original look). **Clear day:** blue
  gradient, sun with gently pulsing rays, green hills. **Dawn/dusk:** warm
  horizon gradient, low sun, dimmer stars. **Partly/wind:** drifting clipped
  clouds (faster in wind). **Overcast/rain/snow:** muted period-matched sky,
  cloud banks, and falling clipped rain streaks or drifting snowflakes (snow
  also caps the hills). **Storm:** dark sky with rain and occasional brief
  lightning. **Fog:** pale layered fog bands drifting across the hills.
- All window animation is clipped inside the 148×66 glass and composed in an
  off-screen RGB565 canvas (~19.5 KB heap) at a bounded ~220 ms cadence, then
  blitted to the panel in a single pass so the sky does not tear/flicker while
  drawing. Mullions are drawn over the composed frame; the room, desk, bubble
  and header stay untouched.

The latest thought is delivered in a cream speech bubble with a tail pointing
at Mote: pop-in scale animation, then typewriter lettering (or instant text if
TYPEWRITER is off). Long thoughts are split into readable 3-line chunks at
word/sentence boundaries; each chunk types, holds, then pops the next chunk.
After the final chunk holds for its pause, the whole thought replays from the
top with fresh pop-in/typewriter animation, repeating until a new thought
arrives. With no thought yet, Mode 6 uses a local intro line. All animation is
local and makes zero extra Groq requests; switching to Mode 6 shows the latest
thought in static paged form, then begins replaying after the pause. Mote's
mouth animates by repainting only the small visor mouth patch, while body
redraws happen only for breathing/blink changes, keeping the scene smooth.
At the bottom right under the window, small yellow text shows the countdown to
the next thought (`NEXT THOUGHT IN 12 MIN`, `NEXT THOUGHT IN <1 MIN`, or
`GROQ REQUESTS ARE PAUSED`), updated live from the scheduler.

### Mode 7 — Presence session (returns to Mode 6)
Mode 7 is a temporary presence-check session on the living Window scene — Mote
on the desk, window, speech bubble, thoughts/playback — with presence
monitoring only while the session is open. There is no radar/status screen.

- On entering Mode 7 while awake and connected to WiFi, it automatically
  starts the WiFi-CSI probe (`presence_csi`) on the existing station link for
  up to **60 seconds**. While CSI is running, Mote shows small animated radio
  waves from his antenna.
- If motion/presence is detected, the CHECK-IN card appears. Answering (local
  acknowledgment or Groq chat) or ignoring/timeout finishes the session: CSI
  stops, the header switches to **M6**, and Mode 6 resumes its normal cycle of
  generated-thought playback (not the chat conversation). The reply is shown
  briefly on the scene first. Closing check-in chat without sending counts as
  ignored.
- If nobody is detected during the 60-second probe, the session also closes
  itself and returns to Mode 6, with CSI off. Serial `presence` still triggers
  an immediate check-in in any mode for testing.
- If CSI cannot run (WiFi disconnected, CSI init failure, etc.), Mode 7 falls
  back to random timed checks every **20–45 minutes** while awake; once that
  check-in finishes it also returns to Mode 6.
- CSI stays quiet (no per-second serial spam) in Mode 7; `csitest` can turn
  on verbose once-per-second diagnostics at any time.

### Mode 8 — Trivia game
A short multiple-choice trivia game using Groq for one question per turn.
Categories rotate randomly (no immediate repeats) among **SCIENCE, HISTORY,
GEOGRAPHY, MATH, WORDS**; pop music, TV/movies, celebrities, sports and
current events are explicitly excluded from the prompt.

- **All automatic activity is suspended while Mode 8 is active:** scheduled
  private thoughts, playback, NWS weather refresh, alert/chime announcements,
  daily-question popups, presence sessions and check-in prompts are all paused.
  Only user-initiated game/chat requests can occur.
- Entering Mode 8 shows a **NEW GAME / CHOOSE A CATEGORY** screen with all
  five categories (SCIENCE, HISTORY, GEOGRAPHY, MATH, WORDS) and current
  score/streak; no request happens just by cycling modes. Choosing a category
  starts a new game in that category (score/streak reset), reserves one daily
  request, and asks Groq for one question, four short options A–D, the correct
  answer, and a short explanation in strict line format. **NEXT QUESTION**
  stays in the same category until a new game is started.
- Answering is local (no extra request): tap one of four option buttons;
  correct/wrong result and explanation appear with **NEXT QUESTION** and
  **NEW GAME** buttons. NEW GAME returns to the category chooser and resets
  score. Tapping NEXT makes the next request in the current category; failures
  keep the current game/question and show the error (retry NEXT, or NEW GAME).
- Math questions explicitly require ASCII operators (`+ - * / =`); asterisks
  are preserved by the parser, so multiplication appears as `7 * 6` rather
  than `7 6`.
- Score (`correct/answered`), streak, best streak, chosen category, current
  question and answered state persist in NVS namespace `trivia`, so switching
  modes or rebooting resumes the same screen. Serial `triviareset` clears score
  and saved question.
- Uses the same 2,000-token per-request ceiling (`TRIVIA_MAX_COMPLETION_TOKENS
  360`) and daily request budget. `temperature` is lowered to 0.4 for more
  consistent facts.

### Sleep screensavers
The sleep window can use:
- **VISUAL** — calm subset (**DEEP STARS, GALAXY, SONAR, SPOTLIGHT, GEARS**)
  as border-aware savers at dimmed backlight, rotating every 2–20 minutes, with
  the same centered 252×148 text panel showing canned messages.
- **CANNED** — a dedicated sleep layout with **40 short canned messages** in a
  large rotation. The canned message types out at the top of the content area,
  holds, and repeats; messages longer than the four-line window scroll
  line-by-line so the whole message is shown, then loop. Below it are a live
  clock (time and date, respecting 24-hour/seconds settings), a visual weather
  icon with the current NWS temperature/conditions and a short description. When an NWS alert is current, an **NWS ALERT**
  banner appears in addition to the small weather display in the lower alert
  area; when no alert is active, the wind line (or `NO ACTIVE ALERTS`) is shown
  there. The same canned layout is used during the canned portion of MIX.
- **MIX** — alternating full-screen calm savers and the dedicated canned sleep
  screen.

Sleep visuals never consume Groq requests and weather/forecast fetching
continues (so the canned screen's clock, weather, and alert stay current).

NWS alerts: when a new alert arrives while awake, a one-time alert notice is
shown (max **2 per 24 hours**, stored in NVS so reboots don't reset it); the
header red `!` stays while any alert is active. Clearing alerts resets the
announcement memory.

Switching modes while a thought is on screen immediately re-renders that
thought in the new mode; the next scheduled thought follows the same rhythm.

### On-device settings (header gear)

Eleven pages, with a split **BACK | NEXT** bar at the bottom:

**Page 1 / 11**
1. **INVERT DISPLAY** — ON/OFF (panel polarity)
2. **COLOR SWAP** — ON/OFF (RGB↔BGR colour order fix)
3. **DEMO MODE** — ON/OFF (offline mock thoughts)
4. **OPEN AP SETTINGS** — starts the setup AP at any time; all web fields are
   available, and saving restarts back into normal operation

**Page 2 / 11**
1. **WAKE TIME** — `<` / `>` adjust by 30 minutes
2. **SLEEP TIME** — `<` / `>` adjust by 30 minutes
3. **BG COLOR** — cycles BLACK / MIDNIGHT / FOREST / PLUM / CHARCOAL / DEEP TEAL
4. **TEXT COLOR** — cycles MOOD (auto by mood) / WHITE / CYAN / GREEN / AMBER /
   VIOLET / ROSE / RED

**Page 3 / 11**
1. **LATITUDE** — opens a numeric keypad editor
2. **LONGITUDE** — opens a numeric keypad editor
3. **REQUESTS/DAY** — `<` / `>` adjust by 5 (1–300)
4. **REFRESH WEATHER** — forces an NWS alert + forecast refetch

**Page 4 / 11**
1. **TYPEWRITER** — ON/OFF (typing animation in both modes)
2. **SUBTLE EFFECTS** — ON/OFF (Mode 1 idle highlight/pulse/scanline + Mode 2 glitch event)
3. **SCROLL SPEED** — `<` / `>` cycles SLOW (10 px/s) / NORMAL (16 px/s) /
   FAST (26 px/s) for typewriter-off overflow scrolling in Modes 2–4
4. **HISTORY LOG** — opens the saved message viewer

**Page 5 / 11**
1. **TIMEZONE** — `<` / `>` cycles EASTERN / CENTRAL / MOUNTAIN / ARIZONA /
   PACIFIC / ALASKA / HAWAII / UTC
2. **24-HOUR CLOCK** — ON/OFF
3. **CLOCK SECONDS** — ON/OFF
4. **SHOW UTC CLOCK** — ON/OFF

**Page 6 / 11**
1. **SLEEP SCREEN** — `<` / `>` cycles **CANNED** (typed sleep thoughts),
   **VISUAL** (calm savers below the header), or **MIX** (alternating savers
   and occasional canned thoughts; default).
2. **CLOCK CHIME** — ON/OFF (local hourly canned time/weather/alert notice).
3. **PAUSE GROQ** — ON/OFF (pauses scheduled Groq requests; weather/NWS and
   local animations keep running). Entering Settings already pauses Groq
   while open.
4. **PLAYBACK** — ON/OFF (default ON). While awake and waiting for the next
   Groq thought, plays the incoming message first, then each previous message
   from the saved history newest → oldest, one after another, instead of
   looping the latest message forever. It stops on the oldest saved message
   until a new thought arrives; a new thought immediately interrupts playback
   and starts the sequence again from the new message. Works in all modes
   (Mode 6 replays each older message through the scene bubble too). Works
   with TYPEWRITER ON or OFF. When a genuinely new thought arrives, a small
   mood-colored dot pulses briefly in the empty header gap between the mode
   label and the alert/sleep icons as a subtle new-message cue. Playback only
   reads local NVS history (12 messages) and makes no Groq requests. While
   asleep, playback is suspended so sleep screensavers keep their normal
   behavior.

**Page 7 / 11**
1. **CLEAR CONVERSATION** — clears the persistent chat history and open
   conversation thread (generated thought history and playback are kept).
   Also available as serial `clearchat`.
2. **SOURCE** — `<` / `>` cycles **CHATBOT / WIKI / JOKES / QUOTES / MIX / NWS**.
   Applies to generated thoughts in every display mode; the incoming chat
   window keeps working for conversation. **NWS** uses the current cached NWS
   forecast for the configured coordinates (the same free data Mode 4 uses).
3. **NWS SET** — opens the numeric keypad to set how many NWS thoughts per
   day should appear in MIX (0–100, default 2). Uses the daily request budget
   to pace them evenly; 0 turns NWS off in MIX, while standalone NWS above
   still uses it for every thought.
4. **SD CARD** — ON/OFF (default ON). OFF disables mounting, retries and life
   logging completely; ON attempts an immediate mount. Can be toggled anytime
   as a safety switch if a card is absent or unreliable.

**Page 8 / 11**
1. **MODEL** — `<` / `>` selects the preferred Groq model, cycling
   **GPT-OSS-20B / GPT-OSS-120B / QWEN3.8-27B**. Each request starts with the
   preferred model; if it reaches the per-model switch cap or returns HTTP 429,
   the same request automatically fails over to the next model in order.
2. **SWITCH AT** — `<` / `>` adjusts the per-model request cap in steps of 5
   (10–100, default **90**). The device switches to the next model when a
   model reaches `min(server limit, SWITCH AT)`, so at the default 90/100 it
   moves on before a 429 and leaves 10 requests of headroom on each model for
   other projects. Setting 100 means switch only on an actual 429/limit.
3. **FAILOVER** — read-only reminder that 429s automatically move to the next
   model.
4. **SPARE/MODEL** — read-only display of the headroom left by SWITCH AT at the
   standard 100/model free limit (default `10`).

**Page 9 / 11**
1. **PROVIDER** — `<` / `>` switches between **GROQ** and **DEEPSEEK**.
   Groq uses the preferred model/switch-at/failover behavior on Page 8. DeepSeek
   uses the paid key saved from the setup AP and `deepseek-flash` only.
2. **PEAK SAVER** — ON/OFF (default OFF). When provider is DeepSeek and peak
   saver is ON, the device automatically uses the last selected Groq model
   (Page 8, with normal Groq failover) during DeepSeek peak pricing hours:
   **01:00–04:00 and 06:00–10:00 UTC, Monday–Friday**. Outside those hours it
   automatically returns to DeepSeek Flash.
3. **DS KEY** — read-only `SET` / `NOT SET` status; tapping it opens the setup
   AP so the DeepSeek key can be entered/saved.
4. **DS MODEL** — read-only `FLASH 240T` (`deepseek-flash`, non-thinking,
   240-token completion cap).

**Page 10 / 11**
1. **PIXELJOY** — ON/OFF live mirror enable (default OFF). When ON, new
   generated thoughts and Groq chat replies are mirrored to the saved PixelJoy
   BLE panel; history playback is never mirrored and mirroring is skipped while
   asleep.
2. **PJ COLOR** — `<` / `>` cycles WHITE / RED / GREEN / BLUE / CYAN / YELLOW /
   ORANGE / PURPLE.
3. **PJ SPEED** — `<` / `>` cycles SLOW (12) / NORMAL (25) / FAST (50, default).
4. **PJ TEST** — sends `MOTE TEST` right now using the saved panel (or scans if
   none is saved).

**Page 11 / 11 — MIX SETTINGS**
Four ON/OFF toggles for what MIX includes between NWS turns:
1. **MIX CHATBOT** — self-generated chatbot thoughts (fallback if all off).
2. **MIX WIKI** — random Wikipedia summaries.
3. **MIX JOKES** — dad jokes (default **OFF** to keep them out of the mix).
4. **MIX QUOTES** — random quotations with author context.

NWS remains controlled separately by **NWS SET** on Page 7. The same four
checkboxes are also available in the setup AP. Changes take effect on the next
MIX turn; MIX shuffles only the enabled kinds.

**BACK** goes to the previous page, or closes settings from page 1. **NEXT**
cycles pages. The keypad has 0–9, `.`, `-`, DEL, CLR, CANCEL, OK; it validates
coordinates on OK (lat −90..90, lon −180..180) and NWS SET on OK (0–100).

Short taps on the content area (below the header) are still counted as the
faint "something touched the glass" sense; header/settings taps are UI only.

## Models, rate limits, and quota math

The device uses **three free Groq models**, each with its own free-tier request
quota (observed 100 requests/day per model):

1. `openai/gpt-oss-20b` — default/primary voice
2. `openai/gpt-oss-120b` — first failover
3. `qwen/qwen3.8-27b` — second failover

**Providers:** Groq is the default. The optional paid **DeepSeek** provider
uses `deepseek-flash` only (never the Pro model), explicitly requests
non-thinking mode (`thinking: {"type": "disabled"}`), and caps each request at
`min(callers cap, 240)` completion tokens with the same 2,000-token request
ceiling. DeepSeek requests use the device's paid key, count against the same
configured daily software budget, and have their own local persisted daily
counter (`quota` key `ds`); there is no automatic cross-provider failover on
API errors — switch providers explicitly in Settings → Page 9 or the setup AP.
Groq's three-model failover below applies whenever provider is Groq.

**DeepSeek peak saver:** when enabled on Page 9 (or the setup AP), a device
with provider DeepSeek automatically treats the effective provider as Groq
(the last selected preferred Groq model from Page 8, with normal Groq failover)
during DeepSeek peak hours — **01:00–04:00 and 06:00–10:00 UTC, Monday–Friday**
(Chinese public holidays are not tracked) — and switches back to DeepSeek
Flash automatically outside them. The effective provider change is logged on
serial, the header counter follows the active provider, and the next scheduled
thought is gently rescheduled so it can use the newly available provider.

The default strategy is **preferred model with automatic failover**: every
request starts with the model selected in **Settings → Page 8 → MODEL** (default
`openai/gpt-oss-20b`). If that model reaches the per-model **SWITCH AT** cap
(default **90**, adjustable 10–100 in steps of 5) or returns HTTP 429, the same
request is automatically retried on the next model in order (`20b → 120b →
Qwen`, wrapping from the selected model). Models at/above their effective cap
are skipped on later requests until their probe/reset time passes; then one
probe request refreshes the count from the headers and requests return to the
preferred model when capacity exists. With the default 90 cap and a 100/model free
limit, the device moves on at 90 and leaves **10 requests of headroom per
model** for other projects, avoiding most 429s. Setting SWITCH AT to 100 means
switch only when the server limit or an actual 429 is hit. `gpt-oss` models run
with `reasoning_effort: low` / `reasoning_format: hidden`; Qwen3 runs with
`reasoning_effort: none` to skip hidden thinking. Request bodies are otherwise
identical across models.

The software daily cap defaults to **300** (`DEF_BUDGET` / `MAX_BUDGET`; older
saved 75/100 budgets migrate once to 300) and can be set from 1 to 300 in
settings or the portal. The header counter shows total used across models over
this configured budget.

**Server-reported counts are authoritative.** Every Groq response is inspected
for:

- `x-ratelimit-limit-requests`
- `x-ratelimit-remaining-requests`
- `x-ratelimit-used-requests` (if present; otherwise `limit - remaining`)
- `x-ratelimit-reset-requests`
- `retry-after`

Each model stores the last server-reported `used`/`limit` plus a probe/reset
timestamp. **Counts are never zeroed by a local timer or UTC day boundary.**
If Groq restores quota gradually (trickle-back/rolling) or another application
uses the same key, the count stays at its last known value until that model is
called again. When a model reaches its effective cap (`min(server limit,
SWITCH AT)`), it is skipped until its probe time (`reset-requests`, or a
15-minute fallback from a 429); then one probe request is allowed to refresh
the real count from the response headers. Network failures leave the last
known values untouched instead of inventing local increments. A 429 marks the
model full until the next probe and the request fails over to another **Groq**
model; only Groq models are failover targets — DeepSeek is used only when
explicitly selected (or via DeepSeek peak saver outside peak hours). Serial
logs every response:

```
[groq] gpt-oss-20b http=429 used=100/100 reset=900s
[groq] gpt-oss-120b http=200 used=1/100 reset=...s
[groq] gpt-oss-120b ok tokens=... (p=... c=...) finish=stop
```

The header counter shows the selected Groq model's observed usage over its
own server limit (e.g. `120B 12/100`); DeepSeek shows its local request count
over the software budget. All per-model observed counts are shown by serial
`status`. Because Groq's headers are account/model-level, external usage on the
same key is reflected once that model is next called. Models are persisted in
NVS namespace `quota`, key `gm` as a compact 36-byte blob (`used:16,
limit:16, resetAt:32, dayKey:32` × 3); the legacy `q2` aggregate still mirrors
the active total. Serial `resetquota` clears the saved counters for a fresh
sync.

Scheduling spreads the remaining budget over **awake time left until sleep**,
using the lower of the software budget remaining and the summed per-model
headroom:

```
remainingBudget = budget - totalObservedUsed
modelHeadroom   = sum(max(0, effectiveModelLimit[i] - used[i]))
remaining       = min(remainingBudget, modelHeadroom)
awakeSecLeft    = seconds until sleep (or 86400 if always-awake)
interval        = awakeSecLeft / remaining    (±8% jitter, min 60s, floor 90s)
```

Lining the horizon up with the local wake/sleep window fixes the old bug where
an overnight wake window crossed UTC midnight (e.g. 17:00 local in MST) and
compressed all 300 requests into the few awake hours before that UTC boundary
(~1 request/minute). When the budget or all model headroom is exhausted, the
next check waits for the earliest probe time (falling back to a 15-minute
probe window), not for UTC midnight. When the device is in its OFF/sleep window
it runs the screensaver and sends nothing.

Request size: the project enforces a **2,000-token ceiling per request**
(`GROQ_REQUEST_TOKEN_CAP`). Completion caps are reduced dynamically based on a
prompt-length estimate (~4 chars/token + 64 overhead); private thoughts allow
up to 512 completion tokens, chat up to 320, and trivia up to 360, so hidden
reasoning plus the reply fit without empty responses while each request stays
under the ceiling.

Failures: network/other failures back off 5 min; HTTP 429 after all models fail
backs off 30 min; 401/403 backs off 1 hour.

NWS weather alert + forecast requests are **not** Groq requests and do not
affect this quota; they are fetched about every 20 minutes (retry 5 min after
a failure).

## How a thought is made

Each request carries a compact persistent memory (NVS):

- birth timestamp, boot count (session number), last-thought timestamp,
  **total thoughts generated**
- the 3 newest thoughts stored in NVS, sent to the model as already-said
  context rather than topics to continue
- current mood and up to 3 **short-lived wonders** (they expire after 10
  thoughts unless refreshed)
- UTC day + request count
- pending screen touches since the last thought

The thought angle uses a **shuffled deck** of all five categories, so every
category comes up before any repeat. Each prompt also includes a random
"stray impression" (a concrete object/word it may ignore) plus freshness,
concreteness, and anti-repetition rules near the end of the prompt.

Separately, the last **12** generated messages are kept in NVS (ring buffer,
oldest overwritten) for the on-device history viewer — so if you were away you
can still read what it said through the day. Sleep-screensaver canned lines are
not saved in the log.

The prompt includes the **full local date/time with year** and the **UTC
time**. If GPS coordinates are set, it also gets its position on the outside
map and the latest NWS line (active alerts summary, or "none right now").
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

`THOUGHT` is cleaned, stripped to ASCII, and hard-capped at 360 characters.
`MOOD` drives the text colour and the RGB LED. `WONDER` is added to the
persistent wonder list. If the model ignores the format, the reply is parsed
best-effort and still shown.

## Display / animation

- Thinking pause with a blinking cursor, then one character at a time (about
  36–70 ms per letter, slower on punctuation and spaces) so it feels like
  typing/thinking.
- Mode 1 word-wraps 24×10 at built-in font size 2 below the header (Mode 2
  uses 50×9 at font size 1 under the robot).
- The user picks **background colour** and **text colour** (TEXT COLOR = MOOD
  keeps the old mood-driven palette; explicit colours override it). The RGB
  LED still follows mood.
- Backlight dims to ~27% 20 seconds after a thought finishes, full brightness
  while typing or in settings; the sleep screensaver uses a dimmed ~47% while
  typing and ~22% when idle.
- Touch is a **sense**, not a control: short content-area taps are counted
  silently and surfaced in a later prompt as "something touched the glass of
  your screen N times." Header/settings/editor taps are UI only. A 3-second hold
  opens the setup portal.

## PixelJoy BLE LED panel

`src/pixeljoy.cpp` mirrors the latest generated message to a PixelJoy `P0xx`
BLE LED panel (verified against a `P0AD_2207` 96x16 panel). It scans or
direct-connects using a saved BLE address + model PID, negotiates MTU 512,
completes the CCHIP handshake, reads properties, rasterizes 5x7 glyphs into
1-bpp text files, uploads via single-frame or multi-packet A2 flow-controlled
frames with ACKs, splits long messages into panel-sized chunks (99 glyphs plus
a trailing spacer on non-600 panels, 599 on 600-capable panels), sends
`SHOW_TEXT` marquee commands with the selected color/speed, and waits the
estimated scroll duration plus a longer safety margin between chunks. Splits
prefer punctuation or word boundaries (never mid-word unless a single word is
longer than the limit); serial logs each chunk and warns if the chunks don't
reconstruct the original character count. `;` and `"` are also rendered.

Live mirroring behavior:
- Mirrors a new thought and a Groq chat reply only; history playback is not
  mirrored.
- Skipped while asleep and when PIXELJOY is OFF.
- Before each BLE send, off-screen display canvases are freed and WiFi is
  switched off; after the send WiFi is re-enabled/reconnected and the canvases
  are reallocated. Display stays visually frozen during the brief BLE window.
- Uses **NimBLE-Arduino** (lower RAM/flash than Bluedroid) with Classic BT
  memory released at boot, lazy per-mode display canvases (freeing the scene
  canvas when leaving Mode 6) so TLS has enough contiguous heap, and a clean
  BLE stop after each send (heap restored; repeat init tested).
- WiFi restore uses `disconnect(false)` + `mode(WIFI_OFF)`, then waits up to
  8 s for reconnect/DHCP and logs the restored IP/DNS before continuing. This
  fixed a post-send state where WiFi showed connected but DNS/HTTPS failed.
- Panel address/model/color/speed/enable can be set in the setup AP form, and
  Page 10 provides enable/color/speed/test. `pjtest` auto-saves a discovered
  panel's address and PID.

Serial commands:
- `pjscan` — scan and log nearby PixelJoy panels.
- `pjtest [text]` — send test text via the mirror path (default `MOTE TEST`);
  scans and saves the panel if no address/model is stored yet.
- `pjson` / `pjoff` — enable/disable live mirroring from serial.

## Optional SD card life log (Phase 3)
The CYD's SD slot is optional and mounted on its own **HSPI bus** (CS 5, SCK
18, MISO 19, MOSI 23) so it does not touch display/touch pins. If no card is
present or SD CARD is OFF in Settings → Page 7, the firmware logs
`[sd] no card (optional)` / `[sd] disabled in settings` and runs exactly as
before using NVS; while enabled it retries mounting every 2 minutes. Removing the card while
running is also safe: the next failed write logs `[sd] card lost (...)`, closes
the SD driver, and continues without SD; reinserting it lets the periodic
retry remount and resume logging with a gap.

While mounted, `/life.log` gets timestamped tab-separated entries (UTC epoch):
- `THOUGHT` — mood + full generated thought
- `CHAT` — user message + assistant reply (local check-ins and Groq replies)

Only the most recent few entries are loaded into RAM (tail of the file) and
the newest 3 are added to brain/chat prompts as a compact timestamped life
context (“how long alive” comes from the existing birth/boot/last-thought
fields; timestamps let it reference what it said and when). If the card is
absent or removed, prompts still work from NVS and existing RAM recent entries,
with gaps accepted.

## Serial commands (115200 baud)

| Command | Effect |
|---|---|
| `help` | list commands |
| `status` | WiFi, time, quota, memory, mode, heap, next-thought countdown |
| `prompt` | print the exact prompt that would be sent next (no request) |
| `think` | force a thought now (bypasses schedule/sleep; still respects quota) |
| `mode` | cycle display mode (1 calm ↔ 2 robot) and save |
| `invert` | toggle display colour inversion and save |
| `rgb` | toggle red/blue colour-order swap and save |
| `demo` | toggle offline mock mode and save |
| `portal` | open the setup portal immediately |
| `presence` | simulate a presence event and queue a check-in prompt |
| `csitest` | start WiFi-CSI diagnostic on the current router connection |
| `csistat` | print current CSI/motion-model counters now |
| `csical` | treat the current room as quiet and learn for 10 s |
| `csistop` | stop CSI diagnostic and restore WiFi settings |
| `resetmem` | clear the persistent character memory |
| `resetquota` | clear saved model counters and probe times for a fresh response sync |
| `clearhist` | clear the saved generated-thought history |
| `clearchat` | clear chat history and the open conversation thread |
| `triviareset` | clear trivia score, streak, and saved question |
| `pjscan` | scan and log nearby PixelJoy P0xx LED panels |
| `pjtest [text]` | connect and send test text to PixelJoy (default `MOTE TEST`); saves discovered address/model |
| `pjson` / `pjoff` | enable / disable live PixelJoy mirroring |
| `reboot` | restart |

## WiFi CSI presence sensing
`src/presence_csi.cpp` is a compact adaptation of SquachWatch-CYD's HUMAN
SENSING engine (which credits ESP32Marauder's CSI work). Mode 7 starts it
automatically while awake on WiFi; it is also runnable manually with `csitest`
for bench diagnostics.

- Uses the existing WiFi station connection; does not disconnect, scan, or
  enter promiscuous mode. It pings the router gateway with paired raw lwIP
  ICMP echo requests (~50 pings/s), captures CSI from the router's replies,
  filters by the AP's BSSID, locks onto one frame shape/length, and feeds the
  50-tone `RoomSense` model. State `MOVING`/`HERE` (or a 15 s hold after motion)
  raises a presence event that feeds the check-in prompt.
- Leaves the existing WiFi bandwidth and modem-sleep settings untouched so
  CSI cannot disturb the active connection. While CSI is running in Mode 7,
  timed fallback check-ins are suspended. The probe is briefly paused around
  Groq/NWS HTTPS requests and restarted afterwards so HTTP traffic always has
  the radio to itself; if a Groq request fails while CSI was running, CSI
  backs off for a minute and falls back to timed checks meanwhile.
- `csitest` enables verbose once-a-second serial diagnostics: `state`
  (`STARTING`, `LOW_DATA`, `EMPTY`, `HERE`, `MOVING`), `score`, `rate`, `rssi`,
  `motion`/floor, `still`/floor, ping replies/sent, CSI
  seen/accepted/other/dropped, locked frame kind, and free heap. Without
  `csitest`, Mode 7 prints only startup/errors, lock changes and presence
  events. `csistat` snapshots now, `csical` learns the current room as quiet
  for 10 s, and `csistop` stops it (Mode 7 will auto-restart it while active).
- Memory: CSI queue (~4.4 KB) + RoomSense (~2.7 KB) are allocated from heap
  only while CSI is running and freed on stop.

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
  replayed frame format). The trick that makes them look smooth on a slow SPI
  panel is not redrawing the whole screen each frame: static background is
  drawn once, and each frame only touches the small rectangles that actually
  change, with timing based on `millis()`. Our robot face follows exactly that
  pattern — head/ears/static outline once, then only eye, mouth, antenna and
  tear rectangles are cleared/redrawn at ~18 fps. The calm mode's typewriter is
  the same incremental idea: draw only the next character instead of clearing
  and reprinting the screen.
- **RGB/BGR colour swap** in SquachWatch reissues the panel's MADCTL command
  with the BGR bit toggled (rereading rotation bits too). Arduino_GFX has no
  runtime API for that, so `display.cpp` subclasses the ILI9341 driver and does
  the same MADCTL write. Inversion in SquachWatch is a separate display setting;
  ours is in the portal, the on-device settings screen, and serial `invert`.

## Files

- `src/main.cpp` — boot sequence, scheduler, wake/sleep, serial commands
- `src/settings.cpp` — NVS settings + time/schedule helpers
- `src/memory.cpp` — persistent character memory (NVS JSON)
- `src/brain.cpp` — prompt builder, Groq HTTPS call, parser, mock thoughts
- `src/display.cpp` — Arduino_GFX setup, typing animation, mood colours/LED
- `src/touch_sense.cpp` — XPT2046 polling, coordinates, tap/long-hold detect
- `src/portal.cpp` — setup AP, WiFi scan, web form, save/skip/close
- `src/weather.cpp` — NWS active weather alerts HTTPS client (free, no key)
- `src/history.cpp` — persistent 12-message history ring in NVS
