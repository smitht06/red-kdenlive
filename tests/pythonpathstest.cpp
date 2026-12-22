/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "catch.hpp"

#include "pythoninterfaces/abstractpythoninterface.h"

TEST_CASE("Python is looked for in PATH first", "[python]")
{
    const QStringList paths = AbstractPythonInterface::pythonSearchPaths(QStringLiteral("/usr/bin:/bin"));
    REQUIRE(paths.mid(0, 2) == QStringList({QStringLiteral("/usr/bin"), QStringLiteral("/bin")}));
}

#ifdef Q_OS_MACOS
TEST_CASE("On macOS, Python is also looked for where Homebrew and python.org install it", "[python]")
{
    // An app started from Finder gets PATH=/usr/bin:/bin:/usr/sbin:/sbin, which only holds Apple's old Python
    const QStringList paths = AbstractPythonInterface::pythonSearchPaths(QStringLiteral("/usr/bin:/bin:/usr/sbin:/sbin"));
    REQUIRE(paths.contains(QStringLiteral("/opt/homebrew/bin")));
    REQUIRE(paths.contains(QStringLiteral("/usr/local/bin")));
    REQUIRE(paths.contains(QStringLiteral("/Library/Frameworks/Python.framework/Versions/Current/bin")));
    REQUIRE(AbstractPythonInterface::pythonSearchPaths(QStringLiteral("/opt/homebrew/bin:/usr/bin")).count(QStringLiteral("/opt/homebrew/bin")) == 1);
}
#endif
