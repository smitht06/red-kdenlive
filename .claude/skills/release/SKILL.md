---
name: release
description: Cut an EditSyn release end to end. Offer a newer stable Kdenlive release first, pick the version (default the last editsyn-v tag + 0.0.1), write the release notes, bump EDITSYN_VERSION, then commit, push and tag through packaging/release/release.sh, track the CI run and check the GitHub release, the Homebrew cask and the apt repository. Asks the developer questions throughout and gets explicit final confirmation before anything leaves the machine. Use when asked to release, ship, cut or publish a version of EditSyn.
argument-hint: "[X.Y.Z | patch | minor | major]"
---

# Release

Ship one EditSyn version. **Nothing leaves the machine until the developer
confirms in step 9.** Up to then every step is local and reversible.

Ask questions with the AskUserQuestion tool: short questions, 2–4 concrete
options, recommended option first. If an answer is "Other", act on its text.
If the developer says stop at any point, stop and summarize what changed
locally.

Repo rules that apply here:
- History is kept: no squash, no rebase. The release commit holds only
  CMakeLists.txt (the version) and README.md (the notes), committed by
  `release.sh publish` by pathspec, never `git add -A`. Untracked files, such
  as the `crash logs/` folder, stay untracked.
- Commit messages follow the session's commit attribution rules.
- Secrets (certificates, API keys, GPG keys, tokens) are never committed or
  printed.
- Network commands (fetch, push, the GitHub API) run unsandboxed.
- EditSyn tags are `editsyn-vX.Y.Z`. The repository also holds KDE's own `v*`
  tags; never create, move or push one of those.

## 1. Preflight (no questions yet)

Run `packaging/release/release.sh check` with `run_in_background`, since it
builds and runs the whole test suite serially (several minutes), and wait for
the notification. It stops with the reason when:
- the branch isn't master;
- a tracked file has uncommitted changes. If the only ones are CMakeLists.txt
  and README.md holding an earlier, stopped run's bump and notes, ask whether
  to discard them (`git restore CMakeLists.txt README.md`) and start again.
  Otherwise list the files and stop;
- GitHub's master has commits local master lacks. Show its message. It says
  whether this is the one-time force push after the move onto stable Kdenlive
  (the developer runs that themselves) or a pull with `--no-rebase`. Ask before
  pulling;
- git can't authenticate to push (show its setup hint);
- the test suite fails. It prints the known failures (allowed, with their
  reasons from packaging/release/known-failing-tests.txt) and stops on any
  other failure, and on a listed test that now passes or no longer runs. Never
  release on red: show the failures and ask whether to fix them first. A listed
  test that passes is good news: take it off the list in a commit of its own,
  then run the check again.

## 2. Kdenlive updates

EditSyn follows stable Kdenlive releases only. Run
`python3 packaging/release/kdenlive_updates.py fetch`, then
`python3 packaging/release/kdenlive_updates.py pending`. It prints one line per
newer stable release, such as "Kdenlive 26.12.1 is out; EditSyn is on
26.12.0", with "(major)" for a new major version. With none, go on to step 3.

If GitHub has an open update pull request for that release (branch
`kdenlive-update/<line>`, see `gh pr list --head kdenlive-update/<line>`), say
so: merging it on GitHub with **Create a merge commit** keeps its CI result,
and local master then needs a pull before releasing.

