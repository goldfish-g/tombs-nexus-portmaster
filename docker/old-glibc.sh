#!/bin/sh
# Swaps the cross compiler's C library (Ubuntu's, glibc 2.39) for Debian 10's,
# glibc 2.28, so what is built here needs no newer glibc on the device. Built
# against new headers, even old code asks for the newest symbols: sscanf,
# strtol, stat and fmod quietly become 2.33 and 2.38 ones, which ArkOS and
# other older PortMaster systems lack. The compiler (GCC 14) stays.
set -eu

ARCHIVE=http://archive.debian.org/debian/pool/main
# Name, path in the archive, and SHA-256 from Debian 10's Packages index.
PACKAGES="
libc6 g/glibc/libc6_2.28-10+deb10u1_arm64.deb 09f5e92b1527cdc06b757499bb4d97ddf1b064fc3d163f978e5de18b131cd330
libc6-dev g/glibc/libc6-dev_2.28-10+deb10u1_arm64.deb 04097716018288cef8b82339faa1a9847838b89f39574b5b169f4657da8bf269
linux-libc-dev l/linux/linux-libc-dev_4.19.249-2_arm64.deb e9a92d71d62655f673433c345a03fecaa4292f93c6572b28fd3d16dcfd1cc7f6
"

TARGET=/usr/aarch64-linux-gnu
WORK=$(mktemp -d)
echo "$PACKAGES" | while read -r name path sum; do
    [ -n "$name" ] || continue
    wget -q -O "$WORK/$name.deb" "$ARCHIVE/$path"
    echo "$sum  $WORK/$name.deb" | sha256sum -c -
    dpkg-deb -x "$WORK/$name.deb" "$WORK/root"
done

# Out with Ubuntu's C library and kernel headers, file by file: the
# compiler's own files in the same places (libgcc_s, libstdc++ and its C++
# headers) stay.
for package in libc6-dev-arm64-cross libc6-arm64-cross linux-libc-dev-arm64-cross; do
    dpkg -L "$package" | while read -r file; do
        if [ -f "$file" ] || [ -L "$file" ]; then
            rm -f "$file"
        fi
    done
done

# In with Debian's, laid out as the cross compiler expects.
mkdir -p "$TARGET/include" "$TARGET/lib"
cp -a "$WORK/root/usr/include/." "$TARGET/include/"
cp -a "$WORK/root/usr/include/aarch64-linux-gnu/." "$TARGET/include/"
rm -rf "$TARGET/include/aarch64-linux-gnu"
cp -a "$WORK/root/lib/aarch64-linux-gnu/." "$TARGET/lib/"
cp -a "$WORK/root/usr/lib/aarch64-linux-gnu/." "$TARGET/lib/"
cp -a "$WORK/root/lib/ld-linux-aarch64.so.1" "$TARGET/lib/" 2>/dev/null || true

# Debian's links and linker scripts name /lib/aarch64-linux-gnu and
# /usr/lib/aarch64-linux-gnu; here everything is in one place.
for link in $(find "$TARGET/lib" -maxdepth 1 -type l); do
    destination=$(readlink "$link")
    case "$destination" in */*) ln -sf "$(basename "$destination")" "$link" ;; esac
done
for script in $(grep -l "GNU ld script" "$TARGET"/lib/*.so 2>/dev/null); do
    sed -i "s|/usr/lib/aarch64-linux-gnu/|$TARGET/lib/|g; s|/lib/aarch64-linux-gnu/|$TARGET/lib/|g" "$script"
done
rm -rf "$WORK"
