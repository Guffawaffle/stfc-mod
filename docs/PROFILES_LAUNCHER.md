# Profiles launcher and session maintenance

The complete mod package bundles Profiles support. Ordinary launches keep the
existing Windows login and game settings. Opening the profile picker does not
activate isolation or start another game.

## Choose a profile on Windows

Start the game normally once, then open `STFC Profiles.lnk` beside `prime.exe`.
The updater refreshes this link after installing a verified package; startup
retries setup if needed. Existing unrelated links are preserved.

For a second modded installation, open **STFC Profiles.lnk** in that game's
folder. Play, Mod and session restart all use that installation and its
`version.dll`. You can select the same named profile once its previous game
has closed. The profile keeps its existing login and settings.

The picker lists the existing Windows setup and named isolated profiles. Select
a setup and choose Play, or create and rename profiles in the same window.
The picker marks both the existing setup and named profiles as running when it
detects them in the selected installation. It checks again before launching to
avoid starting the same setup twice. Session status updates automatically.
Refresh also reloads the catalog without launching a game.

Choose the **Mod** tab to check the installed mod and choose a release or a
verified backup on this PC. **Recover STFC Mod** and **Update STFC Mod** open
that tab in the same Profiles window.
Opening this tab leaves game sessions running; installation still requires the
normal signed-package verification and session confirmation. After replacing the
DLL, close this window and reopen the refreshed Profiles shortcut for further
profile launches. A stale link refuses to launch through different installed mod
bytes; starting the game normally refreshes it.

**Include prereleases** is an explicit, off-by-default filter in the Mod release
picker. It offers published RC packages without changing the recommendation or
ordinary update subscription. A new selection is required after changing it.

Named game windows show the catalog name captured at admission, for example
`[Second account] Star Trek Fleet Command`. Immutable profile IDs still select
storage and configuration paths. Ordinary launches retain the normal game title;
legacy `-ccm` launches retain their file-stem label.

The picker runs from a verified local copy of the mod DLL and needs no
additional download. The embedded waffle badge supplies the window and shortcut
icons. Profiles, Update and Recover use the same taskbar identity.

## Restart or update shared sessions

Choose `Restart all sessions` in the in-game mod update details to inspect the
running sessions for that installation. The preview includes ordinary launches
and named profiles, rather than every saved profile. Twelve named sessions plus
an ordinary session appear as thirteen rows in one scrolling table.

Confirmation captures the displayed plan and reserves the installation before
asking games to close normally. Cancellation leaves sessions running. Unknown
launch routes require attention. A refused close prevents installation; the
coordinator does not force-kill a game to obtain update access.

After verifying its signed candidate, the in-game updater asks for Restart
confirmation. When the authenticated initiating game is the sole ordinary
session and automatic reopening is supported, that confirmation is enough;
there is no second review. Profiles still reserves the installation and
revalidates the complete session set before accepting custody or closing the
game. Additional or named sessions, changed plans and packages without automatic
reopening use the visible preview and require explicit confirmation. Refreshing
a preview never automatically accepts it.

When confirmation is pending, the in-game update action offers **Show window**.
Reopening the external update/repair shortcut reveals an existing window without
starting another operation. Hidden, minimized and off-screen windows are fitted
back onto an available monitor. See [Update and repair](UPDATE_REPAIR.md) for
release selection, recovery without matching history, and command-line access.

Once all sessions have closed, the mod applies one verified update under
exclusive installation access. It then refreshes shortcuts and reopens only the
previously running sessions, using their captured profile/configuration/log
routes and working directories. The exact newly installed helper performs these
restarts while the maintenance reservation remains held.

Successful restarts are not repeated when retrying failed sessions. Lost
continuation results require fresh session inspection instead of replaying an
uncertain plan. Ordinary startup confirms installation admission without
claiming isolated-profile readiness.

## Choose a game app on macOS

In **Profiles → Play**, select **Default** (or the name you gave your ordinary
game) and click **Choose Game…**. Quick Launch remembers that app after you
close the window or restart the launcher. **Use Xsolla Game** returns Default
to the managed installation when available. Quit the ordinary game before
changing its app. Only one ordinary session can use that login at a time,
even across different copies of the game.

For a separate login, choose **New Profile…**, enter a name and check the app
before choosing **Create**. The picker starts with Default's current app.
You can choose a different copy during creation. Afterward the app is read-only
in the launcher. Both launch buttons use that profile's saved app. Changing
Default leaves named profiles alone. Older profiles with no saved app continue
to use the Xsolla installation.

If a named profile’s game is missing, restore the app at its original location,
then choose **Refresh**. For mod maintenance in the meantime, select a profile
with an available game in **Play**. **Game update** only updates
the Xsolla installation. **Mod** manages the shared launcher. Quit all copies
of STFC before installing or restoring a launcher version.

Choosing another copy of the game keeps the same profile data. If you want
to try an older game client with separate preferences, create a new profile.

## Presentation and shared ownership

The Windows picker and maintenance window use the Mac launcher's navy/pale
surfaces, cyan primary action and font hierarchy. Their game-folder paths share
one selectable footer slot below the buttons, including compact layouts.
The Play/Mod navigation and action slots remain reserved throughout an
operation; active installation work prevents switching into profile launch work.
Loading, selection, progress, errors, retry and completion keep the same window
and control rectangles. Long diagnostics scroll within reserved space; table
columns, selection and scroll position remain stable.

Only monitor, DPI and system-setting changes can select another fitted layout.
Unsupported display scales are rejected before replacing fonts referenced by
existing controls. Dropdowns, checkboxes and scrollbars retain native input and
accessibility semantics while using the shared palette.

STFC Profiles owns catalog operations, session planning, reservations, normal
close requests, sequential restarts and the Windows native views. The Mac
launcher consumes the same catalog operations through its bundled CLI. Runtime
preparation, signed package verification and DLL-host authentication remain with
the mod. See the pinned [session contract](https://github.com/Guffawaffle/stfc-profiles/blob/7a0c2aad8b0a39029e3e5c59c07a5ab6dbedf58d/docs/SESSION_MAINTENANCE.md).

## Build and qualification boundaries

Profiles source is pinned by immutable revision and content hash. Default
Windows builds need native XMake 3.0.8 and Visual Studio; the full package includes
the matching CLI. macOS retains its bundled coordinator and browser guardian.
The updater verifies the package's publisher, bytes, product and version. A
different Profiles source revision does not block a valid update. Existing 2.6.x
installations take the 2.6.2 updater fix through their normal update controls,
then check again for the launcher release.

A verified update can still install if that version cannot automatically reopen
sessions. The preview disables that choice and asks you to start the game normally
after installation. The window and its controls keep the same positions.

Local fixture coverage includes catalog dispatch, installation maintenance,
helper authentication, shortcut publication, failure recovery, native keyboard
input and fixed layout geometry. Windows runtime checks cover picker launch,
named titles, automatic close detection and mixed ordinary/profile restarts,
including official-launcher arguments. Each result belongs to its exact tested
artifact; it does not establish signed replacement or recovery to different
bytes. Genuine mixed-DPI transitions, alternate native themes and Mac maintenance
runtime remain separate qualification.
