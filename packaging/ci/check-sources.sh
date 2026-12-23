#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
# Before a CI build: can this runner reach what the Craft build downloads? KDE's own servers
# (invent.kde.org and its image registry) refuse GitHub's runners, so the build takes KDE's
# git repositories from KDE's GitHub mirror. KDE's prebuilt packages (files.kde.org) have no
# mirror. Fails, naming the server, when a required source refuses; the rest is reported.
#
#   packaging/ci/check-sources.sh
set -uo pipefail

required=(
    "https://github.com/KDE/craftmaster.git/info/refs?service=git-upload-pack"
    "https://github.com/KDE/craft.git/info/refs?service=git-upload-pack"
    "https://github.com/KDE/craft-blueprints-kde.git/info/refs?service=git-upload-pack"
    "https://files.kde.org/craft/Qt6/"
)
reported=(
    "https://invent.kde.org/packaging/craft.git/info/refs?service=git-upload-pack"
    "https://download.kde.org/stable/"
)

status() { # URL: the HTTP status, 000 when there is no answer at all
    curl -s -o /dev/null -w '%{http_code}' --max-time 30 "$1" || true
}

failed=0
for url in "${required[@]}"; do
    code=$(status "$url")
    host=${url#https://}
    host=${host%%/*}
    case "$code" in
        2* | 3*) echo "ok   $code $url" ;;
        *)
            echo "::error title=Download source refused::$host answers $code to this runner: $url"
            failed=1
            ;;
    esac
done
for url in "${reported[@]}"; do
    echo "info $(status "$url") $url"
done
exit "$failed"
