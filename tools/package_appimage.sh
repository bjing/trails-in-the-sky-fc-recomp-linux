#!/bin/sh
# A self-contained AppImage of the Linux program: the libraries and fonts it
# needs, carried with it. Nothing is compiled; an already built program is
# repackaged, in a Debian 13 container (the system the release is built for).
#
#   tools/package_appimage.sh PROGRAM VERSION [out folder]
#
# PROGRAM is trails-portable, or a release's ...-linux-x86_64.tar.gz. Needs
# podman or docker, and the network.
#
# Left to the player's system: glibc (2.38 or newer), libstdc++, and OpenGL ES,
# EGL and Vulkan, which belong with the graphics driver.
set -eu

if [ "${1:-}" != --inside ]; then
  [ $# -ge 2 ] || { echo "usage: $0 PROGRAM VERSION [out folder]" >&2; exit 1; }
  ROOT=$(cd "$(dirname "$0")/.." && pwd)
  IN=$(realpath "$1")
  mkdir -p "${3:-$ROOT/dist}"
  OUT=$(realpath "${3:-$ROOT/dist}")
  ENGINE=$(command -v podman || command -v docker) || { echo "needs podman or docker" >&2; exit 1; }
  OWNER=
  case "$ENGINE" in *docker) OWNER="$(id -u):$(id -g)" ;; esac
  # label=disable: read these under SELinux without relabelling them
  exec "$ENGINE" run --rm --security-opt label=disable -e OWNER="$OWNER" \
    -v "$ROOT:/src:ro" -v "$IN:/in:ro" -v "$OUT:/out" \
    docker.io/library/debian:13 sh /src/tools/package_appimage.sh --inside "$2"
fi

VERSION=$2
TOOL=1-alpha-20251107-1
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -qq -y --no-install-recommends ca-certificates curl file \
  libsdl2-2.0-0 libsdl2-ttf-2.0-0 libgles2 libegl1 libvulkan1 libvorbisfile3 \
  libavformat61 libavcodec61 libswscale8 libswresample5 libavutil59 \
  fonts-liberation >/dev/null

mkdir -p /work/AppDir/usr/lib/trails/bin /work/AppDir/usr/share/fonts/liberation /work/AppDir/usr/share/doc/trails
cd /work

if tar -tzf /in >/dev/null 2>&1; then
  tar -xzf /in trails-portable
else
  cp /in trails-portable
fi
chmod +x trails-portable

cp /usr/share/fonts/truetype/liberation/*.ttf AppDir/usr/share/fonts/liberation/
cp /usr/share/doc/fonts-liberation/copyright AppDir/usr/share/doc/trails/fonts-liberation.copyright
cp /src/LICENSE /src/THIRD_PARTY_NOTICES.md AppDir/usr/share/doc/trails/

# The program asks fc-match for its fonts (pcrecomp's gdidc.c), always as
#   fc-match -f '%{file}' 'Liberation Sans:style=Bold Italic'
# This one, first in its PATH, answers with the fonts carried here.
cat > AppDir/usr/lib/trails/bin/fc-match <<'EOF'
#!/bin/sh
fonts=$(dirname "$0")/../../../share/fonts/liberation
family=$(printf %s "${3%%:*}" | tr -d ' ')
style=$(printf %s "${3#*:style=}" | tr -d ' ')
printf %s "$fonts/$family-$style.ttf"
EOF
chmod +x AppDir/usr/lib/trails/bin/fc-match

cat > AppRun <<'EOF'
#!/bin/sh
here=$(dirname "$(readlink -f "$0")")
export PATH="$here/usr/lib/trails/bin:$PATH"
# The program looks for the game where it is run from, then beside itself,
# which in an AppImage is inside the image: here, beside the .AppImage file.
# Not when a folder was named (--game, as RecompLauncher does).
case " $*" in
  *" --game"*|*" --check-game"*) ;;
  *) if [ ! -f ed6_win_DX9.exe ] && [ -n "${APPIMAGE:-}" ]; then
       beside=$(dirname "$APPIMAGE")
       if [ -f "$beside/ed6_win_DX9.exe" ]; then cd "$beside" || exit 1; fi
     fi ;;
esac
exec "$here/usr/bin/trails-portable" "$@"
EOF
chmod +x AppRun

cat > trails-fc-recomp.desktop <<'EOF'
[Desktop Entry]
Type=Application
Name=Trails in the Sky FC Recompiled
Exec=trails-portable
Icon=trails-fc-recomp
Categories=Game;
Terminal=false
EOF
cat > trails-fc-recomp.svg <<'EOF'
<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">
  <rect width="256" height="256" rx="48" fill="#2b5f9e"/>
  <path d="M48 196 C110 170 70 130 140 112 S190 76 208 52" fill="none" stroke="#fff" stroke-width="20" stroke-linecap="round" stroke-dasharray="4 36"/>
</svg>
EOF

curl -fsSL -o linuxdeploy "https://github.com/linuxdeploy/linuxdeploy/releases/download/$TOOL/linuxdeploy-x86_64.AppImage"
chmod +x linuxdeploy
# APPIMAGE_EXTRACT_AND_RUN: no FUSE in a container. NO_STRIP: linuxdeploy's
# strip is too old for Debian 13's libraries.
export APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1
export LDAI_OUTPUT="trails-fc-recomp-$VERSION-linux-x86_64.AppImage"
./linuxdeploy --appdir AppDir --executable trails-portable \
  --desktop-file trails-fc-recomp.desktop --icon-file trails-fc-recomp.svg \
  --custom-apprun AppRun \
  --exclude-library 'libvulkan.so*' --exclude-library 'libGLESv2.so*' --exclude-library 'libEGL.so*' \
  --output appimage

cp "$LDAI_OUTPUT" /out/
if [ -n "${OWNER:-}" ]; then chown "$OWNER" "/out/$LDAI_OUTPUT"; fi
echo "made $LDAI_OUTPUT"