For each pending release ask "Merge Kdenlive X first?" with:
- "Yes, merge it" (Recommended for a bugfix release of EditSyn's own line);
- "Not in this release".

Don't mark a major version as recommended: it brings a whole Kdenlive cycle,
which its update pull request and a pre-release should try first.

On yes, run `python3 packaging/release/kdenlive_updates.py merge vX.Y.Z`:
- **Exit 0:** the merge is committed ("Merge Kdenlive vX.Y.Z").
- **Exit 2:** the merge conflicts and is left in progress, with nothing
  committed. For each file it names:
  1. Show the conflict (`git diff <file>`).
  2. Propose a resolution and its reason. The rule: keep EditSyn's change, on
     top of Kdenlive's new code.
  3. Ask "Use this resolution for <file>?", and change nothing until the
     developer approves.

  Once every file is approved, write the resolutions, `git add` those files and
  commit the merge with `git commit --no-edit`, inside the Craft environment
  (`source ~/CraftRoot/craft/craftenv.sh`, then cd back), since the pre-commit
  hook needs git-clang-format. If the developer turns a resolution down and
  doesn't want another, run `git merge --abort` and ask whether to release
  without the update or stop.

After a merge, run `packaging/release/release.sh check` again, so the suite
runs on the merged tree. If the merged code fails a test, stop and ask: a
failure the merge brought needs a fix before any release.

## 3. Pre-release first?

Run `python3 packaging/release/kdenlive_updates.py needs-prerelease`. When it
exits 1, EditSyn carries a Kdenlive version that no EditSyn release has
carried yet (the very first release included). Show its message and ask "Make
a pre-release first?" with:
- "Yes, run /prerelease" (Recommended);
- "No, release anyway".

On yes, stop here and run the prerelease skill (Skill tool, `prerelease`).
Only an explicit "release anyway" continues.

## 4. Pick the version

- Default: `python3 packaging/release/release_tools.py next-version` (the
  last stable `editsyn-v` tag + 0.0.1, or `editsyn-v0.1.0` for the first).
- If `$ARGUMENTS` is `patch`, `minor` or `major`, run `next-version <part>`.
  If it's a version, use it. In both cases skip the question unless that
  version is already tagged or isn't newer than the last tag.
- Otherwise ask "Which version?" with:
  - the patch version (Recommended);
  - the minor version (`next-version minor`);
  - "Other" covers major or a custom version.
- If the release adds features (not just fixes), mention that a minor bump
  may fit better, but default to patch.

## 5. Review what goes in

Show what this release ships since the last stable tag (since the Kdenlive
base, `v$(python3 packaging/release/kdenlive_updates.py kdenlive-version)`, for
the first release): `git log --oneline <range>` and
`git diff --stat <range>`, grouped as source / tests / docs / packaging /
other, with a Kdenlive merge shown as one line. Only committed work ships.
Untracked and uncommitted files don't, so nothing needs parking.

## 6. Release notes

Run the release-notes skill with the version (Skill tool, `release-notes`,
args `X.Y.Z`). It reads the changes, asks its own questions, gets the notes
approved and writes them into the README's "Latest release" block. Keep the
approved notes for steps 9 and 12.

## 7. Bump the version

`python3 packaging/release/release_tools.py set-version X.Y.Z` (no prefix).
Check with `git diff CMakeLists.txt`: only the `set(EDITSYN_VERSION ...)` line
changes.

## 8. Commit message

Propose `release editsyn-vX.Y.Z: <a few words from the notes' headline items>`.
Ask "Commit message?" with "Use: <proposed>" (Recommended) and "Edit it" (they
type the new text).

## 9. Final confirmation

Show one summary:
- **Version:** `editsyn-vX.Y.Z` (previous `editsyn-vA.B.C`, or none).
- **Kdenlive:** the version it is based on
  (`python3 packaging/release/kdenlive_updates.py kdenlive-version`), and
  whether this release merged it.
- **Commit:** the message, and its files (`git status --short
  --untracked-files=no`: CMakeLists.txt and README.md only). The commits not on
  GitHub yet (`git log --oneline origin/master..HEAD`) are pushed as they are.
- **Release notes:** the approved notes.
- **What happens next:**
  1. Push master, then push the tag `editsyn-vX.Y.Z`.
  2. That starts CI: the Mac build takes up to ~2 h (build, then Apple
     notarizes the app and the DMG); Linux takes ~1 h.
  3. Then the GitHub release, then the apt repository and the Homebrew cask,
     so Homebrew and apt users get the update.

  A pushed tag can't be quietly taken back.

Then ask "Release editsyn-vX.Y.Z now?" with the options "Yes, release it" and
"No, stop here". Don't mark either as recommended. Only "Yes" continues. On
"No", stop: leave the version bump and notes in place and say how to resume
(run `/release` again, which offers to discard them and start over).

## 10. Publish

Run `packaging/release/release.sh publish X.Y.Z "<commit message>"`
unsandboxed. It checks the version, that only CMakeLists.txt and README.md
changed, divergence and push access, then commits those two files, pushes
master, tags `editsyn-vX.Y.Z` and pushes the tag.
- If the tool call is denied (Claude Code permissions or auto mode block
  publishing actions), don't retry it or work around it. Ask the developer to
  run it themselves by typing
  `! packaging/release/release.sh publish X.Y.Z "<commit message>"`, then go on
  with step 11 once it's done.
- If it fails, show its error, and fix the cause only with the developer's OK.
  If it failed after committing, resume with
  `packaging/release/release.sh publish X.Y.Z` (no message).

## 11. Track CI and verify

1. Start `python3 packaging/release/release_tools.py watch editsyn-vX.Y.Z`
   unsandboxed with `run_in_background`. It polls GitHub every 3 minutes,
   prints each job's state changes, and exits 0 on success, 1 on failure, or 3
   on timeout (after 4 hours). Tell the developer it's running and can take up
   to ~2 hours. Don't poll it yourself: you're notified when it exits.
2. **Success:** run `python3 packaging/release/release_tools.py verify X.Y.Z`.
   It checks the GitHub release assets (`editsyn-X.Y.Z-macos-arm64.dmg`,
   `editsyn-X.Y.Z-linux-x86_64.deb`), the Homebrew cask version and the apt
   index version. The cask (raw GitHub) and apt (Cloudflare Pages) can lag a
   few minutes. If only they lag, re-check in the background
   (`for i in 1 2 3 4 5; do python3 packaging/release/release_tools.py verify X.Y.Z && break; sleep 120; done`).
3. **Failure:** open the run URL it printed and name the failed jobs. Then
   follow "If a release tag fails" in dev-docs/releasing.md. Nothing was
   published, because the publish jobs need every build and smoke test to
   pass. **Re-run failed jobs** (never "Re-run all jobs") fixes a secret, the
   certificate or an Apple outage; a fix in the code or the workflow needs a new
   version. **Ask before** anything that rewrites a published tag
   (`git tag -f`, `git push -f`) or re-runs CI.

## 12. Wrap up

Report the version, the Kdenlive version, the commit, the CI result per job,
and where it landed: the GitHub release assets, the cask version and the apt
version. Paste the approved notes for the GitHub release page. Offer to set
them with `gh release edit editsyn-vX.Y.Z --notes-file <file>`, and ask first,
since that publishes them.
