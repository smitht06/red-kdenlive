# SPDX-License-Identifier: BSD-2-Clause
# SPDX-FileCopyrightText: Hannah von Reth <vonreth@kde.org> and the craft-blueprints-kde authors
#
# EditSyn's Craft blueprint: a copy of craft-blueprints-kde
# kde/kdemultimedia/kdenlive/kdenlive.py (commit 41cfde3c1ee99a0ff656f9005a133a21bd98a2c1),
# so EditSyn is built and packaged exactly the way KDE's CI builds Kdenlive.
# Differences from KDE's copy:
# - package editsyn/editsyn, displayName EditSyn, the fork's git URL (CI passes
#   editsyn.srcDir=<checkout> instead of cloning);
# - base CMakePackageBase instead of the "kde" pattern; the kde category's own
#   dependencies (its info.ini) and Qt 6 arguments are listed here instead;
# - no -DRELEASE_BUILD=OFF: EditSyn builds are release builds;
# - appname EditSyn (macOS bundle EditSyn.app) and editsyn (Linux), while the
#   desktop file keeps Kdenlive's org.kde.kdenlive name.

import info
from CraftCore import CraftCore
from Package.CMakePackageBase import CMakePackageBase
from Packager.AppImagePackager import AppImagePackager
from Packager.NullsoftInstallerPackager import NullsoftInstallerPackager


