# Releasing EditSyn

Maintainer notes. In Claude Code, `/release` and `/prerelease` do the release
itself; this page covers the one-time setup, the first run and what to do when a
release fails.

## How a release works

`/release` cuts a stable tag `editsyn-vX.Y.Z` and `/prerelease` a release candidate
`editsyn-vX.Y.ZrcN`. Pushing the tag runs `.github/workflows/release.yml`:

1. `mac` (macOS 15) and `linux` (AlmaLinux 9) build EditSyn with KDE Craft from KDE's
   prebuilt cache, up to four hours each. The Linux job first builds KDE's AlmaLinux 9
   Craft image from KDE's recipe, copied into `packaging/ci/alma9`: KDE's registry
   refuses GitHub's runners. To follow a change KDE makes to it, copy their
   `craft-appimage-alma9` Dockerfile and build.sh from invent.kde.org/sysadmin/ci-images
   again. For the same reason Craft and its blueprints come from KDE's GitHub mirror
   (github.com/KDE), and KDE's CI settings for Craft are in
   `packaging/craft/CraftConfig.ini`. Each job first runs `packaging/ci/check-sources.sh`,
   which fails in seconds, naming the server, if one the build needs refuses the runner. Each first checks
   that the tag matches `EDITSYN_VERSION` in CMakeLists.txt (step **Version**). On a
   tag, the Mac app and DMG are signed with the Developer ID and notarized by Apple.
2. `smoke-mac` and `smoke-linux` install those packages (Linux in a clean Ubuntu
   22.04), check `--version`, render a test project and check the video. Linux also
   fails on any library `ldd` can't find under `/opt/editsyn`.
3. `release` publishes the GitHub release with `editsyn-X.Y.Z-macos-arm64.dmg` and
   `editsyn-X.Y.Z-linux-x86_64.deb`. A release candidate is a GitHub pre-release.
4. Stable tags only: `apt-repo` publishes the GPG-signed apt index to Cloudflare Pages
   (`https://editsyn-apt.pages.dev`; the .deb stays a release asset, reached by a
   redirect), and `homebrew` pushes the cask to the tap `smitht06/homebrew-editsyn`.
   Release candidates reach the Releases page only.

**Run workflow** on `release` builds test packages (the Mac one signed ad hoc) and
publishes nothing. Pushes to master build nothing.

`.github/workflows/kdenlive-update.yml` keeps EditSyn on the newest stable Kdenlive:
see [Kdenlive updates](#kdenlive-updates).

## One-time setup

Keep the private files outside the repository, for example in `~/EditSynRelease/`,
and never commit them.

1. **Enable Actions.** GitHub turns Actions off on a new fork: open the repository's
   Actions tab and enable the workflows. Turn on Issues too if it is off
   (Settings › General › Features): the update workflow reports conflicts as issues.
2. **Let Actions open pull requests.** In Settings › Actions › General, under
   Workflow permissions, tick
   **Allow GitHub Actions to create and approve pull requests**. Without it the
   weekly update workflow can't open its pull requests.
3. **Keep merge commits.** In Settings › General › Pull Requests, keep **Allow merge
   commits** on. Merge every Kdenlive update pull request with **Create a merge
   commit**, never "Squash and merge" or "Rebase and merge": those drop Kdenlive's
   history, and every later update then conflicts everywhere.
4. **Homebrew tap.** Create the public repository `smitht06/homebrew-editsyn` with
   **Add a README file** ticked, so it has a `main` branch. Make a deploy key:

   ```sh
   ssh-keygen -t ed25519 -N "" -C "editsyn tap deploy" -f ~/EditSynRelease/tap_deploy_key
   ```

   Add `tap_deploy_key.pub` in the tap's Settings › Deploy keys with **Allow write
   access**, and the private key as the secret `TAP_DEPLOY_KEY` (below).
5. **apt repository.** In Cloudflare, create a Pages project by direct upload named
   `editsyn-apt`, production branch `main` (with wrangler:
   `npx wrangler pages project create editsyn-apt --production-branch main`). It
   serves `https://editsyn-apt.pages.dev`. Create an API token with the permission
   Account › Cloudflare Pages › Edit for `CLOUDFLARE_API_TOKEN`, and copy the account
   ID from the dashboard for `CLOUDFLARE_ACCOUNT_ID`.
6. **apt signing key.** Generate the key "EditSyn APT Repository" without a
   passphrase (CI signs unattended), and keep a copy of it (`brew install gnupg`
   first if `gpg` is missing):

   ```sh
   gpg --batch --pinentry-mode loopback --passphrase '' \
     --quick-gen-key "EditSyn APT Repository" rsa4096 sign never
   gpg --armor --export-secret-keys "EditSyn APT Repository" > ~/EditSynRelease/apt-signing-key.asc
   ```

   Every apt user trusts this key. If it is lost, each of them has to fetch a new
   `editsyn.gpg` by hand, so keep the backup.
7. **Apple.** Signing and notarizing use the same five values as ChatterSyn. GitHub
   secrets can't be read back, so enter them again from the originals (ChatterSyn's
   `docs/developer-id-setup.md` and `docs/app-store-setup.md` say where they came
   from). Until all five exist, every release tag stops at **Developer ID secrets**
   and nothing is published.
