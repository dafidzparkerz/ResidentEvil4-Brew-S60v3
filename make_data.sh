#!/bin/bash
# Prepares dist/re4z/ (copy to E:\data\re4z on the S60v3 phone) and dist/RE4_Zeebo_S60v3.sisx
set -e
cd "$(dirname "$0")"
mkdir -p dist/re4z/udata
cp -f "raw/Re4 Mobile/bio4_brew.mod" dist/re4z/
cp -f "raw/Re4 Mobile/"*.h2z dist/re4z/
if [ -f symbian/sis/RE4_Zeebo_S60v3.sisx ]; then
    cp -f symbian/sis/RE4_Zeebo_S60v3.sisx dist/
fi
ls -lh dist/ dist/re4z/
