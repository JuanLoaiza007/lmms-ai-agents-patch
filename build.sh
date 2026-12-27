#!/bin/bash
# Downloads LMMS 1.2.2, applies LMMS-IA, compiles it and installs it beside the official one.
#   ./build.sh          compile and install
#   ./build.sh --test   compile and run the tests; installs nothing
#   ./build.sh --export store the edits made in build/lmms in patches/zz-lmms-ia.patch
set -e
cd "$(dirname "$(readlink -f "$0")")"
url=https://github.com/LMMS/lmms/releases/download/v1.2.2/lmms_1.2.2.tar.xz
sum=df74d9e938f1c3807e9941b11db4ccfe9450e23b723c82774de15b7666ac39f1bfdd8519231e28849f994628190ecc92fa05d55bbc0b50a4421f2d183e729028
prefix=${PREFIX:-$HOME/.local/opt/lmms-ia}

command -v lrelease >/dev/null || command -v lrelease-qt5 >/dev/null ||
  echo "Note: the Qt 5 translation tools (qt5-tools) are missing, so the menus will be in English"

mkdir -p build
[ -f build/lmms.tar.xz ] || { curl -fL "$url" -o build/lmms.tar.xz.part && mv build/lmms.tar.xz.part build/lmms.tar.xz; }
echo "$sum  build/lmms.tar.xz" | sha512sum -c --quiet
if [ "$1" = --export ]; then
  git -C build/lmms diff > patches/zz-lmms-ia.patch
  cat patches/*.patch | sha256sum > build/lmms/.patched
  exit
fi
state=$(cat patches/*.patch | sha256sum)
if [ "$(cat build/lmms/.patched 2>/dev/null)" != "$state" ]; then
  rm -rf build/lmms
  tar xf build/lmms.tar.xz -C build
  for patch in patches/[!z]*.patch; do patch -sNp1 -d build/lmms -i "$PWD/$patch"; done
  # a base to compare with, so --export knows what LMMS-IA changed
  git -C build/lmms init -q
  git -C build/lmms add -A
  git -C build/lmms -c user.name=base -c user.email=base@localhost commit -qm base
  patch -sNp1 -d build/lmms -i "$PWD/patches/zz-lmms-ia.patch"
  echo "$state" > build/lmms/.patched
fi
cp -u src/*.cpp build/lmms/src/core/
cp -u src/*.h build/lmms/include/
cmake -G Ninja -B build/out -S build/lmms -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
  -DCMAKE_INSTALL_PREFIX="$prefix" -DOpenGL_GL_PREFERENCE=GLVND -DWANT_QT5=ON -DWANT_SOUNDIO=OFF -DWANT_VST=OFF \
  -DLIVE_TEST_SOURCE="$PWD/tests/live.cpp" -Wno-dev > build/cmake.log || { tail -20 build/cmake.log; exit 1; }
jobs=$(( $(nproc) * 3 / 4 ))
nice cmake --build build/out -j "${jobs:-1}"

if [ "$1" = --test ]; then
  nice cmake --build build/out -j "${jobs:-1}" --target lmms-live-test
  python3 tests/roundtrip.py build/out/lmms build/lmms/data/projects
  tests/live.sh build/out build/lmms/data/projects/demos/Farbro-Tectonic.mmpz
  exit
fi

cmake --install build/out > build/install.log
mkdir -p ~/.local/bin ~/.local/share/applications
ln -sfn "$prefix/bin/lmms" ~/.local/bin/lmms-ia
cat > ~/.local/share/applications/lmms-ia.desktop <<DESKTOP
[Desktop Entry]
Type=Application
Name=LMMS-IA
Comment=LMMS with modular projects and live editing by agents
Exec=$prefix/bin/lmms %f
Icon=lmms
Categories=AudioVideo;Audio;Midi;
MimeType=application/x-lmms-project;
DESKTOP
echo "Installed: lmms-ia"
