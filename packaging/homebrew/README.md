# EditSyn Homebrew tap

macOS cask tap for [EditSyn](https://github.com/smitht06/red-kdenlive), a video
editor based on Kdenlive. Republished automatically by CI on every stable release
tag.

## Install

```sh
brew tap smitht06/editsyn
brew trust smitht06/editsyn   # brew 7.0.10+ requires trusting third-party taps
brew install --cask editsyn
```

## Update

```sh
brew upgrade --cask editsyn
```

## Remove

```sh
brew uninstall --cask editsyn          # keep preferences
brew uninstall --cask --zap editsyn    # also trash EditSyn's own Preferences, Caches and saved state
```

## Notes

- Apple Silicon only (arm64), macOS 14.4 or later (Qt 6). The cask declares
  `:sonoma` (14.0) because Homebrew has no 14.4 symbol.
- Signed with a Developer ID and notarized by Apple: it opens normally, whether
  installed with brew or from the DMG on the
  [releases page](https://github.com/smitht06/red-kdenlive/releases/latest).
- EditSyn keeps Kdenlive's settings (`~/Library/Preferences/kdenliverc`) and data
  folders, shared with a real Kdenlive. Neither `uninstall` nor `--zap` removes them.
