# Release plan

**Status: proposed 2026-12-29; the owner has not decided yet.** How a version of MetOceanViewer v5
gets onto the GitHub release page with its packages. How the packages themselves are made is in
[packaging.md](packaging.md).

## 1. What exists

`.github/workflows/package.yml` already does most of it. A pushed tag `v*` builds, tests and
smoke-tests every package, then a draft GitHub Release is made that holds:

| File | For | State |
|---|---|---|
| `MetOceanViewer-<v>-macos-arm64.dmg` | macOS 14+, Apple Silicon | built by hand on a Mac; never on GitHub |
| `MetOceanViewer-<v>-windows-x64.exe`, `...-portable.zip` | Windows 10 22H2+ and 11 | never built on a real Windows |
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
| 6 | The packages are unsigned | §4 |
| 7 | v4 reads `mov_release_revision.txt`, not the Releases API | When 5.0.0 is published, decide whether v4 users are told through that file |

## 4. Signing

Unsigned packages work, but the systems warn: macOS blocks the first start until the user presses
Open Anyway in System Settings › Privacy & Security, and Windows shows a SmartScreen warning. The
signing steps are written and start to work when their secrets are set
([packaging.md, Secrets](packaging.md#secrets)).

| | Account | Cost (checked 2026-12-29) |
|---|---|---|
| macOS | Apple Developer Program | 99 USD a year |
| Windows | Azure Artifact Signing, Basic; open to individuals in the USA and Canada, and needs a paid Azure subscription | 9.99 USD a month |
| Linux | none | |

Apple's comes first: a signed and notarized DMG opens normally at once. The Windows signature
does not end the warning by itself: Microsoft gives a new publisher no instant trust, and says it
may take weeks and hundreds of installs. It does show who made the installer. Both services check
the applicant's identity, so neither should be left to the last week.

## 5. Cost of the builds

GitHub's standard runners are free for public repositories, and this one is public. The jobs use
standard runners only. How long a release takes is not measured: each job builds MapLibre from
source, and the Linux job builds a compiler as well. `macos-15` is retired on 2027-11-29, so the
job has to move to `macos-26` before then.

## 6. Order of work

1. Gaps 1, 2 and 4, with tests for the version rules. This needs no GitHub run.
2. Rebuild the AppImage here with the merged Phase 6 work.
3. With the owner's word: push `v5.0.0-beta.1`. Repair the macOS and Windows jobs until the draft is
   complete; the draft stays unpublished meanwhile.
4. The owner installs the DMG and the Windows installer from the draft, and publishes the beta or
   deletes it.
5. The owner opens the signing accounts and sets the secrets. A second beta proves the signing;
   then `MOV_REQUIRE_SIGNING=true`, so that no release goes out unsigned by mistake.
6. At 5.0.0: protect `v*` tags, make v5 the default branch, tag, test the draft, publish.

## 7. For the owner to decide

1. The tag first and a draft to publish (§2), or everything public without a last look.
2. Betas before 5.0.0, and whether others may see them.
3. The two signing accounts, and when. Recommended: Apple's before 5.0.0, Azure's if the Windows
   users ask for it.
