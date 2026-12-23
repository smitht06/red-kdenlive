---
name: prerelease
description: Cut an EditSyn release candidate (editsyn-vX.Y.ZrcN, default the next patch's rc after the last stable release), published as a GitHub pre-release only, so Homebrew and apt users stay on the last stable release. Offers a newer stable Kdenlive release first, writes rc release notes, bumps EDITSYN_VERSION, gets explicit final confirmation, runs packaging/release/release.sh, then tracks CI and checks the pre-release. Use when asked for a pre-release, release candidate, rc, beta or test build of EditSyn, and before a full release that brings a new Kdenlive version.
argument-hint: "[X.Y.ZrcN | patch | minor | major]"
---

# Pre-release (release candidate)

Ship one release candidate. **Nothing leaves the machine until the developer
confirms in step 9.** Up to then every step is local and reversible.

How an rc reaches people:
- **GitHub:** a *pre-release* with both packages. The repository's "Latest"
  stays on the last stable release. CI marks it because the tag contains `rc`.
- **Homebrew and apt:** untouched. They keep offering the last stable release,
  so only people who download the rc from its GitHub page get it.
- **Kdenlive:** an rc is where a new Kdenlive version gets tried. A full
  `/release` whose Kdenlive version no EditSyn release has carried yet asks for
  a pre-release first.

Ask questions with the AskUserQuestion tool: short questions, 2–4 concrete
options, recommended option first. If an answer is "Other", act on its text.
If the developer says stop at any point, stop and summarize what changed
locally.

Repo rules: the same as the release skill. History is kept (no squash, no
rebase). The release commit holds only CMakeLists.txt, committed by
`release.sh publish` by pathspec, never `git add -A`, so untracked files stay
untracked. Commit messages follow the session's commit attribution rules.
Secrets are never committed. Network commands run unsandboxed. Never create,
move or push one of KDE's own `v*` tags.

## 1. Preflight (no questions yet)

Run `packaging/release/release.sh check` with `run_in_background` (it builds
and runs the whole suite serially) and wait for the notification. Handle a
failure as step 1 of the release skill describes: an earlier run's leftover
bump and notes (offer to discard them), GitHub ahead of master, push access,
or the test suite (known failures are allowed; any other failure, or a listed
test that now passes, stops it). Never ship on red.

## 2. Kdenlive updates

Run `python3 packaging/release/kdenlive_updates.py fetch`, then
`python3 packaging/release/kdenlive_updates.py pending`, and offer each newer
stable Kdenlive release exactly as step 2 of the release skill does: "Merge
Kdenlive X first?", with "Yes, merge it" recommended for a bugfix release of
EditSyn's own line and nothing recommended for a major version. A pre-release
is the right place to try one, so say so for a major version.

On yes, run `python3 packaging/release/kdenlive_updates.py merge vX.Y.Z`.
- **Exit 0:** it's merged.
- **Exit 2:** for each conflicting file, show the conflict, propose a
  resolution (keep EditSyn's change on top of Kdenlive's new code) with its
  reason, and change nothing until the developer approves it. Then commit the
  merge with `git commit --no-edit` inside the Craft environment. If a
  resolution is turned down, `git merge --abort` and ask whether to go on
  without the update.

After a merge, run `packaging/release/release.sh check` again, so the suite
runs on the merged tree.

## 3. Pick the version

- Default: `python3 packaging/release/release_tools.py next-prerelease`: the
  last stable `editsyn-v` tag + 0.0.1 with `rc1`, or the next rc number if
  that version already has rcs (`editsyn-v0.1.1rc1`, then `rc2`, …). With no
  stable tag yet it's `editsyn-v0.1.0rc1`.
- An argument of `patch`, `minor` or `major` becomes
  `next-prerelease <part>`. A full `X.Y.ZrcN` is used as given, unless it's
  already tagged. Skip the question in both cases.
- Otherwise ask "Which release candidate?" with:
  - the patch rc (Recommended);
  - the minor rc (`next-prerelease minor`);
  - "Other" for major or a custom rc.
- If an rc for a *different* upcoming version already exists (for example
  `editsyn-v0.2.0rc1` while the default is `editsyn-v0.1.1rc1`), offer
  continuing that one (`editsyn-v0.2.0rc2`) as the first option instead.

## 4. Review what goes in

As step 5 of the release skill: `git log --oneline` and `git diff --stat`
since the last stable tag (or since the Kdenlive base for the first release),
grouped, with a Kdenlive merge as one line. Only committed work ships.

## 5. What should testers focus on?

Ask "Anything specific testers should try?" with:
- "No, just the release notes" (Recommended);
- "Yes", with what to test given in their own text.

Their answer becomes a `### Please test` section at the top of the notes. When
this rc brings a new Kdenlive version, suggest trying the editing features
EditSyn adds (Remove Silence, Edit by Text, Edit Sequence by Text) on it.

## 6. Release notes

Run the release-notes skill with the rc version (Skill tool, `release-notes`,
args `X.Y.ZrcN`). For an rc it covers everything since the last **stable**
release, gets the notes approved, and **doesn't touch the README**, which
keeps showing the latest stable release. Put the step 5 section first. Keep
the approved notes for steps 9 and 12.

## 7. Bump the version

`python3 packaging/release/release_tools.py set-version X.Y.ZrcN` (no prefix,
no dash). Check with `git diff CMakeLists.txt`.

## 8. Commit message

Propose `pre-release editsyn-vX.Y.ZrcN: <a few words from the notes>`. Ask
"Commit message?" with "Use: <proposed>" (Recommended) and "Edit it".

## 9. Final confirmation

Show one summary:
- **Version:** `editsyn-vX.Y.ZrcN` (last stable `editsyn-vA.B.C`, or none).
- **Kdenlive:** the version it is based on
  (`python3 packaging/release/kdenlive_updates.py kdenlive-version`), and
  whether this rc merged it.
- **Commit:** the message and its file (CMakeLists.txt). The commits not on
  GitHub yet (`git log --oneline origin/master..HEAD`) are pushed as they are.
- **Release notes:** the approved notes.
- **Who gets it:** a GitHub **pre-release** only (not "Latest"). Homebrew and
  apt stay on the last stable release, and the final `editsyn-vX.Y.Z` later
  reaches them.
- **What happens next:**
  1. Push master, then push the tag `editsyn-vX.Y.ZrcN`.
  2. CI builds both packages: the Mac build takes up to ~2 h (it signs the app
     and the DMG and waits for Apple to notarize both); Linux takes ~1 h.
  3. Then the GitHub pre-release.

  A pushed tag can't be quietly taken back.

Ask "Publish pre-release editsyn-vX.Y.ZrcN now?" with the options "Yes,
publish it" and "No, stop here", with neither marked as recommended. Only
"Yes" continues. On "No", leave the version bump in place and say how to
resume (`/prerelease` again).

## 10. Publish

Run `packaging/release/release.sh publish X.Y.ZrcN "<commit message>"`
unsandboxed. It tags `editsyn-vX.Y.ZrcN`.
- If the tool call is denied (permissions or auto mode), don't retry or work
  around it. Ask the developer to type
  `! packaging/release/release.sh publish X.Y.ZrcN "<commit message>"`, and go on
  with step 11 when it's done.
- If it fails, show the error and fix the cause only with the developer's OK.
  If it failed after committing, resume with
  `packaging/release/release.sh publish X.Y.ZrcN` (no message).

## 11. Track CI and verify

1. Start `python3 packaging/release/release_tools.py watch editsyn-vX.Y.ZrcN`
   unsandboxed with `run_in_background`. Tell the developer it's running (up
   to ~2 hours), and wait for the notification instead of polling.
