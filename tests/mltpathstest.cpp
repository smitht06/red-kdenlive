/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"

#include "lib/mltpaths.h"

#include <QDir>
#include <QTemporaryDir>

namespace {
void makeDir(const QString &path)
{
    REQUIRE(QDir().mkpath(path));
}
} // namespace

TEST_CASE("macOS bundle with its own MLT needs no fallback", "[mlt]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString contents = root.path() + QStringLiteral("/kdenlive.app/Contents");
    makeDir(contents + QStringLiteral("/MacOS"));
    makeDir(contents + QStringLiteral("/PlugIns/mlt"));
    makeDir(contents + QStringLiteral("/Resources/mlt"));
    const auto paths = MltPaths::macFallback(contents + QStringLiteral("/MacOS"));
    REQUIRE(paths.first.isEmpty());
    REQUIRE(paths.second.isEmpty());
}

TEST_CASE("Craft build finds MLT under the install prefix", "[mlt]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString prefix = root.path();
    const QString macOS = prefix + QStringLiteral("/bin/kdenlive.app/Contents/MacOS");
    makeDir(macOS);
    makeDir(prefix + QStringLiteral("/plugins/mlt"));
    makeDir(prefix + QStringLiteral("/share/mlt"));
    const auto paths = MltPaths::macFallback(macOS);
    REQUIRE(paths.first == QDir::cleanPath(prefix + QStringLiteral("/plugins/mlt")));
    REQUIRE(paths.second == QDir::cleanPath(prefix + QStringLiteral("/share/mlt")));
}

TEST_CASE("Unbundled executable finds MLT under lib and share", "[mlt]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString prefix = root.path();
    makeDir(prefix + QStringLiteral("/bin"));
    makeDir(prefix + QStringLiteral("/lib/mlt-7"));
    makeDir(prefix + QStringLiteral("/share/mlt-7"));
    const auto paths = MltPaths::macFallback(prefix + QStringLiteral("/bin"));
    REQUIRE(paths.first == QDir::cleanPath(prefix + QStringLiteral("/lib/mlt-7")));
    REQUIRE(paths.second == QDir::cleanPath(prefix + QStringLiteral("/share/mlt-7")));
}

TEST_CASE("No MLT anywhere gives no fallback", "[mlt]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString macOS = root.path() + QStringLiteral("/bin/kdenlive.app/Contents/MacOS");
    makeDir(macOS);
    const auto paths = MltPaths::macFallback(macOS);
    REQUIRE(paths.first.isEmpty());
    REQUIRE(paths.second.isEmpty());
}
