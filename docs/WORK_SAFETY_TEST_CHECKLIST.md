# Work safety test checklist (Windows)

Automated tests cover the storage code. These steps cover the Windows dialogs and a real crash, which they cannot. It takes about 15 minutes. Use a test project, not real work.

1. **Close with changes.** Add a pattern and close the window. Try Cancel (stays open), then Save, and type a name with a space in it. The folder `<name>.essekstudio` exists.
2. **Save again under the same name.** Start the app, add a pattern, save with the name from step 1. It asks before replacing. The old project is under **Project... > Earlier versions**.
3. **Crash.** Add a pattern, wait 35 seconds, add another. End `essekstudio_app.exe` in Task Manager. Start the app: it offers your work. Recover it. At most the last 30 seconds are missing.
4. **Two windows.** Start the app twice and change something in the first. The second does not offer the first one's work.
5. **Move.** Import a WAV, save and close. Rename the original WAV, then move the project folder to another drive or computer. Open it there: no missing samples.
6. **Locate.** In a test project, rename a file inside `samples`. Open the project, choose Locate and pick the renamed file. It plays.
7. **Plugins.** With a VST3 synth playing, change its settings and let the song play for a minute. There are no gaps every 30 seconds. Stop, wait 35 seconds, end the app in Task Manager and recover: the settings are there.
8. **Sign out.** With unsaved changes, sign out of Windows. The work is either asked about or offered at the next start.

Write down the Windows version, the date and any step that failed, and open an issue for each failure.