class subinfo(info.infoclass):
    def setTargets(self):
        self.svnTargets["master"] = "https://github.com/smitht06/red-kdenlive.git"
        self.defaultTarget = "master"
        self.description = "EditSyn video editor, based on Kdenlive"
        self.webpage = "https://github.com/smitht06/red-kdenlive"
        self.displayName = "EditSyn"

    def setDependencies(self):
        # From the kde category's info.ini, which only blueprints under kde/ inherit
        self.runtimeDependencies["libs/qt/qttranslations"] = None
        self.buildDependencies["libs/qt/qttools"] = None
        self.buildDependencies["dev-utils/doxygen"] = None
        # The rest as in KDE's kdenlive.py
        self.buildDependencies["kde/frameworks/extra-cmake-modules"] = None
        self.runtimeDependencies["libs/qt/qtbase"] = None
        self.runtimeDependencies["libs/qt/qtmultimedia"] = None
        self.runtimeDependencies["libs/qt/qtspeech"] = None
        self.runtimeDependencies["libs/qt/qtimageformats"] = None
        self.runtimeDependencies["libs/qt/qtdeclarative"] = None
        self.runtimeDependencies["libs/qt/qtnetworkauth"] = None
        if CraftCore.compiler.platform.isLinux:
            self.runtimeDependencies["libs/dbus"] = None
        self.runtimeDependencies["kde/frameworks/tier1/breeze-icons"] = None
        self.runtimeDependencies["kde/frameworks/tier1/karchive"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kconfig"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kcoreaddons"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kguiaddons"] = None
        self.runtimeDependencies["kde/frameworks/tier1/ki18n"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kitemviews"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kplotting"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kwidgetsaddons"] = None
        self.runtimeDependencies["kde/frameworks/tier1/kimageformats"] = None
        self.runtimeDependencies["kde/frameworks/tier2/kcompletion"] = None
        self.runtimeDependencies["kde/frameworks/tier2/kcrash"] = None
        self.runtimeDependencies["kde/frameworks/tier2/kjobwidgets"] = None
        self.runtimeDependencies["kde/frameworks/tier2/kfilemetadata"] = None
        self.runtimeDependencies["kde/frameworks/tier2/kcolorscheme"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kdeclarative"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kbookmarks"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kconfigwidgets"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kiconthemes"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kio"] = None
        self.runtimeDependencies["kde/frameworks/tier3/knewstuff"] = None
        self.runtimeDependencies["kde/frameworks/tier3/knotifications"] = None
        self.runtimeDependencies["kde/frameworks/tier3/knotifyconfig"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kservice"] = None
        self.runtimeDependencies["kde/frameworks/tier3/ktextwidgets"] = None
        self.runtimeDependencies["kde/frameworks/tier3/kxmlgui"] = None
        self.runtimeDependencies["kde/frameworks/tier3/purpose"] = None
        self.runtimeDependencies["kde/frameworks/tier4/frameworkintegration"] = None
        self.runtimeDependencies["kde/kdenetwork/kio-extras"] = None
        self.runtimeDependencies["qt-libs/kddockwidgets"] = None
        self.runtimeDependencies["kde/kdemultimedia/ffmpegthumbs"] = None
        self.runtimeDependencies["libs/ffmpeg"] = None
        self.runtimeDependencies["libs/mlt"] = None
        self.runtimeDependencies["libs/opentimelineio"] = None
        self.runtimeDependencies["kde/plasma/breeze"] = None
        self.runtimeDependencies["data/rustedbronze-theme"] = None
        if not CraftCore.compiler.platform.isMacOS:
            self.runtimeDependencies["libs/frei0r-bigsh0t"] = None
        # DrMinGW needs build fixes with MinGW 13 before we can re-enable it
        # if CraftCore.compiler.platform.isWindows:
        #     self.runtimeDependencies["libs/drmingw"] = None
        # DrKonqi disabled for now as it needs polkit since KF6 and this requires lots of other dependencies
        # if CraftCore.compiler.platform.isLinux:
        #    self.runtimeDependencies["kde/plasma/drkonqi"] = None
        # Appimage - warning, causes external process crashes
        # self.buildDependencies["dev-utils/linuxdeploy-plugin-checkrt"] = None


class Package(CMakePackageBase):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.subinfo.options.configure.args += [
            # what KDE's "kde" pattern adds to every KDE blueprint
            "-DBUILD_WITH_QT6=ON",
            "-DQT_MAJOR_VERSION=6",
            f"-DFETCH_OTIO={CraftCore.compiler.platform.isMacOS.asOnOff}",
            f"-DUSE_DBUS={CraftCore.compiler.platform.isLinux.asOnOff}",
        ]

    def setDefaults(self, defines: {str: str}) -> {str: str}:
        defines = super().setDefaults(defines)
        if CraftCore.compiler.platform.isLinux and isinstance(self, AppImagePackager):
            defines["runenv"] += [
                "PACKAGE_TYPE=appimage",
                "MLT_REPOSITORY=$this_dir/usr/lib/mlt-7/",
                "MLT_DATA=$this_dir/usr/share/mlt-7/",
                "MLT_ROOT_DIR=$this_dir/usr/",
                "MLT_APPDIR=$this_dir/usr/",
                "LADSPA_PATH=$this_dir/usr/lib/ladspa",
                "FREI0R_PATH=$this_dir/usr/lib/frei0r-1",
                "MLT_PROFILES_PATH=$this_dir/usr/share/mlt-7/profiles/",
                "MLT_PRESETS_PATH=$this_dir/usr/share/mlt-7/presets/",
                "SDL_AUDIODRIVER=pulseaudio",
                "ALSA_CONFIG_DIR=/usr/share/alsa",
                "ALSA_PLUGIN_DIR=/usr/lib/x86_64-linux-gnu/alsa-lib",
                "LIBVA_DRIVERS_PATH=/usr/lib/dri:/usr/lib64/dri:/usr/lib/x86_64-linux-gnu/dri:/usr/lib/aarch64-linux-gnu/dri",
            ]
        return defines

    def createPackage(self):
        if not CraftCore.compiler.platform.isMacOS:
            self.blacklist_file.append(self.blueprintDir() / "exclude.list")
        else:
            self.blacklist_file.append(self.blueprintDir() / "exclude_macos.list")

        self.addExecutableFilter(r"bin/(?!(ff|kdenlive|EditSyn|kioworker|melt|update-mime-database|snoretoast|drmingw|data/kdenlive)).*")
        self.ignoredPackages.append("libs/llvm")
        self.ignoredPackages.append("data/hunspell-dictionaries")

        # The macOS bundle is EditSyn.app (CMake's KDENLIVE_MACOS_BUNDLE_NAME); the
        # Linux binary and desktop file keep Kdenlive's names.
        self.defines["appname"] = "EditSyn" if CraftCore.compiler.platform.isMacOS else "editsyn"
        self.defines["desktopFile"] = "org.kde.kdenlive"
        self.defines["icon"] = self.sourceDir() / "data/icons/kdenlive.ico"
        self.defines["icon_png"] = self.sourceDir() / "data/icons/128-apps-kdenlive.png"
        self.defines["shortcuts"] = [{"name": "EditSyn", "target": "bin/kdenlive.exe", "description": self.subinfo.description}]
        self.defines["file_types"] = [".kdenlive"]
        # Appimage
        # self.defines["appimage_extra_plugins"] = ["checkrt"]

        # Code borrowed from LabPlot
        # see NullsoftInstaller.nsi and NullsoftInstallerPackager.py
        if isinstance(self, NullsoftInstallerPackager):
            # register application and .kdenlive file type
            self.defines["registry_hook"] = (
                """WriteRegStr SHCTX "Software\\Classes\\.kdenlive" "" "Kdenlive"\n"""
                """WriteRegStr SHCTX "Software\\Classes\\Kdenlive" "" "Kdenlive project"\n"""
                """WriteRegStr SHCTX "Software\\Classes\\Kdenlive\\DefaultIcon" "" "$INSTDIR\\kdenlive.ico"\n"""
                """WriteRegStr SHCTX "Software\\Classes\\Kdenlive\\shell" "" "open"\n"""
                """WriteRegStr SHCTX "Software\\Classes\\Kdenlive\\shell\\open\\command" "" '"$INSTDIR\\bin\\kdenlive.exe" "%1"'\n"""
            )

        return super().createPackage()
