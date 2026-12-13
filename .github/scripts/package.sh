#!/usr/bin/env bash
# Builds the release exactly as the AUR will, inside an Arch Linux container
# (run as root from the checkout):
#   out/<name>-<version>.tar.gz   source tarball, attached to the GitHub release
#   out/PKGBUILD, out/.SRCINFO    the AUR package, pointing at that tarball
#   out/*.pkg.tar.zst             the built package
# The PKGBUILD comes from aur/PKGBUILD.template; its dependency lists must
# match dist/PKGBUILD (the one for local builds from a checkout).
set -euo pipefail

read -r name version < <(grep -oP '^project\(\K\S+ VERSION [0-9.]+' CMakeLists.txt | sed 's/ VERSION / /')
echo "Packaging $name $version"

# A Plasma applet carries its version in its metadata too: both must agree.
if [ -f package/metadata.json ]; then
    applet=$(grep -oP '"Version":\s*"\K[^"]+' package/metadata.json)
    if [ "$applet" != "$version" ]; then
        echo "package/metadata.json has version $applet, CMakeLists.txt $version" >&2
        exit 1
    fi
fi

git config --global --add safe.directory "$PWD"
out=$PWD/out
rm -rf "$out" && mkdir -p "$out"
git archive --format=tar.gz --prefix="$name-$version/" -o "$out/$name-$version.tar.gz" HEAD
sha=$(sha256sum "$out/$name-$version.tar.gz" | cut -d' ' -f1)
sed -e "s/@VERSION@/$version/g" -e "s/@SOURCE_SHA256@/$sha/g" aur/PKGBUILD.template > "$out/PKGBUILD"

deps() { (source "$1"; printf '%s\n' "${depends[@]}" -- "${makedepends[@]}" -- "${optdepends[@]}"); }
if ! diff <(deps dist/PKGBUILD) <(deps "$out/PKGBUILD"); then
    echo "aur/PKGBUILD.template and dist/PKGBUILD list different dependencies" >&2
    exit 1
fi

(source "$out/PKGBUILD"; pacman -S --needed --noconfirm "${depends[@]}" "${makedepends[@]}")
id -u builder >/dev/null 2>&1 || useradd -m builder
chown -R builder "$out"
cd "$out"
sudo -u builder makepkg --noconfirm   # uses the tarball already here, checks its sha256
sudo -u builder makepkg --printsrcinfo > .SRCINFO
rm -rf src pkg ./*-debug-*.pkg.tar.zst   # the debug package stays out of the release
ls -la "$out"
