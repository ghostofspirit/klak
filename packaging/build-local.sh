#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${1:-"$ROOT/../klak-packages"}
BUILD=${BUILD_ROOT:-"$ROOT/../../work/klak-package-build"}
VERSION=0.4.0

mkdir -p "$OUT/rpm" "$OUT/flatpak" "$OUT/source" "$BUILD/rpm/SOURCES" "$BUILD/flatpak"
tar -C "$(dirname "$ROOT")" \
    --exclude='klak-c/klak' \
    --exclude='klak-c/.git' \
    --exclude='klak-c/.flatpak-builder' \
    --exclude='klak-c/build' \
    -czf "$BUILD/rpm/SOURCES/klak-$VERSION.tar.gz" klak-c
cp -f "$BUILD/rpm/SOURCES/klak-$VERSION.tar.gz" "$OUT/source/klak-$VERSION-source.tar.gz"
rpmbuild --define "_topdir $BUILD/rpm" -ba "$ROOT/packaging/rpm/klak.spec"
find "$BUILD/rpm/RPMS" -type f -name "klak-$VERSION-*.rpm" -exec cp -f {} "$OUT/rpm/" \;

flatpak-builder --force-clean --repo="$BUILD/flatpak/repo" \
    "$BUILD/flatpak/app" "$ROOT/ru.serotoninja.Klak.yml"
flatpak build-bundle "$BUILD/flatpak/repo" "$OUT/flatpak/klak-$VERSION.flatpak" \
    ru.serotoninja.Klak --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo

printf 'Packages written to %s\n' "$OUT"