8. **Add the secrets** in the repository's Settings › Secrets and variables ›
   Actions, with **New repository secret**. `pbcopy` puts a value on the clipboard;
   clear it afterwards with `pbcopy < /dev/null`.

   | Secret | Value |
   |---|---|
   | `DEVELOPER_ID_CERT_P12` | `base64 -i ~/DeveloperID/developer-id.p12 \| pbcopy` |
   | `DEVELOPER_ID_CERT_PASSWORD` | the password of `developer-id.p12` |
   | `APPSTORE_API_KEY_P8` | `pbcopy < ~/AppStore/AuthKey_<key ID>.p8` (the file's text) |
   | `APPSTORE_API_KEY_ID` | the App Store Connect API key's Key ID |
   | `APPSTORE_API_ISSUER_ID` | its Issuer ID |
   | `APT_SIGNING_KEY` | `pbcopy < ~/EditSynRelease/apt-signing-key.asc` |
   | `CLOUDFLARE_API_TOKEN` | the Cloudflare API token (step 5) |
   | `CLOUDFLARE_ACCOUNT_ID` | the Cloudflare account ID (step 5) |
   | `TAP_DEPLOY_KEY` | `pbcopy < ~/EditSynRelease/tap_deploy_key` |

9. **Push the move onto stable Kdenlive, once.** EditSyn's branches were rebuilt on
   Kdenlive's stable release v26.12.0; before, they sat on Kdenlive's development
   branch. GitHub's master still has the old history, so after merging (below) push
   the new one once:

   ```sh
   git push --force-with-lease origin master
   ```

   The old tips stay in the local `backup/dev-base/*` branches: never delete them.
   From then on, plain pushes. `/release` stops and says so if GitHub's master has
   commits your master lacks.

## Merge order

Merge into master in this order: `timeline-text-editing`, then
`sequence-text-editing`, then `release-process`. Each branch sits on the one before
it. Then push master (step 9 above, the first time).

## The first run

GitHub offers **Run workflow** only once a workflow is on master, so this comes
after the push.

1. Actions › release › **Run workflow** on master. It builds both packages (the Mac
   one signed ad hoc) and runs the smoke tests, and publishes nothing. The packages
   are on the run's page as `mac-dmg` and `linux-deb`. macOS blocks an ad hoc signed
   app downloaded with a browser: right-click it and choose Open. A failed build
   uploads Craft's logs as `mac-craft-logs` or `linux-craft-logs`. The likely
   first-run failures:
   - **Licences** names a package that `packaging/licenses/bundled.json` doesn't list
     (Linux pulls in a few the Mac build doesn't): add it with its SPDX licence, and
     its text to `packaging/licenses/texts/` if the licence is new.
   - `smoke-linux` lists a library `ldd` can't find: add the Ubuntu package that holds
     it to `Depends` in `packaging/linux/control`.
2. Actions › kdenlive-update › **Run workflow**. With master on the newest stable
   Kdenlive it opens nothing: its Plan step prints `[]`.
3. Cut a release candidate: `/prerelease` in Claude Code, `editsyn-v0.1.0rc1`. Its
   Mac app is signed and notarized. Download the DMG from the pre-release with a
   browser, open it, drag EditSyn to Applications and start it: it should open
   without a warning. Then try what the hardened runtime could break: open a
   project, play it, add an effect and render. If something works in the ad hoc
   build but not here, an entitlement is missing: add it to `kdenlive.entitlements`
   and cut the next release candidate.
4. Cut the stable release with `/release`, then install it as the README says, with
   Homebrew and with apt.

## Cutting a release

`/release` and `/prerelease` in Claude Code run
`packaging/release/release.sh check`. It stops unless you are on master with a
clean tree, up to date with GitHub, and the test suite passes apart from the tests
listed in `packaging/release/known-failing-tests.txt`. The skills then offer a newer
stable Kdenlive first, write the release notes (`/release-notes`) and bump
`EDITSYN_VERSION` in CMakeLists.txt. After your confirmation, `release.sh publish`
commits only CMakeLists.txt and README.md, then pushes master and the tag. The
skills then follow CI and check the GitHub release, the cask and the apt repository
(`packaging/release/release_tools.py watch` and `verify`).

By hand: run `packaging/release/release.sh check`, set `EDITSYN_VERSION`, update the
README's "Latest release" section, then run
`packaging/release/release.sh publish X.Y.Z` (or `X.Y.ZrcN`).

When EditSyn carries a Kdenlive version that no EditSyn release has carried yet,
`/release` asks for a release candidate first.

## Kdenlive updates

Every Monday at 06:00 UTC, and from **Run workflow**, `kdenlive-update` looks for
stable Kdenlive releases newer than EditSyn's. Kdenlive's betas and release
candidates are never proposed. For each release line it finds:

- It merges the release into the branch `kdenlive-update/<line>` (for example
  `kdenlive-update/26.12`), and opens or updates that line's pull request into
  master. It never changes master itself.
- It builds and smoke-tests both packages from the branch (through release.yml,
  which publishes nothing) and sets the commit status `kdenlive-update/build` on
  the branch's head. One result covers all lines: the run's page shows which build
  failed.
- If the merge conflicts, it opens or updates the issue `Kdenlive <line> update
  conflicts`, which lists the files. Run `/prerelease` and accept the merge it
  offers: Claude proposes a resolution for each file, and commits nothing until you
  approve.

Merge the pull request with **Create a merge commit**, then ship it with
`/prerelease`.

A week with nothing new leaves the branch, its pull request and its last build
alone. To build the branch again, delete it (its pull request closes) and run the
workflow by hand.

You can push a fix to an update branch. The workflow then leaves that branch alone,
with a warning in its run, until you merge its pull request or delete the branch.

If a run fails at the push with "refusing to allow a GitHub App to create or update
workflow", master's workflow files changed since the branch was last pushed, and
GitHub won't let the workflow's token push that. Delete the branch
`kdenlive-update/<line>` on GitHub (its pull request closes) and run the workflow
again: it opens a new pull request.

## If a release tag fails

Nothing is published for a tag until both packages have built and passed their
smoke tests. The failed job's log says why. A notary rejection prints the notary
service's reasons, and a failed build uploads Craft's logs to the run.

**Re-run failed jobs** runs the same commit again, so it fixes what lies outside the
code: a secret, the certificate, Cloudflare, the tap's deploy key, or an Apple
service that didn't answer. Fix that cause, for example replace a secret, then open
the tag's run in the Actions tab and choose **Re-run failed jobs**. When only
`apt-repo` or `homebrew` failed, nothing is rebuilt: both hash the asset already on
the release.

A fix in the code or in `.github/workflows/release.yml` needs a new tag: commit it
and cut the next release candidate, then the stable release.

A tag that doesn't match `EDITSYN_VERSION` stops both builds at **Version**, before
anything is built or published. Delete it
(`git tag -d editsyn-vX.Y.Z && git push origin :refs/tags/editsyn-vX.Y.Z`) and cut
the release again with `/release`.

The apt repository and the Homebrew tap only update from a passing `apt-repo` or
`homebrew` run. Until then they stay on the previous version, so `apt upgrade` and
`brew upgrade` simply don't offer the broken release.

A Mac job cancelled after 15 minutes with no steps and the note "The job was not
acquired by Runner of type hosted" means GitHub had no Mac runner free. Re-run failed
jobs later, or build the Mac packages on your own Mac (next section).

## Mac builds on your own Mac (Tart VM)

When GitHub's Mac runners are unavailable, the `mac` and `smoke-mac` jobs of tag
pushes and **Run workflow** can run in a throwaway macOS VM on your Apple silicon Mac.
`packaging/ci/mac_vm_runner.py` clones a fresh macOS 15 + Xcode VM for each job, gives
it a single-use runner, and deletes the VM when the job ends. The VM reaches the
internet but not your local network or your Mac, shares no folder with it, and never
gets your GitHub token. The weekly Kdenlive update builds always stay on GitHub's Macs.

One-time setup:

1. Tart and softnet (the VM's network isolation) moved from Cirrus Labs to OpenAI's
   tap. Trust just those two formulae, then install:
   `brew trust --formula openai/tools/softnet`, `brew trust --formula openai/tools/tart`,
   `brew install openai/tools/tart`.
2. Softnet needs root to set up the VM's network:
   `sudo chown root:wheel "$(which softnet)"` and `sudo chmod u+s "$(which softnet)"`
   (both follow Homebrew's link to the real file). Repeat this after `brew upgrade`
   installs a new softnet; the script says so when it's needed.
3. Leave 100 GiB free: the first run pulls the VM image (about 64 GiB) into `~/.tart`.
4. `gh auth login` as the repository's owner: the script asks GitHub for the single-use
   runners with that login.
5. Make GitHub ask before running anyone else's workflows: Settings › Actions › General ›
   "Approval for running fork pull request workflows from contributors" › **Require
   approval for all external contributors**. The script already starts VMs only for
   `release.yml` runs of this repository from a push or a manual run, and stops a VM whose
   runner was handed any other job; this keeps strangers' jobs from queuing at all.

Switch the Mac jobs to the VM with `gh variable set MAC_RUNNER --body editsyn-tart`,
and back to GitHub's Macs with `gh variable delete MAC_RUNNER`. Only workflows run
after the change follow it, and only from commits whose `release.yml` has the switch.

For each release (or test run), after pushing the tag: run
`python3 packaging/ci/mac_vm_runner.py` and leave it open. It serves the Mac build, then
the Mac smoke test in a second fresh VM, and exits 5 minutes after the last Mac job.
Your Mac must stay awake meanwhile (`caffeinate -i python3 packaging/ci/mac_vm_runner.py`).
Ctrl-C is safe: it deletes the VM and the runner first. If the script is not running,
the Mac jobs wait (GitHub cancels them after 24 hours).

## Renewing the Developer ID certificate

The certificate lasts five years. Renew it as ChatterSyn's
`docs/developer-id-setup.md` says, then replace `DEVELOPER_ID_CERT_P12` and
`DEVELOPER_ID_CERT_PASSWORD` here too. Downloads signed with the old certificate
keep opening after it expires.
