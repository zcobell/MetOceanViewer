# Release plan

**Status: proposed 2026-12-29. Decided so far: no signing (plan §6, decision 165). Step 1 of §6 is
done. Development builds run on GitHub since 2026-12-30. A public test version, 5.0.0-alpha.1, comes
before 5.0.0 (owner, 2027-01-02).** How a version of MetOceanViewer v5
gets onto the GitHub release page with its packages. How the packages themselves are made is in
[packaging.md](packaging.md).

## 1. What exists

`.github/workflows/package.yml` does it. A pushed tag `v5.0.0` or `v5.0.0-beta.1` builds, tests and
smoke-tests every package, then a draft GitHub Release is made that holds:

| File | For | State |
|---|---|---|
| `MetOceanViewer-<v>-macos-arm64.dmg` | macOS 14+, Apple Silicon | built by hand on a Mac; never on GitHub |
| `MetOceanViewer-<v>-windows-x64.exe`, an installer that needs no administrator (decision 166) | Windows 10 22H2+ and 11 | never built on a real Windows |
| `MetOceanViewer-<v>-linux-x86_64.AppImage` | Linux with glibc 2.35+ | built, and tested on Ubuntu 22.04, 24.04 and Fedora; not since Phase 6 began |
| `...-sources.tar.xz`, `...ubuntu-sources.md` | the GPL's corresponding source | script written |
| `SHA256SUMS.txt` | checking a download | written by the workflow |

Linux is one AppImage for all distributions, not a package for each. It is the most tested of the
three.

## 2. What a release looks like

1. Set `project(VERSION)` and merge. A beta needs no change: its suffix is in the tag only.
2. Push the tag: `git tag v5.0.0 && git push origin v5.0.0`, or `v5.0.0-beta.1`. A tag that is not
   `project(VERSION)`, with or without `-alpha.<n>`, `-beta.<n>` or `-rc.<n>`, stops the workflow
   before it builds. While the release is a draft the tag may move to a repair, and its new run
   replaces the draft's files. A repair of a published beta takes the next number.
3. GitHub builds the packages from pinned sources, with no caches. If any platform fails, no
   release appears.
4. A **draft** release appears with every file. Its notes begin with how to open the unsigned
   packages, then come GitHub's generated ones. A beta's is marked as a pre-release. Only
   maintainers see it.
5. The owner installs from the draft, edits the notes, and presses Publish.

The tag comes first, and not a release made on the GitHub page, because a published release is
seen at once: by visitors and by the application's update check. It would be without files for as long
as the builds take.

Before any tag there are **development builds**: a push to the branch `package-test` builds, tests and
smoke-tests the same three packages, named `5.0.0-dev+<commit>`, and keeps them for 14 days as
artifacts of the workflow run. No tag, no release page, no signing. Only a tag makes a release,
and the build of a tag fails if it would be named `dev`.

## 3. What was missing, and what still is

