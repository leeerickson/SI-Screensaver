# SI Screensaver 2.3.1

A Windows screensaver and digital-signage player. Each monitor shows its own
web pages full screen in Google Chrome. Monitors with nothing to show get the
SI logo with the time, date, weather and a message bouncing around the screen.

Default page: https://www.dancersinc.com/signage-display/

## Install
1. Copy `SI Screensaver Setup.exe` to the Windows PC. Google Chrome must be
   installed. No admin rights are needed.
2. Double-click it and click **OK**. It installs for the current user, makes
   SI Screensaver the active screensaver and adds Start Menu shortcuts:
   - **SI Screensaver Settings**
   - **SI Signage (full screen)**: starts the signage now; Ctrl+Shift+Q closes it
3. When asked, open the settings.

Upgrading from 2.0-2.2 keeps your pages.

## Pages for each monitor
One web address per line. If there are several lines, the pages take turns.

    https://www.dancersinc.com/signage-display/
    09:00-17:00 https://example.com/daytime 30
    17:00-09:00 https://example.com/evening
    # lines starting with # are ignored

- **Time range** (optional, before the address): the page is only shown
  between those times. Ranges can cross midnight (`17:00-09:00`).
- **Seconds** (optional, after the address): how long that page shows before
  the next one. Otherwise "Show each page for" is used (minimum 5 s).
- If no line applies right now, or the box is empty, the monitor shows the
  clock screen.
- `https://` is added if you leave it off.

**Identify monitors** shows each monitor's number on screen. **Copy Monitor 1
to all** and **Reset pages** help fill the boxes.

## Options
**Pages**
- *Show each page for N seconds*: default time per page when rotating.
- *Reload pages every N minutes*: reloads the current page in the background
  so signage stays up to date (0 = never). Default 60.
- *Mute sound*: pages never play audio.

**Clock screen**
- Time: Windows setting, 12-hour or 24-hour; show seconds; show the date.
- Colour (Pink, White, Cyan, Gold, Green) and size (Small, Medium, Large).
- *Weather for*: a city name, e.g. `Portland` or `Portland, Oregon`. Shows the
  current temperature and conditions, updated every 15 minutes. Uses the free
  Open-Meteo service (no account or key). Leave empty for no weather.
- *Message*: a line of text, e.g. "Welcome to Dancers Inc".
- *Logo image*: PNG, JPG, BMP or GIF to use instead of the SI logo.

**Behaviour**
- *Close when*: the mouse moves or a key is pressed (normal screensaver), a
  key is pressed (mouse ignored), or only Ctrl+Shift+Q. Ctrl+Shift+Q always
  works.
- *Start as full-screen signage when Windows starts*: runs the signage at
  sign-in, keeps the display awake, and closes only with Ctrl+Shift+Q.
- *Shared settings*: see below.

## Recovery
- **A page fails to load** (internet down, site down): that monitor shows the
  clock with "Reconnecting…". It checks every 15 seconds and puts the page back
  as soon as the site answers.
- **Chrome crashes or is closed**: it's restarted on that monitor within a few
  seconds (waiting longer each time if it keeps closing right away).
- **A Chrome left over from an earlier run** using the screensaver's profile is
  closed before starting, so it can't take over the new window.
- **Chrome's control port can't be used** (for example blocked by a company
  policy): after 10 seconds each monitor simply shows its first page, without
  rotation or recovery.
- **Chrome isn't installed**: every monitor shows the clock.

New pages and reloads load in the background and switch over when ready, so
the screen doesn't flash white.

## Shared settings for several PCs
1. Set up one PC the way you want, then click **Export…** in Settings and save
   the file.
2. Put the file somewhere every PC can reach: a network folder
   (`\\server\share\si-settings.ini`) or a website
   (`https://example.com/si-settings.ini`).
3. On each PC, enter that location under **Shared settings**.

Each PC then uses the shared file instead of its own settings. It checks for
changes every 10 minutes and restarts the signage with them. If the file can't
be reached, the last copy is used. "Start with Windows" stays a per-PC setting.

The settings file is plain text (INI), one `[MonitorN]` section per monitor,
so you can also edit it by hand. Use Export to create it: the file must be
UTF-16, or UTF-8 when served from a website.

## Troubleshooting
Every run writes a log: click **View log** in Settings, or open
`%LOCALAPPDATA%\SI Screensaver\log.txt` (the run before is in
`log-previous.txt`). It records:
- whether Chrome was found, and the pages for each monitor
- each Chrome start (and if it exited, with how long it ran)
- whether Chrome's local control port answers, and which page each monitor shows
- pages that failed to load and when they came back

If a monitor only ever shows the clock, the log says why.

## Where things are stored
- Program and settings: `%LOCALAPPDATA%\SI Screensaver\`
  (`settings.ini`, `shared-settings.ini` = last shared copy)
- Chrome profiles, one per monitor: `%LOCALAPPDATA%\SI Screensaver\Chrome-DISPLAYn`
  (separate from your own Chrome; bookmarks and logins are untouched)
- Start Menu: `SI Screensaver` folder

## Uninstall
Settings > Apps > Installed apps > **SI Screensaver** > Uninstall. This
removes the program, settings, Chrome profiles, shortcuts and the
start-with-Windows entry.

## Code signing
Without a signature, Windows SmartScreen warns "Windows protected your PC"
(click **More info > Run anyway**). To remove the warning, sign the files with
a code-signing certificate:

- An OV or EV code-signing certificate from a certificate authority
  (for example DigiCert, Sectigo or SSL.com), or
- Microsoft Azure Trusted Signing (low monthly cost; needs identity checks).

Then build with:

    SIGN_PFX=/path/to/cert.pfx SIGN_PASS=yourpassword ./build.sh

This signs the screensaver, embeds the signed copy in the installer, and signs
the installer (SHA-256, timestamped). EV certificates on hardware tokens and
Azure Trusted Signing are signed on Windows with `signtool` instead:

    signtool sign /fd sha256 /tr http://timestamp.digicert.com /td sha256 /a "SI Screensaver Setup.exe"

(Sign `SIScreensaver.scr` first and rebuild the installer so the copy inside
is signed too.)

## Technical notes
- Chrome is controlled through its DevTools endpoints on `127.0.0.1`
  (ports 39222 and up, one per monitor), reachable only from this PC and only
  for the screensaver's own Chrome profiles. That's how pages rotate, reload
  and recover.
- The DPI-aware screensaver places each Chrome window on its monitor and keeps
  checking for 20 seconds after launch.

## Rebuild (Linux)
    sudo apt-get install gcc-mingw-w64-x86-64 osslsigncode
    ./build.sh
`make_icon.py` (needs Pillow) redraws both icons.
