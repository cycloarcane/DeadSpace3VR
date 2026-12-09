#!/bin/sh
# Builds the one-click Windows installer: build/installer_stub.exe + payload from ../../dist/pkg -> dist/DS3VR-Setup-<ver>.exe
set -e
cd "$(dirname "$0")"; mkdir -p build
VER=${1:-0.1.0-alpha}
for d in kernel32 user32 advapi32 shell32; do llvm-dlltool -m i386 -d $d.def -l build/$d.lib -k; done
clang --target=i686-pc-windows-msvc -O2 -ffreestanding -fno-stack-protector -fno-builtin -c installer.c -o build/installer.obj
lld-link /nodefaultlib /entry:start /subsystem:windows /safeseh:no /out:build/installer_stub.exe build/installer.obj \
  build/kernel32.lib build/user32.lib build/advapi32.lib build/shell32.lib
P=../../dist/pkg
python3 pack.py build/installer_stub.exe ../../dist/DS3VR-Setup-$VER.exe \
  d3d9.dll=$P/d3d9.dll d3d9_dxvk.dll=$P/d3d9_dxvk.dll openvr_api.dll=$P/openvr_api.dll vr.ini=$P/vr.ini fp.on=$P/fp.on \
  "Uninstall DS3VR.bat=$P/uninstall.bat" DS3VR-README.md=$P/README.md DXVK-LICENSE.txt=$P/DXVK-LICENSE.txt \
  OPENVR-LICENSE.txt=$P/OPENVR-LICENSE.txt
