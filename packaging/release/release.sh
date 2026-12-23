#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
#
# The two steps of /release and /prerelease that touch git. Ported from red-chattersyn's
# scripts/release.sh, without its squash and its `git add -A`: EditSyn keeps its history, and
# the release commit holds only the version bump and the README notes.
#
#   release.sh check
#       Every check that must pass before anything is committed: on master, no uncommitted
#       changes to tracked files, GitHub's master already in local master, push access, and the
#       test suite (EDITSYN_RELEASE_SUITE, default packaging/release/run_suite.py).
#
#   release.sh publish X.Y.Z[rcN] ["commit message"]
#       Commit CMakeLists.txt and README.md (nothing else, untracked files stay untracked), push
#       master, then tag editsyn-vX.Y.Z and push the tag, which starts the release workflow.
#       Run with no message on a clean tree whose HEAD is ahead of origin/master to resume a
#       run that committed but failed to push.
#
# git never falls back to a username/password prompt (GitHub rejects passwords for git).
set -euo pipefail

export GIT_TERMINAL_PROMPT=0
root="$(git rev-parse --show-toplevel)"
cd "$root"
python="${PYTHON:-python3}"
craftenv="${EDITSYN_CRAFTENV:-$HOME/CraftRoot/craft/craftenv.sh}"
tag_prefix="editsyn-v"
repo_url="https://github.com/smitht06/red-kdenlive.git"

usage() {
    echo "usage: $0 check" >&2
    echo "       $0 publish X.Y.Z[rcN] [\"commit message\"]" >&2
    exit 2
}

on_master() {
    local branch
    branch="$(git branch --show-current)"
    if [ "$branch" != "master" ]; then
        echo "error: not on master (current: ${branch:-detached}): release from master" >&2
        exit 1
    fi
}

fetch_origin() {
    if ! git fetch -q origin master; then
        echo "error: could not fetch origin/master: check the network and the remote URL" >&2
        exit 1
    fi
    if ! git merge-base --is-ancestor origin/master HEAD; then
        echo "error: origin/master has commits that local master does not." >&2
        if git rev-parse -q --verify refs/heads/backup/dev-base/master >/dev/null &&
            git merge-base --is-ancestor origin/master backup/dev-base/master; then
            echo "       GitHub still has master on Kdenlive's development branch, from before the move" >&2
            echo "       onto stable Kdenlive. Force-push it once (dev-docs/releasing.md):" >&2
            echo "         git push --force-with-lease origin master" >&2
        else
            echo "       (for example a file edited on github.com). Integrate them first, then re-run:" >&2
            echo "         git pull --no-rebase origin master" >&2
            echo "       (merge, not rebase: released tags point at the local commits)" >&2
        fi
        exit 1
    fi
}

can_push() {
    if ! git push -q --dry-run origin HEAD:refs/heads/master 2>/dev/null; then
        echo "error: git cannot authenticate to push to $(git remote get-url origin)" >&2
        echo "       GitHub does not accept passwords for git. One-time setup, either:" >&2
        echo "         SSH:  ssh-keygen -t ed25519, add ~/.ssh/id_ed25519.pub at" >&2
        echo "               github.com/settings/keys, then" >&2
        echo "               git remote set-url origin git@github.com:smitht06/red-kdenlive.git" >&2
        echo "         gh:   install the GitHub CLI, then gh auth login && gh auth setup-git" >&2
        echo "       (origin should be ${repo_url} or its SSH form)" >&2
        exit 1
    fi
}

check() {
    on_master
    local dirty
    dirty="$(git status --porcelain --untracked-files=no)"
    if [ -n "$dirty" ]; then
        echo "error: uncommitted changes to tracked files; commit or restore them first:" >&2
        echo "$dirty" >&2
        exit 1
    fi
    fetch_origin
    can_push
    echo "running the test suite: ${EDITSYN_RELEASE_SUITE:-$python packaging/release/run_suite.py}"
    if ! eval "${EDITSYN_RELEASE_SUITE:-$python packaging/release/run_suite.py}"; then
        echo "error: the test suite failed: nothing was committed or tagged" >&2
        exit 1
    fi
    echo "release checks passed"
}

publish() {
    local version="$1" message="${2:-}"
    local tag="${tag_prefix}${version}"
    on_master

    local current
    current="$("$python" packaging/release/release_tools.py current-version)"
    if [ "$current" != "$version" ]; then
        echo "error: CMakeLists.txt has EDITSYN_VERSION ${current}, not ${version}:" >&2
        echo "       run packaging/release/release_tools.py set-version ${version} first" >&2
        exit 1
    fi

    # Only the version bump and the notes may be in the release commit.
    local others
    others="$(git status --porcelain --untracked-files=no | grep -vE '^.. (CMakeLists\.txt|README\.md)$' || true)"
    if [ -n "$others" ]; then
        echo "error: these tracked files changed besides CMakeLists.txt and README.md;" >&2
        echo "       commit or restore them before releasing:" >&2
        echo "$others" >&2
        exit 1
    fi
    local dirty
    dirty="$(git status --porcelain --untracked-files=no)"

    fetch_origin
    if [ -z "$dirty" ] && [ "$(git rev-parse HEAD)" = "$(git rev-parse origin/master)" ]; then
        echo "error: nothing to release (clean tree, HEAD already on origin/master)" >&2
        exit 1
    fi
    can_push

    local tag_commit
    tag_commit="$(git rev-parse -q --verify "refs/tags/${tag}^{commit}" 2>/dev/null || true)"
    if [ -n "$tag_commit" ] && { [ -n "$dirty" ] || [ "$tag_commit" != "$(git rev-parse HEAD)" ]; }; then
        echo "error: tag ${tag} already exists: pick the next version" >&2
        exit 1
    fi

    if [ -n "$dirty" ]; then
        if [ -z "$message" ]; then
            echo "error: give the commit message: $0 publish ${version} \"release ${tag}: ...\"" >&2
            exit 2
        fi
        # The pre-commit hook needs git-clang-format, which Craft's environment provides.
        # The environment script changes directory, so come back before committing.
        (
            # craftenv.sh reads variables that may be unset and doesn't expect -e or pipefail,
            # so it runs without them. Only its chatter is dropped: its errors, and the hook's,
            # still show.
            if [ -f "$craftenv" ]; then
                set +eu +o pipefail
                # shellcheck disable=SC1090
                source "$craftenv" >/dev/null
                set -eu -o pipefail
            fi
            cd "$root"
            git commit -q -m "$message" -- CMakeLists.txt README.md
        )
    else
        echo "resuming: releasing existing commit $(git rev-parse --short HEAD) as ${tag}"
    fi

    git push -q origin HEAD:refs/heads/master
    [ -n "$tag_commit" ] || git tag "$tag"
    git push -q origin "refs/tags/${tag}"
    echo "Released ${tag} at $(git rev-parse --short HEAD)"
}

case "${1:-}" in
    check)
        [ "$#" -eq 1 ] || usage
        check
        ;;
    publish)
        [ "$#" -ge 2 ] && [ "$#" -le 3 ] || usage
        publish "$2" "${3:-}"
        ;;
    *)
        usage
        ;;
esac
