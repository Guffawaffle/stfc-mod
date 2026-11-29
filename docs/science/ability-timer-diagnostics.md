# Ability timer diagnostic build

This temporary build records the game's timer data and display state while you reproduce missing ship-ability timers. It uses the regular 2.3 core with a passive recorder. It does not activate abilities, replace timers, repair the display, or upload the recording.

1. Fully quit the game and install the supplied diagnostic package using your usual mod installation method. Launch with your existing settings. No new setting is required.
2. Use an affected ability, such as Titan or Relativity. Leave the ship selected for about ten seconds. Check the ability button and ship card, then its label in system view. Select another ship and return to the affected ship once.
3. Note the ship, ability, approximate activation time, and which timers were missing. Take a screenshot if convenient. Wait five seconds after the last observation, then quit the game.
4. Send Guff the `ability-timers` folder and the current `community_patch.log`. The log prints the exact capture folder on a line beginning `[AbilityTimerScience]`.

Normal capture locations:

- Windows: `<game folder>/science/ability-timers/`
- Mac: `~/Library/Preferences/com.stfcmod.startrekpatch/science/ability-timers/`

Named profiles and custom mod-data directories use their corresponding `science/ability-timers/` folder. Include the complete folder with `manifest.json` and `events-*.jsonl` files. The recorder starts automatically, runs for at most 45 minutes per launch, and retains at most 16 MiB. Reproduce the issue soon after launching so the useful observations are captured before that limit.

The selected ship is sampled once per second; its system-label state is sampled every five seconds. The recording distinguishes unavailable observations from zero/false, and includes internal fleet/ability IDs, timer text, game time, and visibility flags. It does not dump network responses or chat.

Return to your regular release package after testing. This diagnostic build is for gathering evidence; it does not yet fix the missing timer.
