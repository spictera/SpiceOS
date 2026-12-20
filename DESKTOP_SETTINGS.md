# File icons and system indicators

Workbench now selects file icons from the configured MIME type, with extension
fallbacks for common audio, tracker modules, video, images, text, documents,
archives, web pages and executable programs. Unknown files have a separate icon.
The artwork is original four-colour pixel art drawn for SPICEOS.

`tools/make_native_icons.py` produces classic big-endian Amiga DiskObjects in
`icons/native/def_*.info` and `.icon`, plus identical built-in fallback artwork.
Both suffixes use the same native format; `.info` is preferred. The layout
uses the DiskObject and Image structures in the
[AROS Workbench headers](https://github.com/aros-development-team/AROS/blob/master/compiler/include/workbench/workbench.h)
and [Intuition headers](https://github.com/aros-development-team/AROS/blob/master/compiler/include/intuition/intuition.h).
The bounded reader supports 32×32, one/two-plane classic images without drawer
extension data. Other sizes, NewIcons, GlowIcons and SVG sidecars are not decoded
by this reader; unsupported or corrupt icons use the fallback. Stored pointers
are treated as format flags, never as native addresses.

`make icon-package` generates both the existing SVG/PNG package and these native
icons. `tools/install_icons.py` installs defaults into `/ENVARC/sys`. Workbench
loads valid `def_<type>.info` (or `.icon`) overrides asynchronously after the
first desktop frame. A file-specific `<filename>.info` or `.icon` overrides the
type icon. If both are valid, `.info` wins. Icon sidecars stay hidden in drawers.
The shipped default names are unknown, drawer, text, mod, audio, video, picture,
archive, document, web and program.

## Drawer interaction

Files are displayed as a wrapping grid of icons with names underneath. A single
click selects an icon; a double-click opens a file, drive or drawer. Desktop
launchers follow the same convention. Toolbar, menu, dock and status buttons
remain single-click actions. Input timestamps determine double-click timing,
including when delivery is delayed. Enter activates the focused icon.

The Files navigator retains navigation in one window. Each new location displays
its title/path and a loading state before enumeration begins. Entries arrive in
small batches, icon sidecars update afterward, and scrolling/resize reuse a pool
of visible icon widgets. The full directory model can grow without requiring a
widget for every file. Navigating elsewhere cancels stale listing results.

File previews show their window/loading state before reading the file. Media
program loading also runs in the file worker; its window shell appears first,
then the UI task initializes the application when its program is available.

## Status and preferences

The three buttons at the right of the top bar open Network, Audio and Location
preferences. The matching panels also appear in the scrollable Preferences
sidebar. Indicators refresh from the service/device every two seconds.

* Network: grey means disabled or unavailable; amber means enabled without an
  IPv4 address; black means IPv4 configured. This does not assert internet
  reachability. Enable/disable, DHCP and manual IPv4/netmask/gateway/DNS are real
  networking-service operations, restricted to user 0 or the kernel-assigned Workbench desktop credentials. Applying changes closes
  existing connections; outstanding DNS lookups must finish first. DHCP obtains
  both addressing and DNS automatically. Static mode permits a chosen DNS
  server. `/ENVARC/sys/network.prefs` saves the applied machine configuration.
* Wi-Fi: the current driver is wired virtio Ethernet. The panel explicitly shows
  that no supported Wi-Fi adapter is available. SSID scanning, authentication,
  radio power and signal-strength reporting need a Wi-Fi driver/backend.
* Audio: black means non-muted master output; grey with a cross means muted,
  zero volume or unavailable. The AC97 master register is independent of each
  player's PCM volume. A non-exclusive `ahi.device` control unit (unit 1) supports
  GET_MASTER/SET_MASTER and cannot submit PCM or stop playback when closed.
  Existing unit 0 playback ownership is preserved. Per-user preferences are saved
  as `/ENVARC/sys/audio-<uid>.prefs`.
* Location: grey means disabled, amber means enabled without a fix, black means
  an explicitly supplied manual location. It is off by default. Coordinates and
  accuracy can be entered in Preferences and saved per user as
  `/ENVARC/sys/location-<uid>.prefs`. No external requests or location providers
  are used. `location.library` exposes per-user settings and a gated GetFix that
  returns DISABLED or UNAVAILABLE until an enabled manual fix exists. Disabling
  returns no coordinates. This is groundwork for the browser, not an implemented
  Web Geolocation API: per-origin consent, watch lifetimes, provider freshness
  and GPS/Wi-Fi positioning remain future integration work.
* Voice Control: each recognized command phrase is listed with a dropdown of
  desktop actions (Open SpiceNet, Open Notepad, Volume up/down, Mute/Unmute,
  Play/pause, Start/Stop gestures, Previous/Next track, Start/Stop casting,
  Disabled) and a Test button that runs the selection immediately. Save writes
  the per-user record `/ENVARC/sys/voice-<uid>.prefs`; Reset defaults restores
  the built-in bindings. The phrase vocabulary and default mapping live in
  `apps/whisper/voice.h`, shared with the Whisper service so recognition and
  Preferences cannot drift.

Changes apply before they are saved. A failed save is reported as session-only;
invalid inputs leave active settings intact. The binary preference records carry
a version magic and are only accepted at their exact expected length.

## Selecting, arranging and moving icons

Drag with the left button on empty drawer space to draw an animated dotted
selection rectangle. Releasing keeps the intersecting icons highlighted. Drag
any highlighted icon to move the group; a preview shows up to four icons, the
selected count and the destination. Clicking empty space clears the selection.

Drop on empty space in the same drawer to arrange icons. Positions are saved
asynchronously in that directory's hidden, checksummed `.wb-icons` file and
restored when reopening the drawer or rebooting. Unreadable or corrupt layout
records fall back to the automatic grid. Position records are separate from
the native `.info` artwork.

Drop on a drawer icon, Up, the System drive, or the desktop Trash gadget to move
the selected files and directory trees. **Move to...** accepts an absolute
destination directory. Existing destinations are never overwritten: a failed
group move leaves all selected sources in place. Native `.info` and `.icon`
sidecars travel with their objects. Moves currently stay on the mounted SpiceOS
filesystem and retain its 63-byte pathname limit.

Trash stores objects in `/Trash`, assigning a suffix for duplicate names.
Double-click Trash to open it, then drag objects out to recover them. There is
currently no permanent-delete or Empty Trash command. Filesystem work and
position saves run on the file worker; the input task continues independently.
The footer reports operation errors, including failed position saves.

## Interaction tests

`tools/test_lvgl_qemu.py --drag-drop` uses a disposable image to check animated
marquee selection, group previews, arrangement, saved positions after reboot,
collision rejection, arbitrary-path moves, sidecars and recovery from Trash.

`make test-desktop-settings-host` checks IPv4 validation and native icon
bounds/truncation handling under ASan/UBSan.
`make test-desktop-settings` exercises actual service/device controls.
`tools/test_lvgl_qemu.py --desktop-settings` uses a disposable image to exercise
the status buttons and Preferences panels, applies network disable/master mute/manual location, and verifies saved state after a reboot. Existing images are not rewritten by
these tests.
