# Test a preview update

These checks are for **Guffawaffle's unofficial fork**. Use the exact signed
release candidate linked by the maintainer. A preview is separate from the
recommended stable release; enabling its picker does not change that recommendation.

Start with one ordinary game session. Additional named profiles are an optional
second pass. Keep the same installation and profile for each comparison. Do not
delete account data, preference files or recovery records to test a failure.

Use v2.9.0-rc.1 to try the new Profiles window. When v2.9.0-rc.2 is available,
open Mod on rc.1, turn on **Include prereleases**, and choose rc.2. This checks
that the launcher can move between signed previews with the same base version.
Confirm the full tag before installing and after reopening the launcher.

## First installation on Mac

Older launchers cannot discover RC prereleases. Once the signed preview DMG is
available, quit the game with Command–Q, then close the launcher. Check Activity
Monitor: the game process should be gone before opening it again. Install the
preview app from its DMG using the normal application replacement flow.

Report the preview tag, macOS version, and whether the Mac uses Apple Silicon or
Intel. The maintainer can help match those observations to the exact package.

## Check closing and relaunching

1. Start the game, wait for normal gameplay, then use Command–Q. Confirm that its
   process exits before relaunching. A new launch should leave one game process.
2. Repeat while the game is loading or returning to login. If practical, also
   quit immediately after changing a harmless mod setting with saving enabled.
3. Relaunch once and confirm that the setting was saved and normal navigation works.

If a process survives, leave it open and report what was on screen, how you quit,
and approximately when it happened. Activity Monitor's **Sample Process** output
can help the maintainer investigate. A screenshot of two processes alone does
not establish why the first one survived.

## Check the release picker

Open **STFC Profiles > Mod** and refresh the release list.

1. With **Include prereleases** off, confirm that RC entries are absent.
2. Enable it and select the linked RC. Confirm the exact version before preparing
   it. Changing the filter should clear the previous choice/prepared package.
3. Cancel before installation. The installed app and game session should remain.
4. Prepare the RC again, close the game normally, then confirm installation.
   On Mac the game must be closed first; the installer must refuse to replace
   files while it is running.
5. Open the updated launcher and start the game once. Confirm the selected version
   and one game process. Also check that profiles and settings remain available.

Repeat the same-version reinstall once. An older version should be selected only
as an explicit rollback, with its version checked before confirmation. Agree the
rollback and return versions with the maintainer before that test; an older
launcher may require the preview DMG to return to the RC.

## Report the result

Send the exact preview tag and architecture, which numbered check failed, what
you expected, what happened, and any visible error. For a close/relaunch problem,
include whether the earlier game process had exited before the new launch.
Do not send account login details. Keep logs available so the maintainer can ask
for the relevant time range rather than guessing from another session.

Damaged-file, interrupted-journal and forced-process-termination tests belong in
the maintainer's disposable fixtures. A player's ordinary installation does not
need to be deliberately damaged to qualify this preview.
