# Contributing to OpenGroove

Thank you for helping. This page covers the few rules that matter most, then how the code and the documentation are written.

## Never commit game data

The repository holds structure, addresses, reconstructed logic and code, and barely anything taken from the game.
That means:
- **NO** disc images
- **NO** RAM dumps
- **NO** unpacked containers
- **NO** textures, sounds, meshes or movies
- **NO** `*.bin` payloads.

Avoid raw decompiler output and quotation of the game's content (text, tables of art or sound) in code, docs, commit messages or issues. Refer to data by file, offset and size instead. The one exception is the few screenshots the README shows, in `docs/images/`; do not add others without asking.

Additionally:
- Put everything extracted under `proprietary/`, which git ignores. The tools write there by default.
- Avoid dancer, stage or song names anywhere in the repository; instead, refer to the disc's dancer codes (FRIE, KAPO, HEAT, …). The engine reads the names from the disc or from a mod's data.
- `.github/scripts/check_redaction.sh` runs on every push and pull request; run it before you push. It also rejects personal absolute paths.
- Do not attach game files to issues or pull requests. Say where in the game they are.

## Issues and labels

- **Use the issue forms**: a bug report, an improvement, a compatibility report (how it runs on your system, working or not) or a research finding. Questions and early ideas go to Discussions.
- **Labels**: Category answers become `area: ...` labels (or `performance`, `memory`, `crash`, `regression`), the platform answer a `platform: ...` label. A pull request is labeled from the kinds ticked in its template and the files it changes (`.github/labeler.yml`). Labels are only ever added automatically, and maintainers adjust them.

## Branches

- `main` is the game: the engine with its software, OpenGL and Vulkan renderers, the menus, controllers, editions and languages, the Android and iOS ports, and the research behind them.
- Work happens on a short-lived branch off `main`, named for its kind: `feature/<name>` (new capability, functionality, …), `bugfix/<name>` (code is not in Rust, so it's not bug-free), or `platform/<name>` (a new platform, or one platform's own work).
Keep it up to date with `main`; it is merged and deleted when done.

## Documentation

`docs/` are split in two sets:
1. `docs/manual/` is the engine's documentation for people: how it is built, run, extended and modded, the architecture in detail, straight and technical.
2. `.claude/docs/` is the research record behind it, written for tools that read the repository as much as for people: how the game works and how the engine reproduces it, each fact with its data.
A document in `.claude/docs/` says what is known now:
	- Facts are stated plainly, with the evidence that lets a reader check them: addresses, byte layouts, values read from the binary, the test or tool that verifies them.
	- Something inferred rather than read or measured is marked "Inferred:" with its basis. Guesses do not go in the docs.
	- No history: no dates, no "this used to be", no record of who decided what, no to-do lists. When a fact changes, the document is rewritten to the new fact. The history is in git.
	- Organise by topic, not by the order things were found. Each document opens with a short paragraph saying what it covers, and `.claude/docs/README.md` lists every document.
	- Change the docs in the same pull request as the code or the finding that relies on them.

`tools/dev/check_doc_links.py` checks that every reference to a document, and every quoted heading (`.claude/docs/engine/MENUS.md "SAVES"`), still resolves.

## Code

- The engine is **C11** with **SDL3** and nothing else: no third-party library beyond the vendored Lua. *Ask* before adding a dependency.
Exceptions to the rule are for platform ports. For instance, a platform's own development kit (the Android SDK and NDK, AndroidX / Jetpack, Apple's frameworks) is part of a port, not necessarily a hard dependency.
- Read and write every file format and save through the little-endian accessors `rd16`, `rd32`, `wr16`, `wr32` (`engine/src/util/bust_a_groove.h`), never by casting a byte buffer.
- The original's behaviour is the default; anything else is a setting. Dancer- and stage-specific behaviour lives in the Lua content (`.claude/docs/engine/CONTENT.md`), not in C. Menus go through the one list component, extendable via Lua (`.claude/docs/engine/MENUS.md`).
- A port of the original's behaviour is checked against an oracle: the frozen battle RAM, the executable's own tables, a recording of the real game (`.claude/docs/engine/TESTING.md`).
- Tabs for indentation in C, Lua and shell; Python and YAML follow the file.
- Includes in five groups, each sorted alphabetically and one blank line from the next: the unit's own header, the C standard headers, other system headers, other libraries' (SDL3, Vulkan, Lua), the project's own. A conditional block sits at the end of its group; a macro that configures the headers after it comes first, with a comment. `tools/dev/c_includes.py --check` lists the files out of order.
- Comments explain the code: what it does and why. No narration, no dates.
- Build and test: `cd engine && make && make test-nodata` (the Vulkan headers are needed; `make VULKAN=0` builds without them). The full suite needs your own disc.

## Commits

```
<Title>

<Short description (optional, only for substantial changes)>

Changes:
- <summarized group of related changes>
```

One bullet per line, no hard wrapping. Bullets group related changes; they are not a list of files. Leave out the description for three bullets or fewer.

## License

By contributing you agree that your contribution is licensed under GPL-3.0-or-later, like the rest of the project.

## Releases

Maintainers publish a release by pushing an annotated tag: `git tag -a v0.1.0 -m "description"`, then `git push origin v0.1.0`. The tag's message becomes the release description, the commit titles since the previous tag become the changelog, and CI attaches the builds (`.github/workflows/release.yml`). A tag with a hyphen (`v0.1.0-rc1`) is a pre-release.
