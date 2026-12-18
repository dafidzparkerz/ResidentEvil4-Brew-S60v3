#!/bin/bash
set -e
D=/home/df/tools/recomp-venv/lib/python3.10/site-packages/unicorn
gcc -O2 -g -Wall -Wno-unused-function -I$D/include brew_emu.c gl.c -o brew_emu $D/lib/libunicorn.so.2 -Wl,-rpath,$D/lib -lm
