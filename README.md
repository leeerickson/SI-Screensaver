# SI Screensaver 2.4.2

A Windows screensaver and digital-signage player. Each monitor shows its own
web pages full screen in Google Chrome. Monitors with nothing to show get the
SI logo with the time, date, weather and a message bouncing around the screen.

Default page: https://www.dancersinc.com/signage-display/

Also for Mac (2.5.0): see [Mac version](#mac-version) below.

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
- Colour (Pink, White, Cyan, Gold, Green: the studio tools' spike-tape colours) and size (Small, Medium, Large).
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
- **A page fails to load** (internet down, site down): if another page is
  already showing, it stays up and the failed page is tried again later.
  Otherwise that monitor shows the clock with "Reconnecting…", tries again
  every 15 seconds and puts the page back as soon as it loads.
- **A page freezes or crashes** ("Aw, Snap!"): each page is checked every 10
  seconds. If it stops answering twice in a row, it's loaded again.
- **Chrome crashes or is closed**: it's restarted on that monitor within a few
  seconds (waiting longer each time if it keeps closing right away).
- **A Chrome left over from an earlier run** using the screensaver's profile is
  closed before starting, so it can't take over the new window.
- **Chrome's control port can't be used** (for example blocked by a company
  policy): after 10 seconds each monitor simply shows its first page, without
  rotation or recovery. If only the WebSocket part is blocked, pages still
  rotate and reload, but switch after a fixed 6 seconds and frozen pages
  aren't detected.
- **Chrome isn't installed**: every monitor shows the clock.

New pages and reloads load in the background and switch over as soon as
they have finished loading (up to 30 seconds for slow sites), so the screen
doesn't flash white or show a half-drawn page.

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
Signed builds are made automatically by GitHub Actions
(`.github/workflows/build.yml`) using **Azure Artifact Signing** (formerly
Trusted Signing). Each push to `main` builds on Windows, signs
`SIScreensaver.scr`, builds the installer around the signed copy, signs the
installer, checks both signatures and uploads them as a build artifact
(Actions tab > latest run > Artifacts). Pushing a tag such as `v2.4.1` also
publishes them as a GitHub Release.

Until signing is set up, the workflow skips the signing steps and produces
unsigned builds (artifact name ends in `-unsigned`).

### One-time setup
1. **Azure subscription.** Sign in at https://portal.azure.com (a
   pay-as-you-go subscription is fine). Under Subscriptions > your
   subscription > Resource providers, register `Microsoft.CodeSigning`.
2. **Artifact Signing account.** Create one (search "Artifact Signing" in the
   portal), Basic plan (about $9.99/month). Note its region; the endpoint is
   based on it, e.g. East US = `https://eus.codesigning.azure.net/`.
3. **Identity validation.** In the account, open Identity validation and
   create a *Public* validation for yourself or your business. Microsoft
   checks your documents; this can take a few days. Eligibility rules for
   individuals and organizations are set by Microsoft and have changed over
   time, so check what the portal offers you.
4. **Certificate profile.** Once validated, create a certificate profile of
   type *Public Trust* linked to that validation. Note its name.
5. **App registration for GitHub.** In Microsoft Entra ID > App
   registrations, create one (e.g. "SI Screensaver signing"). Under
   Certificates & secrets > Federated credentials, add *GitHub Actions
   deploying Azure resources* with organization `leeerickson`, repository
   `SI-Screensaver`, entity type **Environment**, environment name
   `signing`. No password or secret is created.
6. **Permission.** On the certificate profile (Access control (IAM)), assign
   the role **Artifact Signing Certificate Profile Signer** to that app
   registration.
7. **GitHub settings.** In the repo, Settings > Secrets and variables >
   Actions:
   - Secrets: `AZURE_CLIENT_ID` (the app's Application ID),
     `AZURE_TENANT_ID` (Directory ID), `AZURE_SUBSCRIPTION_ID`
   - Variables: `ARTIFACT_SIGNING_ENDPOINT` (e.g.
     `https://eus.codesigning.azure.net/`), `ARTIFACT_SIGNING_ACCOUNT`
     (account name), `ARTIFACT_SIGNING_PROFILE` (certificate profile name)
8. **Run it.** Actions tab > Build and sign > Run workflow (or push a tag
   like `v2.4.1` for a release). The artifact name ends in `-signed`.

### What signing does and doesn't do
- Windows shows the verified publisher name instead of "Unknown publisher",
  and the files can't be altered without breaking the signature.
- SmartScreen's "Windows protected your PC" can still appear for a while: it
  is based on download reputation, which builds up as people run signed
  copies.

### Local signing (testing only)
`build.sh` can still sign with a `.pfx` file via osslsigncode
(`SIGN_PFX=cert.pfx SIGN_PASS=... ./build.sh`). Publicly trusted
certificates are no longer issued as `.pfx` files (since June 2023 their
keys must stay on a hardware token or in a cloud service), so this is only
useful with a self-made test certificate.

## Mac version
`mac/` holds the Mac version (2.5.0): the same pages per monitor, rotation,
time ranges, background loading, recovery, clock screen, weather, message,
logo, shared settings and log. It is Objective-C with Apple's own frameworks
(WebKit shows the pages, so Chrome isn't needed on a Mac).

**Download:** Actions tab > *Mac build* > latest run > Artifacts >
`SI-Screensaver-mac-…` (the `.dmg`). Pushing a tag such as `v2.5.0` also adds
the `.dmg` to that GitHub Release. Universal (Apple silicon and Intel),
macOS 11 or later.

The disk image holds two things:
- **SI Screensaver.saver**: double-click it to install the screensaver, then
  choose it in System Settings > Screen Saver and click **Options…** to set
  the pages. It closes when the mouse moves or a key is pressed.
- **SI Screensaver.app**: Settings, **Start signage now** (full screen on
  every monitor, Ctrl+Shift+Q closes it), **Start as full-screen signage when
  you log in** (keeps the display awake, closes only with Ctrl+Shift+Q),
  **Install screensaver…**, and *Close when* like on Windows.

Differences from Windows:
- macOS runs screensavers in a sealed-off area, so the screensaver and the
  app each keep their own settings (Options… and the app's Settings). Use
  Export / Import, or point both at the same shared settings web address.
  Settings files move freely between Windows and Mac.
- Files: `~/Library/Application Support/SI Screensaver/` for the app;
  `~/Library/Containers/com.apple.ScreenSaver.Engine.legacyScreenSaver/Data/Library/Application Support/SI Screensaver/`
  for the screensaver. **View log** in either Settings window shows its log.
- Start at login is a launch agent:
  `~/Library/LaunchAgents/com.streamingidiot.siscreensaver.signage.plist`.
- Frozen pages are found the same way (no answer twice in a row, about 20 s)
  and reloaded; a crashed page is reloaded straight away.

**Signing.** Until Apple signing is set up the build is signed ad hoc: macOS
asks for confirmation the first time (System Settings > Privacy & Security >
**Open Anyway**). To sign and notarize, add to the repo's Actions settings
the variable `APPLE_TEAM_ID` and the secrets `CSC_LINK` (base64 of the
*Developer ID Application* `.p12`), `CSC_KEY_PASSWORD`, `APPLE_API_KEY` (the
text of the App Store Connect `.p8` key), `APPLE_API_KEY_ID` and
`APPLE_API_ISSUER`; the next run signs, notarizes and staples the `.dmg`.

**Build it yourself** on a Mac with the Xcode command line tools:
`mac/build.sh` (outputs in `mac/build/`). Every push runs the build and a
self-test on GitHub's Mac runners (settings files, the clock, the Settings
window, a live page, an unreachable page showing "Reconnecting…", and loading
the `.saver` like System Settings does) and uploads screenshots of them.

## Technical notes
- Chrome is controlled through its DevTools endpoints on `127.0.0.1`
  (ports 39222 and up, one per monitor), reachable only from this PC and only
  for the screensaver's own Chrome profiles. The HTTP endpoints (`/json/...`)
  open, switch and close tabs. A short DevTools Protocol conversation over a
  WebSocket (Windows' built-in WinHTTP WebSocket support, so no extra
  libraries) asks each page whether it has finished loading, whether it is
  Chrome's error page, and whether it still responds.
- The DPI-aware screensaver places each Chrome window on its monitor and keeps
  checking for 20 seconds after launch.

## Rebuild
Linux:

    sudo apt-get install gcc-mingw-w64-x86-64
    ./build.sh

Windows (MSYS2 MINGW64 shell, `pacman -S mingw-w64-x86_64-gcc`):

    CC=gcc RC=windres ./build.sh

`make_icon.py` (needs Pillow) redraws both icons: Recital Show Player's navy tile and spike-tape strips (the icon family of all the studio tools), with a crescent moon for the screensaver and a download badge for the installer.
