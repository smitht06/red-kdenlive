![](data/pics/kdenlive-logo.png)

# Kdenlive

## Latest release

<!-- latest-release:start -->
No release yet.
<!-- latest-release:end -->

Kdenlive is a powerful, free and open-source video editor that brings professional-grade video editing capabilities to everyone. Whether you're creating a simple family video or working on a complex project, Kdenlive provides the tools you need to bring your vision to life.

For more information about Kdenlive's features, tutorials, and community, please visit our [official website](https://kdenlive.org).

There you can also find downloads for both stable releases and experimental daily builds for Kdenlive.

## Install

EditSyn is this repository's build of Kdenlive. It installs next to a Kdenlive you
may already have, and shares Kdenlive's settings (`kdenliverc`) and data folders.

**macOS** (Apple silicon, macOS 14.4 or later): install it with Homebrew,

```sh
brew tap smitht06/editsyn
brew trust smitht06/editsyn   # Homebrew 7.0.10+ asks you to trust a third-party tap
brew install smitht06/editsyn/editsyn
```

or download `editsyn-<version>-macos-arm64.dmg` from
[Releases](https://github.com/smitht06/red-kdenlive/releases/latest), open it and
drag EditSyn to Applications. `brew upgrade --cask editsyn` updates it.

**Linux** (x86_64; Ubuntu 22.04+, Debian 12+, Linux Mint 21+): add the apt
repository once, and `sudo apt update && sudo apt upgrade` keeps EditSyn up to date.

```sh
curl -fsSL https://editsyn-apt.pages.dev/editsyn.gpg \
  | sudo gpg --dearmor -o /usr/share/keyrings/editsyn.gpg
echo "deb [signed-by=/usr/share/keyrings/editsyn.gpg] https://editsyn-apt.pages.dev stable main" \
  | sudo tee /etc/apt/sources.list.d/editsyn.list
sudo apt update
sudo apt install editsyn
```

It installs to `/opt/editsyn`, with an `editsyn` command and a menu entry.

**Remove**:

```sh
brew uninstall --cask editsyn   # macOS; add --zap to also trash EditSyn's own caches and saved state
sudo apt remove editsyn         # Linux
```

Neither removes Kdenlive's settings or data folders, which EditSyn shares with Kdenlive.

## Contributing to Kdenlive

Kdenlive is a community-driven project, and we welcome contributions from everyone! There are many ways to contribute beyond coding:

- Help translate Kdenlive into your language
- Report and triage bugs
- Write documentation
- Create tutorials
- Help other users on forums and bug trackers

Visit [kdenlive.org](https://kdenlive.org) to learn more about non-code contributions.

## Developer Information

### Technology Stack

Kdenlive is written in C++ and is using these technologies and frameworks:

- **Core Framework**: MLT for video editing functionality
- **GUI Framework**: Qt and KDE Frameworks 6
- **Additional Libraries**: frei0r (video effects), LADSPA (audio effects)

### Getting Started

1. Check out our [build instructions](dev-docs/build.md) to set up your development environment
2. Familiarize yourself with the [architecture](dev-docs/architecture.md) and [coding guidelines](dev-docs/coding.md)
4. If the MLT library is new to you check out [MLT Introduction](dev-docs/mlt-intro.md)
3. Join our Matrix channel `#kdenlive-dev:kde.org` for developer discussions and support

### Contributing Code

Kdenlive's primary development happens on [KDE Invent](https://invent.kde.org/multimedia/kdenlive). While we maintain a GitHub mirror, all code contributions should be submitted through KDE's GitLab instance. For more information about KDE's development infrastructure, visit the [KDE GitLab documentation](https://community.kde.org/Infrastructure/GitLab).

### Finding Things to Work On

- Browse open issues on [KDE Invent](https://invent.kde.org/multimedia/kdenlive/-/issues), for example those labeled with [First Task](https://invent.kde.org/multimedia/kdenlive/-/issues?label_name%5B%5D=First%20Task)
- Check the [KDE Bug Tracker](https://bugs.kde.org) for reported issues
- Look for issues tagged with "good first issue" or "help wanted"

Need help getting started? Join our Matrix channel `#kdenlive-dev:kde.org` - our community is friendly and always ready to help new contributors!

Please get in touch with us before working on a task, either by commenting in the issue or through our Matrix channel.
