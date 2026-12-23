# Cask template — NOT the published cask. packaging/release/gen_cask.py substitutes
# the version and sha256 placeholders, and the result is pushed to the
# Homebrew tap (smitht06/homebrew-editsyn) by the `homebrew` CI job.
#
# Stanza order follows brew's StanzaOrder cop (version/sha256, then
# url/name/desc/homepage, depends_on arch before depends_on macos, app,
# zap — quit before trash).
#
# zap only touches files under EditSyn's own app id: EditSyn shares kdenliverc and
# the kdenlive data folders with a real Kdenlive, so those are never removed.
cask "editsyn" do
  version "__VERSION__"
  sha256 "__SHA256__"

  url "https://github.com/smitht06/red-kdenlive/releases/download/editsyn-v#{version}/editsyn-#{version}-macos-arm64.dmg"
  name "EditSyn"
  desc "Video editor based on Kdenlive"
  homepage "https://github.com/smitht06/red-kdenlive"

  depends_on arch: :arm64
  depends_on macos: :sonoma

  app "EditSyn.app"

  zap quit:  "io.github.smitht06.EditSyn",
      trash: [
        "~/Library/Caches/io.github.smitht06.EditSyn",
        "~/Library/HTTPStorages/io.github.smitht06.EditSyn",
        "~/Library/Preferences/io.github.smitht06.EditSyn.plist",
        "~/Library/Saved Application State/io.github.smitht06.EditSyn.savedState",
      ]
end
