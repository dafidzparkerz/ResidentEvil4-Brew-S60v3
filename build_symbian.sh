#!/bin/bash
# Builds and signs all-in-one symbian/sis/RE4_Zeebo_S60v3.sisx (executable + all game data bundled into !:\data\re4z\)
set -e
cd "$(dirname "$0")"
ROOT=$(pwd)
. ~/symbian/env.sh
CERT=/home/df/airstrike-port/symbian/sis/selfsigned.cer
KEY=/home/df/airstrike-port/symbian/sis/selfsigned.key
E=${EPOCROOT%/}/epoc32

OPT=-O3 ./clangobj.sh port/gl.c symbian/gl_vfp.o
OPT=-O3 FPU="-mfloat-abi=soft -mfpu=none" EXTRA="-DGL_SOFT" ./clangobj.sh port/gl.c symbian/gl_soft.o
OPT=-O2 FPU="-mfloat-abi=soft -mfpu=none" ./clangobj.sh port/snd.c symbian/snd.o
rm -f $E/release/armv5/urel/re4zgl.lib
mkdir -p $E/release/armv5/urel
arm-none-symbianelf-ar rcs $E/release/armv5/urel/re4zgl.lib symbian/gl_vfp.o symbian/gl_soft.o symbian/snd.o

rm -f $E/release/gcce/urel/re4z.exe
(cd symbian/group; bldmake bldfiles; abld clean gcce urel; abld build gcce urel) > symbian/build.log 2>&1 || true
grep -iE "error|undefined ref|warning: cannot" symbian/build.log | head -40 || true
[ -f $E/release/gcce/urel/re4z.exe ] || { echo "build failed, see symbian/build.log"; exit 1; }

# Stage game data into space-free directory and apply English translation patch
STAGE="$ROOT/symbian/sis/gamedata"
mkdir -p "$STAGE"
cp -f "raw/Re4 Mobile/bio4_brew.mod" "$STAGE/"
cp -f "raw/Re4 Mobile/"*.h2z "$STAGE/"
python3 "$ROOT/translate_en.py" "$STAGE"

cat > symbian/sis/re4z.pkg <<P
&EN
#{"Resident Evil 4 Zeebo"},(0xE0A7B007),1,0,0
%{"Port"}
:"Port"
[0x102032BE], 0, 0, 0, {"S60ProductID"}
[0x102752AE], 0, 0, 0, {"S60ProductID"}
"$E/release/gcce/urel/re4z.exe" - "!:\\sys\\bin\\re4z.exe"
"$E/data/z/resource/apps/re4z.rsc" - "!:\\resource\\apps\\re4z.rsc"
"$E/data/z/resource/apps/re4z_aif.mbm" - "!:\\resource\\apps\\re4z_aif.mbm"
"$E/data/z/private/10003a3f/apps/re4z_reg.rsc" - "!:\\private\\10003a3f\\import\\apps\\re4z_reg.rsc"
P

for f in "$STAGE"/bio4_brew.mod "$STAGE"/*.h2z; do
    bn=$(basename "$f")
    echo "\"$f\" - \"!:\\data\\re4z\\$bn\"" >> symbian/sis/re4z.pkg
done

cd symbian/sis
makesis re4z.pkg re4z.sis
signsis re4z.sis RE4_Zeebo_S60v3.sisx $CERT $KEY
rm -f re4z.sis
mkdir -p "$ROOT/dist"
cp -f RE4_Zeebo_S60v3.sisx "$ROOT/dist/"
ls -lh RE4_Zeebo_S60v3.sisx "$ROOT/dist/RE4_Zeebo_S60v3.sisx"