| # | Gap | State |
|---|---|---|
| 1 | The tag had to equal `project(VERSION)`, so no beta could be released | Done. The suffix is in the application's version, the file names and the update check's order ([packaging.md](packaging.md#version)). The update check asks for GitHub's latest release, which is never a pre-release: someone on a beta is told of 5.0.0, not of the next beta |
| 2 | A release published on the GitHub page first made the workflow fail at its last step | Done (`tools/release.py`). A published release without files gets them; one that has files stays untouched |
| 3 | A manual run needs the workflow on the default branch, and `master` has only v4 | Done: a push to `package-test` does what a manual run does, and needs nothing on `master` |
| 4 | The weekly run, the pull request runs and `live-api.yml`'s nightly run would have started once v5 is the default branch | Done: those triggers are out until the owner turns CI on. Tags, manual runs and pushes to `package-test` stay |
| 5 | The macOS and Windows jobs have never run | Open. Repair what the first development build finds. Windows needs the most: the Qt layers have never been compiled with MSVC, nor the netCDF tests run on a real Windows |
| 6 | The packages stay unsigned (decision 165), and users have to know how to open them the first time | Done in the release notes and the README, from one text, and in the DMG's window (§4) |
| 7 | v4 reads `mov_release_revision.txt`, not the Releases API | When 5.0.0 is published, decide whether v4 users are told through that file |

## 4. No signing

The owner does not open signing accounts (decision 165), so the systems warn once per download:

- **macOS** blocks the first start. The user opens the application once, then presses Open Anyway
  in System Settings › Privacy & Security, within about an hour. The application is still signed
  ad hoc, without an account, because Apple Silicon runs nothing without a signature.
- **Windows** shows a SmartScreen warning: More info, then Run anyway. Where Windows 11's Smart App
  Control is on, it may block the application with no way around; to be tested with a development build.
- **Linux** shows nothing; the AppImage has to be made executable.

The release notes and the README say this (`packaging/first-start.md`), and name `SHA256SUMS.txt` and
`gh attestation verify`, with which a download can be checked. The DMG's window says it for macOS
(decision 170). To test with two development builds: whether macOS asks again for the keychain, where the map service's token is, after
every update of an application without a lasting signature.

The workflow's signing steps skip themselves without secrets. They stay as they are, unused.

## 5. Cost of the builds

GitHub's standard runners are free for public repositories, and this one is public. The jobs use
standard runners only. How long a release takes is not measured: each job builds MapLibre from
source, and the Linux job builds a compiler as well. `macos-15` is retired on 2027-11-29, so the
job has to move to `macos-26` before then.

## 6. Order of work

1. Done: gaps 1, 2, 4 and 6, with tests for the version rules. This needed no GitHub run.
2. Rebuild the AppImage here with the merged Phase 6 work.
3. A development build: push `v5` to `package-test`. Repair the macOS and Windows jobs until all three
   packages are there; each repair is another push.
4. The owner installs the DMG and the Windows installer from the run's artifacts.
5. The gauge networks, then the last review of everything together and its fixes.
6. Clean the branch (§7, steps 1 to 4) and push it as `main` (§7, step 5). `master` stays the default
   branch until step 8, so that the project's page shows v4 while that is the release.
7. With the owner's word, the tag `v5.0.0-alpha.1` on `main`: the first run of the
   release's own jobs. A tag on `v5` would keep the old history on GitHub for good, and its source
   archive would hold the working documents. The owner publishes the draft or deletes it. A repair is
   `alpha.2`; someone on an alpha is told of 5.0.0, but not of the next alpha.
8. Just before 5.0.0, `main` becomes the default branch, and `ci.yml` runs again: for pull requests, and
   for pushes to `main`, whose runs the README's badges show.
9. At 5.0.0: protect `v*` tags, tag, test the draft, publish.

## 7. Before the move to `main` (owner, 2026-12-29 and 2027-01-02)

The default branch of v5 is `main`, and no longer `master`. It gets a short history of logical
commits, without the working documents and without decisions made and undone. On 2026-12-29 `v5` is
1,237 commits ahead of `master`, 353 of them merges.

1. Wait until every open branch is merged and the owner has tested the application.
2. **Documents.** What a user or a contributor needs stays, shortened: the command line, the file
   formats and their schemas, building, packaging, adding a network, and the README (decision 168).
   Every plan, design, research note and decision goes, with `CLAUDE.md` and `.claude/`, and with a
   private copy for the owner. About 950 files of code, tests and scripts cite them, or a numbered decision, in about
   2,200 lines. Each such comment gives its reason in its own words or goes. Some
   tests read the JSON schemas and the worked examples of the format pages, so whatever goes takes its
   test along or moves the file beside the test.
3. **History.** Make a new branch from `master` and build it up in some 15 to 25 commits: tooling,
   core, I/O, fetching, providers, command line, view, application, user interface, packaging,
   removal of v4. The last commit's files must equal those of the cleaned `v5` exactly
   (`git diff` empty), and its whole test suite passes. Each commit configures and builds.
4. Keep the old history as a bundle outside GitHub, and compare once more before anything on GitHub
   is replaced or deleted. That step needs the owner's word. GitHub may still show an old
   commit to someone who has its hash.
5. Write the README (below), then push the new branch as
   `main`. The push and the change of the default branch each need the owner's word.
6. **`master` stays, as v4's branch, and is not renamed.** Every installed v4 reads
   `mov_release_revision.txt` from `raw.githubusercontent.com/zcobell/MetOceanViewer/master/` for its
   update check, and GitHub does not redirect raw addresses of a renamed branch. To tell v4's users of
   v5, that file on `master` names 5.0.0 and its page; the owner decides whether.

**The README** (owner, 2027-01-02) is written anew for v5 before `main` is pushed, when the networks are
in, and checked again before 5.0.0. It holds: what the program does, in two sentences; the
screenshots below; download and the first start (the text of `packaging/first-start.md`); what it reads and which
networks, by region; the command line; building, in short; where the rest is documented; credits and
the data's terms; license; where v4 is. Everything of v4 goes: its text, its pictures, the Travis and Codacy
badges. Every address in it is opened once. GitHub's description, topics and home page are part of it.

| Badge | Shows | Needs |
|---|---|---|
| CI | `ci.yml` on `main` | CI running again (at 5.0.0, §6 step 8) |
| Coverage | Codecov, `main` | the same, and the owner's Codecov account |
| Release | the newest release; with pre-releases until 5.0.0 | a v5 release |
| License | GPL-3.0-or-later | nothing |
| Platforms | macOS, Windows, Linux | nothing |

A badge goes in once what it shows is there, so none reads "unknown" or shows v4.

Its screenshots (owner, 2027-01-02) are of the finished application with real data, light and dark,
each with a description for screen readers and the map's credits in view:

1. The main window: the map with gauges of several networks, the Data panel and a chart of observation
   and prediction. First in the README, in the light or dark that the reader's GitHub uses.
2. Compare: a model run against a gauge, with its statistics.
3. High-water marks: the map and the scatter plot.
4. A region outside the US, such as Norway or Germany.

The model run and the marks in them are ones the owner may show. The files are in `docs/images/`, under
300 KB each, and one command makes them all, so that a later release can renew them.

From now on, comments in new code give their reason and cite no document or decision number, so
that step 2 does not grow.

## 8. For the owner to decide

1. The tag first and a draft to publish (§2), or everything public without a last look.
2. Decided (2027-01-02): a public test version before 5.0.0, named 5.0.0-alpha.1.
3. Decided (decision 170) and done: the DMG's window says how to open the application the first time.
4. Decided (2027-01-02): CI runs again for pull requests from 5.0.0 on `main` on; until then it stays paused.
5. Decided (2027-01-02): the name stays MetOceanViewer.
