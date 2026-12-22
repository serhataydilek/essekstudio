# Contributing to essekstudio

Thank you for helping. You don't need to write code: trying the app and reporting what happened is just as useful.

## Ways to help

- **Test a plugin.** Follow [the plugin checklist](docs/PLUGIN_TEST_CHECKLIST.md) and post the result with the "Plugin test result" form.
- **Report a bug** with the "Bug report" form.
- **Suggest an idea.** Tell us what you were trying to make and where the app stopped you.
- **Write code or documentation.** Issues marked [good first issue](https://github.com/serhataydilek/essekstudio/labels/good%20first%20issue) are the best start.

For anything bigger than a small fix, open an issue first so nobody's work is wasted. [The workplan](docs/PRODUCT_WORKPLAN.md) shows what comes next and what is left out of 1.0.

## Making a change

1. Fork the repository, then build it as described in the [README](README.md).
2. Create a branch for one change.
3. Add or update a test when behaviour changes.
4. Run the tests with `ctest --preset vs2022-debug --parallel 4`.
5. Open a pull request. Windows and Linux builds run on it automatically.

## Rules that protect the audio

A mistake here causes clicks, dropouts or lost work, so reviews are strict about it.

- Code on the audio thread must not allocate memory, take locks, read or write files, or log. See [REALTIME_RULES.md](docs/REALTIME_RULES.md).
- Live playback and export share the same mixing code. Change both together.
- `libs/essekstudio_core` must not depend on JUCE.
- A change to the project file needs a new schema version and a migration, so old projects still open. See [PROJECT_FORMAT.md](docs/PROJECT_FORMAT.md).
- Wrap text containing characters outside ASCII in `juce::String::fromUTF8(...)`. Otherwise it appears garbled.

## Sounds, images and other people's work

Only add material you made or that has a licence allowing anyone to share it. State the source and licence in the pull request, and update [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Licence of contributions

You keep the copyright to your work. By contributing, you agree to license it under the [GNU AGPL version 3](LICENSE), like the rest of the project.
