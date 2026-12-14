# on the device: lv_run.sh <name> <script>: one scripted run off-screen, a shot every 100 frames from 4000 on
cd /data/local/tmp/b; mkdir -p lv.$1 dl.$1; cp /sdcard/Android/data/bmx2.test/files/SLUS_201.59 dl.$1/; printf "gamepad = 0\nvolume = 5\n" > dl.$1/bmx2.ini
GS_SHOT=/data/local/tmp/b/lv.$1 GS_SHOT_EVERY=100 GS_SHOT_FROM=4000 PAD_SCRIPT="$2" timeout 200 ./bmx2 ./libgame.so --turbo --no-window --scale 1 --frames 8600 --image /sdcard/Android/data/bmx2.test/files/disc.bin dl.$1 > lv.$1/log.txt 2>&1
echo "$1 rc $?"
