# SPDX-FileCopyrightText: 2026 EditSyn authors
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
"""Signing, notarizing and packaging EditSyn.app (packaging/release/mac_package.py). Apple's
tools never run here: every command goes through a fake `run`."""

import contextlib
import io
import plistlib
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "release"))

import mac_package  # noqa: E402

MACHO = (0xFEEDFACF).to_bytes(4, "little") + b"\0" * 60  # a 64-bit Mach-O header, little-endian
SECRETS = {
    "DEVELOPER_ID_CERT_P12": "cert-value",
    "DEVELOPER_ID_CERT_PASSWORD": "password-value",
    "APPSTORE_API_KEY_P8": "key-value",
    "APPSTORE_API_KEY_ID": "key-id-value",
    "APPSTORE_API_ISSUER_ID": "issuer-value",
}


class FakeRun:
    """Records each command; `answers` maps a command's first words to (returncode, stdout)."""

    def __init__(self, answers=None):
        self.calls = []
        self.answers = answers or {}

    def __call__(self, command, **kwargs):
        self.calls.append([str(part) for part in command])
        for words, (code, stdout) in self.answers.items():
            if [str(part) for part in command[: len(words)]] == list(words):
                return subprocess.CompletedProcess(command, code, stdout, "")
        return subprocess.CompletedProcess(command, 0, "", "")


def fake_app(root: Path) -> Path:
    app = root / "EditSyn.app"
    contents = app / "Contents"
    (contents / "MacOS").mkdir(parents=True)
    (contents / "Info.plist").write_bytes(plistlib.dumps({"CFBundleExecutable": "EditSyn"}))
    (contents / "MacOS" / "EditSyn").write_bytes(MACHO)
    (contents / "Frameworks").mkdir()
    (contents / "Frameworks" / "libmlt-7.7.dylib").write_bytes(MACHO)
    (contents / "PlugIns" / "mlt").mkdir(parents=True)
    (contents / "PlugIns" / "mlt" / "libmltavformat.so").write_bytes(MACHO)
    framework = contents / "Frameworks" / "QtCore.framework" / "Versions" / "A"
    framework.mkdir(parents=True)
    (framework / "QtCore").write_bytes(MACHO)
    (contents / "Resources").mkdir()
    (contents / "Resources" / "kdenliveui.rc").write_text("<gui/>\n")
    return app


class SecretsTest(unittest.TestCase):
    def test_rp5_missing_secret_named(self):
        env = {k: v for k, v in SECRETS.items() if k != "APPSTORE_API_KEY_ID"}
        self.assertEqual(mac_package.missing_secrets(env), ["APPSTORE_API_KEY_ID"])
        out = io.StringIO()
        with mock.patch.dict("os.environ", env, clear=True), contextlib.redirect_stdout(out):
            code = mac_package.main(["check-secrets"])
        self.assertEqual(code, 1)
        self.assertIn("APPSTORE_API_KEY_ID", out.getvalue())
        for value in env.values():
            self.assertNotIn(value, out.getvalue())


class SigningTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.app = fake_app(self.root)

    def tearDown(self):
        self._tmp.cleanup()

    def test_rp4_signs_inside_out(self):
        run = FakeRun()
        entitlements = self.root / "kdenlive.entitlements"
        mac_package.sign_app(self.app, "Developer ID Application: Test (TEAM)", entitlements, run=run,
                             sleep=lambda s: None)
        signs = [call for call in run.calls if call[0] == "codesign"]
        signed = [call[-1] for call in signs]
        contents = self.app / "Contents"
        for item in (contents / "Frameworks" / "libmlt-7.7.dylib", contents / "PlugIns" / "mlt" / "libmltavformat.so",
                     contents / "Frameworks" / "QtCore.framework",
                     contents / "Frameworks" / "QtCore.framework" / "Versions" / "A" / "QtCore"):
            self.assertIn(str(item), signed[:-1])
        self.assertEqual(signed[-1], str(self.app))
        self.assertLess(signed.index(str(contents / "Frameworks" / "QtCore.framework" / "Versions" / "A" / "QtCore")),
                        signed.index(str(contents / "Frameworks" / "QtCore.framework")))
        for call in signs:
            self.assertIn("--timestamp", call)
            self.assertEqual(call[call.index("--options") + 1], "runtime")
        self.assertEqual(signs[-1][signs[-1].index("--entitlements") + 1], str(entitlements))
        self.assertTrue(all("--entitlements" not in call for call in signs[:-1]))
        self.assertNotIn(str(contents / "Resources" / "kdenliveui.rc"), signed)

    def test_adhoc_signs_without_identity_or_runtime(self):
        run = FakeRun()
        mac_package.adhoc(self.app, run=run)
        signs = [call for call in run.calls if call[0] == "codesign"]
        self.assertEqual(signs[-1][-1], str(self.app))
        for call in signs:
            self.assertEqual(call[call.index("--sign") + 1], "-")
            self.assertNotIn("runtime", call)

    def test_rp4_gatekeeper_needs_notarized_source(self):
        dmg = self.root / "editsyn-0.1.0-macos-arm64.dmg"
        notarized = "accepted\nsource=Notarized Developer ID\n"
        good = FakeRun({("spctl",): (0, notarized)})
        self.assertEqual(mac_package.gatekeeper_problems(self.app, dmg, run=good), [])
        disabled = FakeRun({("spctl",): (0, "accepted\noverride=security disabled\n")})
        self.assertEqual(len(mac_package.gatekeeper_problems(self.app, dmg, run=disabled)), 2)
        unstapled = FakeRun({("spctl",): (0, notarized), ("xcrun", "stapler", "validate"): (65, "")})
        self.assertEqual(len(mac_package.gatekeeper_problems(self.app, dmg, run=unstapled)), 2)

    def test_notarize_uses_api_key(self):
        run = FakeRun({
            ("xcrun", "notarytool", "submit"): (0, '{"id": "abc-123"}'),
            ("xcrun", "notarytool", "info"): (0, '{"status": "Accepted"}'),
        })
        mac_package.notarize(self.app, Path("/tmp/key.p8"), "KEYID", "ISSUER", run=run, out=lambda s: None,
                             sleep=lambda s: None)
        submit = next(call for call in run.calls if call[:3] == ["xcrun", "notarytool", "submit"])
        self.assertEqual(submit[submit.index("--key") + 1], "/tmp/key.p8")
        self.assertEqual(submit[submit.index("--key-id") + 1], "KEYID")
        self.assertEqual(submit[submit.index("--issuer") + 1], "ISSUER")
        staple = [i for i, call in enumerate(run.calls) if call[:3] == ["xcrun", "stapler", "staple"]]
        self.assertTrue(staple)
        self.assertGreater(staple[0], run.calls.index(submit))
        self.assertEqual(run.calls[staple[0]][-1], str(self.app))

    def test_dmg_has_the_volume_name_and_applications_link(self):
        out = self.root / "editsyn-0.1.0-macos-arm64.dmg"
        staged = {}

        def run(command, **kwargs):
            if command[0] == "hdiutil":
                folder = Path(command[command.index("-srcfolder") + 1])
                staged["link"] = (folder / "Applications").resolve() == Path("/Applications").resolve()
                staged["volume"] = command[command.index("-volname") + 1]
            return subprocess.CompletedProcess(command, 0, "", "")

        mac_package.build_dmg(self.app, out, run=run)
        self.assertEqual(staged, {"link": True, "volume": "EditSyn"})


class IdentityTest(unittest.TestCase):
    ONE = ('  1) 0123456789ABCDEF0123456789ABCDEF01234567 "Developer ID Application: Tony Test (ABCDE12345)"\n'
           "     1 valid identities found\n")

    def test_identity_from_keychain(self):
        run = FakeRun({("security", "find-identity"): (0, self.ONE)})
        self.assertEqual(mac_package.identity("/tmp/ci.keychain", run=run),
                         "Developer ID Application: Tony Test (ABCDE12345)")
        self.assertEqual(run.calls[0], ["security", "find-identity", "-v", "-p", "codesigning", "/tmp/ci.keychain"])
        with self.assertRaises(ValueError):
            mac_package.identity("/tmp/ci.keychain", run=FakeRun({("security",): (0, "     0 valid identities found\n")}))
        two = self.ONE.replace("1 valid", "x") + self.ONE.replace("1)", "2)").replace("Tony Test", "Other")
        with self.assertRaises(ValueError):
            mac_package.identity("/tmp/ci.keychain", run=FakeRun({("security",): (0, two)}))


if __name__ == "__main__":
    unittest.main()
