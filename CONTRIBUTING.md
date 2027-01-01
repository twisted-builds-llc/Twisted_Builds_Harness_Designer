# Contributing to Twisted Builds Harness Designer

Thank you for wanting to help. Bug reports, ideas, parts data, documentation, translations and
code are all welcome.

## The short version

1. For anything bigger than a small fix, [open an issue](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues)
   first, or comment on the one that exists, so we can agree on the approach before you spend
   time on it.
2. Fork the repository and start your branch from the current **work branch**, not from `main`.
3. Make one change per pull request, with tests.
4. Open the pull request **into the work branch**.

**The current work branch is `V0.1.4_work`.**

## Which branch to use

| Branch | What it is |
|---|---|
| `main` | The latest release, plus planning documents. Please don't open pull requests into it. |
| `V0.1.4_work` | The next version. All work starts here and is merged back here. |

When the version is ready, the maintainer merges the work branch into `main`, tags the release and
opens a work branch for the version after it. If your pull request is still open then, change its
base branch to the new one with **Edit** beside the pull request title.

GitHub offers `main` as the base when you open a pull request, so **change the base branch to
`V0.1.4_work`** before you create it. If you forget, you can fix it afterwards the same way.

## Reporting a bug or asking for a feature

Search the [issues](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues)
first, including closed ones. For a bug, please include:

- the program version and your operating system
- the steps that cause it, what you expected and what happened
- a screenshot, or a small `.tbh` file that shows it

Issues are public. Remove customer names, part numbers and anything else private from files and
screenshots first.

## Submitting a connector

No programming needed. Draw the device's plugs in the program (0.1.4 or later), select them and use
**Edit > Add Selection to Connector Library...**. Then open **Place > Connector Library...**, pick the
device, use **Save to File...**, and attach that file to the [Submit a connector](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/new?template=submit-a-connector.yml) form.

Say where the pinout comes from, with a link to the maker's document if there is one. Submissions are
checked before they ship, and go into the next version where possible.

## Picking something to work on

What is planned for the next version is in [docs/V0.1.4_PLAN.md](docs/V0.1.4_PLAN.md). If you want
to take on something from it, say so on its issue first so two people don't build the same thing.

These are fixed decisions, so a pull request that goes against them can't be merged
(details in [docs/REQUIREMENTS.md](docs/REQUIREMENTS.md)):

- **The program never uses the network.** No online lookups, accounts, telemetry or update checks.
- **No company name is built in.** Nothing the program prints or saves names a company unless the
  user typed it.
- **It runs on Linux, Windows and macOS.**
- **Harness files from older versions keep opening.**

## Setting up

You need Qt 6.8 or newer, CMake 3.21+, Ninja and a C++20 compiler. Notes for each operating system
are under [Building from source](README.md#building-from-source) in the readme. Releases are built
with Qt 6.8.3, so please don't use anything that needs a newer Qt.

Fork the repository on GitHub, then:

```sh
git clone https://github.com/<your-username>/Twisted_Builds_Harness_Designer.git
cd Twisted_Builds_Harness_Designer
git remote add upstream https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer.git
git fetch upstream
git switch -c my-change --no-track upstream/V0.1.4_work
```

Build and test:

```sh
cmake --preset debug -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<compiler>
cmake --build --preset debug
ctest --preset debug
```

To run one test program while you work, name it: `ctest --preset debug -R tst_layout`.

To pick up changes made to the work branch since you started:

```sh
git fetch upstream
git merge upstream/V0.1.4_work
```

## Finding your way around

| Folder | What is in it |
|---|---|
| `src/core` | The harness model, calculations, BOM and file reading/writing. No user interface. |
| `src/app` | The program itself: schematic, layout, BOM, printing, dialogs and undo commands. |
| `tests/core`, `tests/app` | Tests for each of those. |
| `resources/default-library` | The parts library that ships with the program. |
| `docs` | Plans, requirements and the file format. [docs/PROJECT_PLAN.md](docs/PROJECT_PLAN.md) explains the design. |
| `packaging` | Installers for each operating system. |

## Code rules

- C++20 and Qt 6, following Qt naming. Match the style of the code around your change.
- Start every new source file with `// SPDX-License-Identifier: GPL-3.0-or-later`
  (`#` instead of `//` in CMake, Python and shell files).
- `src/core` may use Qt Core only, never Qt Gui or Widgets.
- No raw `new`/`delete` except for objects owned by a Qt parent.
- Every edit a user can make to a harness must be undoable, through a `QUndoCommand`. See
  `src/app/commands`.
- Wrap all text the user sees in `tr()`, so it can be translated.
- Store lengths in millimeters. Show and read them with the functions in `src/app/ui/Format.h`.
- Please ask in an issue before adding a library or other dependency.

### Tests

- A bug fix needs a test that fails without the fix. A new feature needs tests for what it does.
- A calculation needs expected values worked out by hand, with the working shown in a comment.
- A new test file also needs a line in `tests/CMakeLists.txt`.

### Changes to the file format

If you change what is saved in a `.tbh` file, update [docs/file-format.md](docs/file-format.md) in
the same pull request. If older versions could not read the new file correctly, also raise
`schemaVersion` and add a migration so existing files still open. Please raise this in the issue
before you start.

### Parts library data

Wire diameters, sleeving sizes and connector parts must have a source, such as a manufacturer's
datasheet. Mark new entries `"approximate": true` and list the source in
[resources/default-library/README.md](resources/default-library/README.md). Leave out anything you
couldn't confirm.

### Translations

See [translations/README.md](translations/README.md) for adding a language.

## Opening the pull request

Before you open it:

- [ ] The base branch is the work branch, not `main`.
- [ ] The whole test suite passes on your computer.
- [ ] A change users will notice has a line in [CHANGELOG.md](CHANGELOG.md), under the next version.
      Add that heading at the top if it isn't there yet.
- [ ] No build files, private harness files or unrelated formatting changes are included.

In the description, say what changed and why, how you tested it and on which operating system, and
what you could not test. Add a screenshot if it changes how something looks.

Link the issue with `Refs #12`. Please don't write `Fixes #12` or `Closes #12`: GitHub would close
the issue when the work reaches `main`, even if part of it is still open. The maintainer closes
issues by hand.

The pull request is then built and tested on Linux, Windows and macOS. If it is your first one, a
maintainer may have to start that run. All three need to pass before it is merged. If one fails for
a reason that has nothing to do with your change, say so in a comment.

A maintainer reviews every pull request and may ask for changes. Push more commits to the same
branch and the pull request updates itself.

## License

The program is licensed under the [GNU General Public License v3.0 or later](LICENSE). By
contributing, you agree that your work is released under the same license, and you confirm that you
have the right to contribute it.
