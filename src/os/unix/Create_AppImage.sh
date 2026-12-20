#!/bin/sh
#============================================================================
#
#   SSSS    tt          lll  lll
#  SS  SS   tt           ll   ll
#  SS     tttttt  eeee   ll   ll   aaaa
#   SSSS    tt   ee  ee  ll   ll      aa
#      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
#  SS  SS   tt   ee      ll   ll  aa  aa
#   SSSS     ttt  eeeee llll llll  aaaaa
#
# Copyright (c) 1995-2026 by Bradford W. Mott, Stephen Anthony
# and the Stella Team
#
# See the file "License.txt" for information on usage and redistribution of
# this file, and for a DISCLAIMER OF ALL WARRANTIES.
#============================================================================

# Creates a Stella AppImage that holds only Stella and SDL3. Everything else
# (video drivers, display and audio libraries, libstdc++, libpng, zlib and
# sqlite) comes from the user's system, so the AppImage needs glibc 2.38+.
#
# Run it inside an Ubuntu 24.04 chroot, from the Stella git tree:
#    schroot -c ubuntu_amd64_24.04 -- src/os/unix/Create_AppImage.sh
#
# Needs g++-13, cmake, patchelf, wget and the SDL3 build dependencies
# (see SDL's docs/README-linux.md), including libusb-1.0-0-dev. The .deb
# also needs dpkg-dev, debhelper, autotools-dev and libgtest-dev.
#
# The version is STELLA_VERSION in HEAD's src/common/Version.hxx. If a git tag
# of that name exists, the AppImage is built from the tag, else from HEAD; never
# from the working tree. A tag made on GitHub needs 'git fetch --tags' first.
#
# Optional environment variables:
#    SDL_SRC  an unpacked SDL source tree to copy (default: download SDL3-$SDL_VER)
#    WORKDIR  build and download cache (default: ~/src/SDL/stella-appimage)
#    OUTDIR   where the AppImage and .deb go (default: the current directory)
#    DEB      set to 0 to skip the .deb
#
# The result is Stella-<version>-x86_64.AppImage, with no update information,
# and a .deb that ships the same SDL privately (debian/rules, build profile
# pkg.stella.local-sdl).

set -eu

# Release builds are plain x86-64; never use the caller's flags (eg. -march=native)
unset CFLAGS CXXFLAGS CPPFLAGS LDFLAGS CXXFLAGS_TEST

if [ $# != 0 ]; then
	echo "usage: Create_AppImage.sh (the version comes from Version.hxx)"
	exit 1
fi

ARCH=x86_64

SDL_VER=3.4.22
SDL_SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
TOOL_VER=1.9.1
TOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
RUNTIME_VER=20251108
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

die()
{
	echo "ERROR: $*" >&2
	exit 1
}

SRC=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
VER=$(git -C "$SRC" show HEAD:src/common/Version.hxx |
	sed -n 's/.*STELLA_VERSION = "\(.*\)";.*/\1/p')
[ -n "$VER" ] || die "no STELLA_VERSION in src/common/Version.hxx"
if git -C "$SRC" rev-parse -q --verify "refs/tags/$VER^{commit}" >/dev/null; then
	REF="$VER"
else
	REF=HEAD
fi
WORKDIR=${WORKDIR:-$HOME/src/SDL/stella-appimage}
OUTDIR=${OUTDIR:-$PWD}
BUILD="$WORKDIR/build-$VER"
APPDIR="$BUILD/AppDir"
OUT="$OUTDIR/Stella-$VER-$ARCH.AppImage"
JOBS=$(nproc)
DEB=${DEB:-1}

for tool in git cmake gcc-13 g++-13 make patchelf readelf objdump sha256sum wget \
		$([ "$DEB" = 1 ] && echo dpkg-buildpackage); do
	command -v "$tool" >/dev/null || die "'$tool' not found"
done

# Download a file once into the cache, check its checksum and print its path
fetch()
{
	url="$1"
	file="$WORKDIR/dl/$(basename "$url")"
	mkdir -p "$WORKDIR/dl"
	if [ ! -f "$file" ]; then
		wget -q -O "$file.part" "$url"
		mv "$file.part" "$file"
	fi
	echo "$2  $file" | sha256sum -c --quiet - >&2 || die "checksum mismatch: $file"
	echo "$file"
}

# Print the libraries a binary links directly
needed()
{
	readelf -d "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'
}

# Fail if a binary links any library outside the allowed list
check_needed()
{
	allowed=" $(echo $2) "
	for lib in $(needed "$1"); do
		case "$allowed" in
			*" $lib "*) ;;
			*) die "$(basename "$1") links $lib, which is not in the allowed list" ;;
		esac
	done
}

