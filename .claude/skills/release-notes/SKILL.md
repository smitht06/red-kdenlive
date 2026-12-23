---
name: release-notes
description: Write user-facing release notes for an EditSyn version (default the next patch release, the last editsyn-v tag + 0.0.1) from the real changes, asking the developer clarifying questions along the way, then put them in the README's "Latest release" block. Use when asked for release notes, a changelog, "what's in X.Y.Z", or to update the README's latest release section. Also run by the /release and /prerelease skills.
argument-hint: "[X.Y.Z | X.Y.ZrcN]"
---

# Release notes

Produce release notes for one EditSyn release, and keep the README's "Latest
release" block on the most recent stable release. Ask the developer questions
with the AskUserQuestion tool as you go (steps 1, 3 and 4). Keep each question
short and give 2–4 concrete options with the recommended one first.

## 1. Pick the version and range

- EditSyn's tags are `editsyn-vX.Y.Z` and `editsyn-vX.Y.ZrcN`. The repository
  also holds KDE's own `v*` tags: ignore them when looking for EditSyn's last
  release (`git tag --list 'editsyn-v*' --sort=-v:refname`).
- Default target: **last stable release + 0.0.1**
  (`python3 packaging/release/release_tools.py next-version`). It's an upcoming
  release, so the range is the last stable tag → HEAD. Only committed work
  ships, because the release commit adds nothing but the version and the
  notes.
- **The first release** has no EditSyn tag. Its range starts at the stable
  Kdenlive release EditSyn is built on:
  `v$(python3 packaging/release/kdenlive_updates.py kdenlive-version)` → HEAD,
  that is, everything EditSyn added to Kdenlive.
- If `$ARGUMENTS` names a version, use it and don't ask. If that version is
  already tagged, the range is the tag before it → its tag. The /release and
  /prerelease skills always pass the version.
- If no version was given, ask which release to write notes for:
  - the default (Recommended);
  - the latest existing tag, to redo its notes;
  - "Other" covers minor and major bumps.
- **Release candidates** (`X.Y.ZrcN`, from /prerelease): the range starts at
  the last **stable** tag, so each rc's notes cover everything since the last
  stable release, not since the previous rc.
- Date: the tag's commit date (`git log -1 --format=%cs editsyn-vX.Y.Z`) for a
  tagged release, today for an upcoming one.

## 2. Find out what actually changed

1. `git log --oneline --no-merges <range>` and `git diff --stat <range>` give
   the shape. EditSyn's commit messages are conventional
   (`feat(textedit): …`, `fix(...)`) and describe each change.
2. Read the real diff of `src/` for anything the messages leave unclear, and
   the tests: their names (many carry scenario IDs) and their assertions state
   the intended behaviour.
3. **Kdenlive merges** ("Merge Kdenlive vX.Y.Z") bring Kdenlive's own changes.
   Don't list Kdenlive's commits. Give them one item that names the Kdenlive
   version and links its announcement
   (`https://kde.org/announcements/gear/X.Y.Z/`).

Skip anything that isn't user-visible on its own: version bumps, test-only
changes, CI and packaging plumbing, developer scripts and skills. Mention a
packaging change only if users will notice it (a new install step, a changed
minimum macOS or Ubuntu).

## 3. Ask about anything unclear

Before writing, ask about anything the changes can't settle. For example:
- Is a change user-facing, or internal or experimental?
- Is something half-finished and shouldn't be announced yet?
- Does a change need an "Action needed" step?

Don't ask about what the diff already makes clear. Don't ask more than two or
three questions in one round. If nothing is unclear, skip this step.

## 4. Write the notes and get them approved

Write for the people editing videos with EditSyn, not for developers. Use
plain words: name features as they appear in the app ("Sequence › Edit
Sequence by Text", "the Speech Editor"), not class names or file paths.

Format: Markdown with **no top-level heading** (the README block adds the
version heading). Use these sections in this order, dropping empty ones:
- `### Action needed`: one-time steps users must take. Always first when
  present.
- `### New`: features.
- `### Improved`: visible changes to existing features.
- `### Fixed`: bugs users could hit, described by the symptom, with the fix in
  a few words.
- `### Kdenlive`: the Kdenlive version this release is based on, when it
  changed.

Make each item one bullet, one or two sentences. Lead with a **bold**
two-to-four-word name. Don't add marketing language, emoji or credit lines.

Show the full draft in your message, then ask "Use these release notes?" with
the options "Yes, use them" (Recommended) and "Change something" (their text
says what). Revise and ask again until they approve. **Don't touch the README
before approval.**

## 5. Update the README

**Skip this step for a release candidate.** The README's "Latest release"
block always shows the latest *stable* release. Go straight to step 6.

1. Write the approved notes to a scratch file (your scratchpad directory, not
   the repository).
2. Run `python3 packaging/release/release_tools.py set-notes X.Y.Z <notes-file>`.
   It replaces what is between `<!-- latest-release:start -->` and
   `<!-- latest-release:end -->` with a `### vX.Y.Z` heading and the notes.
3. Run `git diff README.md` to confirm that only the block changed.

## 6. Report

Paste the notes, ready to copy into the GitHub release page. Say whether the
version is released or upcoming. Don't run `gh release edit` or push, because
that publishes the notes, and don't commit: the /release skill
(`release.sh publish`) or the developer does that.
