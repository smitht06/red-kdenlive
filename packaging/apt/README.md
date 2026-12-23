# EditSyn APT repository

Debian/Ubuntu/Mint package repository for
[EditSyn](https://github.com/smitht06/red-kdenlive), a video editor based on
Kdenlive. Republished automatically by CI on every stable release tag.

## Install

Add the signing key and the source, then install:

```sh
curl -fsSL https://editsyn-apt.pages.dev/editsyn.gpg \
  | sudo gpg --dearmor -o /usr/share/keyrings/editsyn.gpg
echo "deb [signed-by=/usr/share/keyrings/editsyn.gpg] https://editsyn-apt.pages.dev stable main" \
  | sudo tee /etc/apt/sources.list.d/editsyn.list
sudo apt update
sudo apt install editsyn
```

## Update

```sh
sudo apt update && sudo apt upgrade
```

## Remove

```sh
sudo apt remove editsyn
```

Installs to `/opt/editsyn` with an `editsyn` launcher and a menu entry, next to
a distribution's Kdenlive if one is installed. Requires glibc ≥ 2.34 (Ubuntu
22.04+, Debian 12+, Linux Mint 21+), x86_64. EditSyn shares Kdenlive's settings
(`~/.config/kdenliverc`) and data folders; removing or purging the package
leaves them alone.
