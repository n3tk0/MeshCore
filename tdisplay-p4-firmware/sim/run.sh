#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Builds the simulator, runs the tests and puts the screens in sim/out (one PNG per screen and four overview sheets).
set -e
cd "$(dirname "$0")"
mkdir -p out
[ out/vitosha.l2m -nt data/vitosha.l2m.gz ] || gunzip -c data/vitosha.l2m.gz > out/vitosha.l2m
python3 gen_img.py out
[ -f out/codec2.a ] || (mkdir -p out/c2 && cd out/c2 && gcc -O2 -w '-DGIT_HASH="sim"' -DCODEC2_MODE_EN_DEFAULT=0 -DCODEC2_MODE_3200_EN=1 -DCODEC2_MODE_1600_EN=1 -I../../../lib/codec2/src -c ../../../lib/codec2/src/*.c && ar rcs ../codec2.a *.o)
for f in ../core/Canvas ../core/MsgStore ../core/App ../core/AppSetup ../core/AppTools ../core/AppRepeater ../core/Learn ../core/Theme ../core/BatLog ../core/Lang ../core/Voice ../core/MapFile ../core/Garmin ../core/MapView ../core/Router ../core/AppMap ../core/AppDevice ../core/AppExtra ../core/AppMenu ../core/AppTeam ../core/AppBoard ../core/AppSurvey ../core/Heights ../core/Qr ../core/Web ../core/Orbits ../core/Backup ../core/Spare ../core/RepUpdate ../core/AppUpdate ./sim ./voice; do
  o=out/$(basename $f).o
  [ "$o" -nt "$f.cpp" ] && [ "$o" -nt ../core/App.h ] && [ "$o" -nt ../core/MsgStore.h ] && [ "$o" -nt ../core/BatLog.h ] && [ "$o" -nt ../core/Canvas.h ] && [ "$o" -nt ../core/MapFile.h ] && [ "$o" -nt ../core/Garmin.h ] && [ "$o" -nt ../core/MapView.h ] && [ "$o" -nt ../core/Router.h ] && [ "$o" -nt ../core/assets.h ] && [ "$o" -nt ../core/emoji.h ] && [ "$o" -nt ../core/Voice.h ] && [ "$o" -nt ../core/Backup.h ] && [ "$o" -nt ../core/Spare.h ] && [ "$o" -nt ../core/RepUpdate.h ] && [ "$o" -nt ../core/Saver.h ] && [ "$o" -nt ../core/Sky.h ] && [ "$o" -nt ../core/Orbits.h ] && [ "$o" -nt ../core/AirDay.h ] && [ "$o" -nt ../core/Qr.h ] && [ "$o" -nt ../core/Web.h ] && [ "$o" -nt ../core/Heights.h ] && [ "$o" -nt ../core/Menu.h ] || g++ -std=c++17 -g -O1 -Wall -Wextra -I../lib/codec2/src -fsanitize=address,undefined -c $f.cpp -o $o || { rm -f $o; touch out/broken; } &
done
wait
[ ! -e out/broken ] || { rm -f out/broken; echo "it does not compile"; exit 1; }
g++ -fsanitize=address,undefined out/*.o out/codec2.a -lcrypto -lm -o out/sim
# the update of a repeater, against the repeater's own code: from the repository around this folder
M=${MESHCORE:-$PWD/../..}
[ -f "$M/src/helpers/LoraOta.h" ] || { echo "no MeshCore in $M: set MESHCORE"; exit 1; }
mkdir -p out/ota/inc
: > out/ota/inc/SHA256.h
(for f in detools heatshrink_decoder; do gcc -O1 -w -I"$M/lib/detools/src" -c "$M/lib/detools/src/$f.c" -o out/ota/$f.o || exit 1; done
g++ -std=c++17 -g -O1 -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations -fsanitize=address,undefined "-DLORAOTA=\"$M/src/helpers/LoraOta.h\"" -Iout/ota/inc -I"$M/lib/detools/src" -I../lib/codec2/src update.cpp ../core/RepUpdate.cpp ../core/Delta.cpp ../core/UpSource.cpp ../core/Voice.cpp out/ota/*.o out/codec2.a -lcrypto -lm -o out/ota/update && ./out/ota/update) > out/ota/log 2>&1 &
rm -f out/*.ppm out/*.png
for i in 0 1 2 3 4; do ./out/sim out $i > out/log$i 2>&1 & done
wait
# the same with larger letters, each size in a folder of its own: out/s1..s3
for k in 1 2 3; do
  mkdir -p out/s$k; rm -f out/s$k/*.ppm; cp out/*.img out/*.l2m out/s$k/
  for i in 1 2 3 4; do ./out/sim out/s$k $i $k > out/s$k/log$i 2>&1 & done
  wait
done
wait
# the narrower TFT, 270x584 points, with the usual letters
mkdir -p out/tft; rm -f out/tft/*.ppm; cp out/*.img out/*.l2m out/tft/
for i in 1 2 3 4; do ./out/sim out/tft $i 0 tft > out/tft/log$i 2>&1 & done
wait
cat out/log? out/s?/log? out/tft/log? out/ota/log
python3 sheet.py out
! grep -q 'runtime error' out/log? out/s?/log? out/tft/log? && [ "$(grep -c '^part .: all passed$' out/s?/log? out/tft/log? | grep -c ':1$')" = 16 ] && [ "$(grep -c '^part .: all passed$' out/log? | grep -c ':1$')" = 5 ] && grep -q '^update: all passed$' out/ota/log && echo "all passed" || { echo FAILED; exit 1; }