2. **Success:** run `python3 packaging/release/release_tools.py verify X.Y.ZrcN`.
   For an rc it checks only the GitHub release: both assets are there and it
   is marked pre-release. The cask and apt are expected to stay on the last
   stable version.
3. **Failure:** name the failed jobs from the run URL, follow "If a release
   tag fails" in dev-docs/releasing.md, and **ask before** rewriting a
   published tag or re-running CI. A fix in the code or the workflow needs the
   next rc.

## 12. Wrap up

Report the version, the Kdenlive version, the commit, CI per job and the
pre-release page. Paste the approved notes for it, and offer
`gh release edit editsyn-vX.Y.ZrcN --notes-file <file>` (ask first: it
publishes them). Ask the developer to try both packages:
- the DMG `editsyn-X.Y.ZrcN-macos-arm64.dmg`, downloaded from the pre-release
  page in a browser and dragged to Applications. It should open without any
  warning;
- the .deb on Ubuntu or Debian: `sudo apt install ./editsyn-X.Y.ZrcN-linux-x86_64.deb`.

Then explain the next step:
- **Another rc:** run `/prerelease` again (it defaults to `rcN+1`).
- **Final release:** run `/release`. It defaults to the last stable tag +
  0.0.1, which is this rc's `X.Y.Z`, and no longer asks for a pre-release,
  since this rc carried the Kdenlive version.
