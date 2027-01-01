#!/bin/sh
#
# Creates a Stella disk image (dmg) from the command line.
# usage:
#    Create_build.sh <version>
#
# The result will be a file called ~/Desktop/Stella-<ver>-macos.dmg

if [ $# != 1 ]; then
	echo "usage: Create_build.sh version"
	exit 0
fi

VER="$1"
DMG="Stella-${VER}-macos.dmg"
DISK="/Volumes/Stella"
DEST=~/Desktop/${DMG}
BUILD="DerivedData/release"
APP="${BUILD}/Build/Products/Release/Stella.app"

# Link-time optimization is only used here, since it makes linking much slower.
# The separate build directory keeps the one used by Xcode intact.
echo "Building universal application with LTO (this takes several minutes) ..."
xcodebuild -project stella.xcodeproj -scheme Stella -configuration Release \
  -destination 'generic/platform=macOS' -derivedDataPath "${BUILD}" \
  -quiet LLVM_LTO=YES build || exit 1

echo "Creating ${DMG} file ..."
gunzip -c template.dmg.gz > "${DMG}"

echo "Mounting ${DMG} file ..."
hdiutil attach "${DMG}"

echo "Copying documentation ..."
ditto ../../../Announce.txt ../../../Changes.txt ../../../Copyright.txt ../../../License.txt ../../../README.md ../../../Todo.txt "${DISK}"

echo "Copying application ..."
ditto "${APP}" "${DISK}/Stella.app"

echo "Updating modification times ..."
touch "${DISK}"/Stella.app "${DISK}"/*.txt

echo "Ejecting ${DMG} ..."
hdiutil eject "${DISK}"

if [ -f "${DEST}" ]; then
	echo "Removing duplicate image found on desktop ..."
  rm -f "${DEST}"
fi

echo "Compressing image, moving to Desktop ..."
hdiutil convert "${DMG}" -format UDZO -imagekey zlib-level=9 -o "${DEST}"
rm -f "${DMG}"
