#!/bin/bash
# clangobj.sh <in.c> <out.o> : compiles with the NDK's clang for ARM11 + VFP and makes the object readable for the old Symbian linker
set -e; C=~/Android/Sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin; D=$(dirname "$(readlink -f "$0")")
$C/clang --target=armv6-none-eabi -mcpu=arm1136jf-s -marm ${FPU:--mfloat-abi=softfp -mfpu=vfp2} -mno-unaligned-access -ffreestanding -fno-strict-aliasing -fomit-frame-pointer -fno-vectorize -fno-slp-vectorize -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-exceptions -fno-math-errno -fno-addrsig -fno-ident -w ${OPT:--O2} ${EXTRA:-} -c "$1" -o "$2.tmp"
$C/llvm-objcopy -R .ARM.exidx -R .rel.ARM.exidx -R .ARM.attributes -R .note.GNU-stack -R .comment "$2.tmp" "$2"; rm "$2.tmp"
python3 -I - "$2" <<'P'
import sys,struct
f=sys.argv[1]; d=bytearray(open(f,'rb').read()); struct.pack_into('<I',d,36,0x04000000)
so,=struct.unpack_from('<I',d,32); n,=struct.unpack_from('<H',d,48)
for i in range(n):
    s=list(struct.unpack_from('<10I',d,so+40*i))
    if s[1]==9:
        s[2]&=~0x40; struct.pack_into('<10I',d,so+40*i,*s)
        for o in range(s[4],s[4]+s[5],8):
            a,r=struct.unpack_from('<2I',d,o); t=r&255
            if t in(28,29): struct.pack_into('<I',d,o+4,r&~255|1)            # CALL, JUMP24 -> PC24
            elif t!=2: raise SystemExit('relocation %d'%t)
open(f,'wb').write(d)
P