# Print the highest version of a symbol prefix (GLIBC_, GLIBCXX_) a binary needs
max_version()
{
	objdump -T "$1" | grep -o "$2[0-9.]*" | sort -uV | tail -n 1
}

echo "Building Stella $VER from $([ "$REF" = HEAD ] && echo "HEAD (no tag $VER)" || echo "tag $REF")"
if [ "$REF" = HEAD ] && [ -n "$(git -C "$SRC" status --porcelain --untracked-files=no)" ]; then
	echo "WARNING: uncommitted changes are not included"
fi

rm -rf "$BUILD"
mkdir -p "$BUILD/stella" "$APPDIR" "$OUTDIR"

echo "Building SDL $SDL_VER ..."
# Build from a private copy, so a given SDL_SRC is never touched
if [ -z "${SDL_SRC:-}" ]; then
	tarball=$(fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL3-$SDL_VER.tar.gz" "$SDL_SHA256")
	tar -xzf "$tarball" -C "$BUILD"
else
	cp -a "$SDL_SRC" "$BUILD/SDL3-$SDL_VER"
fi
SDL_SRC="$BUILD/SDL3-$SDL_VER"
sdl_found=$(sed -n 's/^#define SDL_\(MAJOR\|MINOR\|MICRO\)_VERSION *\([0-9]*\)/\2/p' "$SDL_SRC/include/SDL3/SDL_version.h" | paste -sd.)
[ "$sdl_found" = "$SDL_VER" ] || die "SDL_SRC is SDL $sdl_found, expected $SDL_VER"

# SDL_DEPS_SHARED makes SDL dlopen every display and audio library from the
# user's system, so a missing one only disables that backend
CC=gcc-13 cmake -S "$SDL_SRC" -B "$BUILD/sdl" -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_INSTALL_PREFIX="$BUILD/sdl-prefix" -DCMAKE_INSTALL_LIBDIR=lib \
	-DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_DEPS_SHARED=ON
cmake --build "$BUILD/sdl" -j "$JOBS"
cmake --install "$BUILD/sdl"

sdl_config=$(find "$BUILD/sdl" -name SDL_build_config.h | head -n 1)
for def in SDL_VIDEO_DRIVER_X11_DYNAMIC SDL_VIDEO_DRIVER_WAYLAND_DYNAMIC \
		SDL_VIDEO_DRIVER_WAYLAND_DYNAMIC_LIBDECOR SDL_VIDEO_DRIVER_KMSDRM_DYNAMIC \
		SDL_AUDIO_DRIVER_PIPEWIRE_DYNAMIC SDL_AUDIO_DRIVER_PULSEAUDIO_DYNAMIC \
		SDL_AUDIO_DRIVER_ALSA_DYNAMIC SDL_UDEV_DYNAMIC SDL_LIBUSB_DYNAMIC; do
	grep -q "^#define $def " "$sdl_config" || die "SDL was configured without $def"
done

# Export the Stella source to a directory; the exported tree has no .git, so
# stamp the build number there
export_stella()
{
	mkdir -p "$1"
	git -C "$SRC" archive "$REF" | tar -x -C "$1"
	printf '#define STELLA_BUILD_INCLUDED\nstatic constexpr std::string_view STELLA_BUILD_NUMBER = "%s";\n' \
		"$(git -C "$SRC" rev-list --count "$REF")" > "$1/src/common/VersionBuild.hxx"
}

echo "Building Stella $VER ..."
export_stella "$BUILD/stella"

(
	cd "$BUILD/stella"
	export STELLA_BUILD_ROOT="$BUILD"
	export PKG_CONFIG_PATH="$BUILD/sdl-prefix/lib/pkgconfig"
	CC=gcc-13 CXX=g++-13 CXXFLAGS="-O2 -pipe" ./configure --prefix=/usr --enable-release
	! grep -q 'march=native' config.mak || die "config.mak uses -march=native"
	make -j "$JOBS"
	make install DESTDIR="$APPDIR"
)

echo "Assembling the AppDir ..."
mkdir -p "$APPDIR/usr/lib"
cp -L "$BUILD/sdl-prefix/lib/libSDL3.so.0" "$APPDIR/usr/lib/"
strip --strip-unneeded "$APPDIR/usr/lib/libSDL3.so.0"
strip "$APPDIR/usr/bin/stella"
# RPATH (not RUNPATH), so the bundled SDL wins over LD_LIBRARY_PATH
patchelf --force-rpath --set-rpath '$ORIGIN/../lib' "$APPDIR/usr/bin/stella"

cp "$APPDIR/usr/share/applications/stella.desktop" "$APPDIR/"
cp "$APPDIR/usr/share/icons/hicolor/128x128/apps/stella.png" "$APPDIR/"
ln -s stella.png "$APPDIR/.DirIcon"
ln -s usr/bin/stella "$APPDIR/AppRun"

check_needed "$APPDIR/usr/lib/libSDL3.so.0" "libc.so.6 libm.so.6 ld-linux-x86-64.so.2"
check_needed "$APPDIR/usr/bin/stella" "libSDL3.so.0 libpng16.so.16 libsqlite3.so.0 libz.so.1 \
	libstdc++.so.6 libm.so.6 libgcc_s.so.1 libc.so.6 ld-linux-x86-64.so.2"

echo "Creating $(basename "$OUT") ..."
tool=$(fetch "https://github.com/AppImage/appimagetool/releases/download/$TOOL_VER/appimagetool-$ARCH.AppImage" "$TOOL_SHA256")
runtime=$(fetch "https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_VER/runtime-$ARCH" "$RUNTIME_SHA256")
# Unpack appimagetool so that it runs without FUSE
tooldir="$WORKDIR/appimagetool-$TOOL_VER"
if [ ! -x "$tooldir/AppRun" ]; then
	rm -rf "$tooldir" "$WORKDIR/squashfs-root"
	chmod +x "$tool"
	(cd "$WORKDIR" && "$tool" --appimage-extract >/dev/null)
	mv "$WORKDIR/squashfs-root" "$tooldir"
fi

rm -f "$OUT"
ARCH=$ARCH "$tooldir/AppRun" --no-appstream --runtime-file "$runtime" "$APPDIR" "$OUT"

if [ "$DEB" = 1 ]; then
	echo "Building the deb ..."
	debsrc="$BUILD/deb/stella-$VER"
	export_stella "$debsrc"
	debver=$(cd "$debsrc" && dpkg-parsechangelog -S Version)
	(
		cd "$debsrc"
		STELLA_SDL_PREFIX="$BUILD/sdl-prefix" CC=gcc-13 CXX=g++-13 \
			dpkg-buildpackage -b -us -uc -Ppkg.stella.local-sdl
	)
	! grep -q 'march=native' "$debsrc/config.mak" || die "the deb build uses -march=native"
	DEBOUT="$OUTDIR/stella_${debver}_$(dpkg-architecture -q DEB_HOST_ARCH).deb"
	cp "$BUILD/deb/$(basename "$DEBOUT")" "$DEBOUT"
fi

echo
echo "Bundled:"
echo "  stella        $(needed "$APPDIR/usr/bin/stella" | paste -sd' ')"
echo "  libSDL3.so.0  $(needed "$APPDIR/usr/lib/libSDL3.so.0" | paste -sd' ')"
echo "Needs from the user's system:"
echo "  $(max_version "$APPDIR/usr/bin/stella" GLIBC_)" \
	"(libSDL3: $(max_version "$APPDIR/usr/lib/libSDL3.so.0" GLIBC_)), " \
	"$(max_version "$APPDIR/usr/bin/stella" GLIBCXX_)"
ls -l "$OUT"
if [ "$DEB" = 1 ]; then
	echo
	echo "Deb depends: $(dpkg-deb -f "$DEBOUT" Depends)"
	[ "$debver" = "$VER" ] || echo "WARNING: debian/changelog is at $debver, not $VER"
	ls -l "$DEBOUT"
fi
