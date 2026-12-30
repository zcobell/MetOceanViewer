# Release plan

**Status: proposed 2026-12-29. Decided so far: no signing (plan §6, decision 165).** How a version of MetOceanViewer v5
gets onto the GitHub release page with its packages. How the packages themselves are made is in
[packaging.md](packaging.md).

## 1. What exists

`.github/workflows/package.yml` already does most of it. A pushed tag `v*` builds, tests and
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

1. Set `project(VERSION)`, finish the release notes, and merge.
2. Push the tag: `git tag v5.0.0 && git push origin v5.0.0`.
3. GitHub builds the packages from pinned sources, with no caches. If any platform fails, no
   release appears.
4. A **draft** release appears with every file and generated notes. Only maintainers see it.
5. The owner installs from the draft, edits the notes, and presses Publish.

The tag comes first, and not a release made on the GitHub page, because a published release is
seen at once: by visitors and by the application's update check. It would be without files for as long
as the builds take.

## 3. What is missing

| # | Gap | Change |
|---|---|---|
| 1 | The tag must equal `project(VERSION)`, so no beta can be released | Accept `v5.0.0-beta.1`: the suffix goes into the application's version, the file names and the update check's comparison, and the release is marked as a pre-release. The update check asks for GitHub's latest release, which is never a pre-release |
| 2 | A release published on the GitHub page first makes the workflow fail at its last step | Add the files to a published release that has none. One that has files stays untouched |
| 3 | A manual run needs the workflow on the default branch, and `master` has only v4 | The first run is a beta tag, which needs nothing on `master` |
| 4 | The weekly run, the pull request runs and `live-api.yml`'s nightly run would start once v5 is the default branch | Take out those triggers until the owner turns CI on. Tags and manual runs stay |
| 5 | The macOS and Windows jobs have never run | Repair what the first beta finds. Windows needs the most: the Qt layers have never been compiled with MSVC, nor the netCDF tests run on a real Windows |
| 6 | The packages stay unsigned (decision 165) | Tell users how to open them the first time (§4) |
| 7 | v4 reads `mov_release_revision.txt`, not the Releases API | When 5.0.0 is published, decide whether v4 users are told through that file |

## 4. No signing

The owner does not open signing accounts (decision 165), so the systems warn once per download:

- **macOS** blocks the first start. The user opens the application once, then presses Open Anyway
  in System Settings › Privacy & Security, within about an hour. The application is still signed
  ad hoc, without an account, because Apple Silicon runs nothing without a signature.
- **Windows** shows a SmartScreen warning: More info, then Run anyway. Where Windows 11's Smart App
  Control is on, it may block the application with no way around; to be tested with the beta.
- **Linux** shows nothing; the AppImage has to be made executable.

The release notes, the README and the DMG's window say this in two lines, and name
`SHA256SUMS.txt` and `gh attestation verify`, with which a download can be checked. To test in the
first beta: whether macOS asks again for the keychain, where the map service's token is, after
every update of an application without a lasting signature.

The workflow's signing steps skip themselves without secrets. They stay as they are, unused.

## 5. Cost of the builds

GitHub's standard runners are free for public repositories, and this one is public. The jobs use
standard runners only. How long a release takes is not measured: each job builds MapLibre from
source, and the Linux job builds a compiler as well. `macos-15` is retired on 2027-11-29, so the
job has to move to `macos-26` before then.

## 6. Order of work

1. Gaps 1, 2, 4 and 6, with tests for the version rules. This needs no GitHub run.
2. Rebuild the AppImage here with the merged Phase 6 work.
3. With the owner's word: push `v5.0.0-beta.1`. Repair the macOS and Windows jobs until the draft is
   complete; the draft stays unpublished meanwhile.
4. The owner installs the DMG and the Windows installer from the draft, and publishes the beta or
   deletes it.
5. Clean the branch and merge it into `master` (§7).
6. At 5.0.0: protect `v*` tags, tag, test the draft, publish.

## 7. Before the merge into `master` (owner, 2026-12-29)

`master` gets a short history of logical commits, without the working documents and without
decisions made and undone. On 2026-12-29 `v5` is 1,237 commits ahead of it, 353 of them merges.

1. Wait until every open branch is merged and the owner has tested the application.
2. **Documents.** Move the working documents out of the repository, with a private copy for the
   owner. About 950 files of code, tests and scripts cite them, or a numbered decision, in about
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
5. Merge the new branch into `master` without squashing it further.

From now on, comments in new code give their reason and cite no document or decision number, so
that step 2 does not grow.

## 8. For the owner to decide

1. The tag first and a draft to publish (§2), or everything public without a last look.
2. Betas before 5.0.0, and whether others may see them.
3. Which documents stay. Recommended: those a user or a contributor needs (the command line, the file
   formats and their schemas, building, packaging, adding a network), shortened; every plan,
   design, research note and decision goes, with `CLAUDE.md` and `.claude/`.
