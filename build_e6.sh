#!/bin/bash
# Builds and signs all-in-one Nokia E6 (640x480 VGA, Symbian Anna/Belle + S60v3/v5) SISX
set -e
cd "$(dirname "$0")"
ROOT=$(pwd)
. ~/symbian/env.sh
CERT=/home/df/airstrike-port/symbian/sis/selfsigned.cer
KEY=/home/df/airstrike-port/symbian/sis/selfsigned.key
E=${EPOCROOT%/}/epoc32

MMP="$ROOT/symbian/group/re4z.mmp"
cp "$MMP" "$MMP.bak"
trap 'mv -f "$MMP.bak" "$MMP"' EXIT
echo "MACRO           E6_VGA" >> "$MMP"

# Ensure re4zgl.lib is up to date
if [ ! -f "$E/release/armv5/urel/re4zgl.lib" ]; then
    OPT=-O3 ./clangobj.sh port/gl.c symbian/gl_vfp.o
    OPT=-O3 FPU="-mfloat-abi=soft -mfpu=none" EXTRA="-DGL_SOFT" ./clangobj.sh port/gl.c symbian/gl_soft.o
    OPT=-O2 FPU="-mfloat-abi=soft -mfpu=none" ./clangobj.sh port/snd.c symbian/snd.o
    mkdir -p $E/release/armv5/urel
    arm-none-symbianelf-ar rcs $E/release/armv5/urel/re4zgl.lib symbian/gl_vfp.o symbian/gl_soft.o symbian/snd.o
fi

rm -f $E/release/gcce/urel/re4z.exe
(cd symbian/group; bldmake bldfiles; abld clean gcce urel; abld build gcce urel) > symbian/build_e6.log 2>&1 || true
grep -iE "error|undefined ref|warning: cannot" symbian/build_e6.log | head -40 || true
[ -f $E/release/gcce/urel/re4z.exe ] || { echo "E6 build failed, see symbian/build_e6.log"; exit 1; }

STAGE="$ROOT/symbian/sis/gamedata"
mkdir -p "$STAGE"
cp -f "raw/Re4 Mobile/bio4_brew.mod" "$STAGE/"
cp -f "raw/Re4 Mobile/"*.h2z "$STAGE/"
python3 "$ROOT/translate_en.py" "$STAGE"

cat > symbian/sis/re4z_e6.pkg <<P
&EN
#{"Resident Evil 4 Zeebo (E6 VGA)"},(0xE0A7B007),1,0,0
%{"Dafidz ID"}
:"Dafidz ID"
[0x102032BE], 0, 0, 0, {"S60ProductID"}
[0x102752AE], 0, 0, 0, {"S60ProductID"}
[0x1028315F], 0, 0, 0, {"S60ProductID"}
[0x20022E6D], 0, 0, 0, {"Symbian^3ProductID"}
"$E/release/gcce/urel/re4z.exe" - "!:\\sys\\bin\\re4z.exe"
"$E/data/z/resource/apps/re4z.rsc" - "!:\\resource\\apps\\re4z.rsc"
"$E/data/z/resource/apps/re4z_aif.mbm" - "!:\\resource\\apps\\re4z_aif.mbm"
"$E/data/z/private/10003a3f/apps/re4z_reg.rsc" - "!:\\private\\10003a3f\\import\\apps\\re4z_reg.rsc"
P

for f in "$STAGE"/bio4_brew.mod "$STAGE"/*.h2z; do
    bn=$(basename "$f")
    echo "\"$f\" - \"!:\\data\\re4z\\$bn\"" >> symbian/sis/re4z_e6.pkg
done

cd symbian/sis
makesis re4z_e6.pkg re4z_e6.sis
signsis re4z_e6.sis RE4_Zeebo_E6_640x480.sisx $CERT $KEY
rm -f re4z_e6.sis
mkdir -p "$ROOT/dist"
cp -f RE4_Zeebo_E6_640x480.sisx "$ROOT/dist/"
ls -lh "$ROOT/dist/RE4_Zeebo_S60v3.sisx" "$ROOT/dist/RE4_Zeebo_E6_640x480.sisx"
