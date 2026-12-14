# on the device: pic_run.sh <frames> <name> [VAR=value ...] [-- bmx2 arguments]: the scripted ride drawn off-screen; log and shots in pic.<name>
cd /data/local/tmp/b; n=$1; o=$2; shift 2; E=
while [ $# -gt 0 ] && [ "$1" != -- ]; do E="$E $1"; shift; done; [ "$1" = -- ] && shift
rm -rf pic.$o d; mkdir pic.$o d; cp /sdcard/Android/data/bmx2.test/files/SLUS_201.59 d/; printf "gamepad = 0\nvolume = 5\n" > d/bmx2.ini
P='1000:start,1010:-,2600:x,2610:-,3000:x,3010:-,3400:x,3410:-,4000:x,4010:-,4400:x,4410:-,4800:x,4810:-,5200:x,5210:-,5600:x,5610:-,7000:x,7010:-,7300:x,7310:-,7600:x,7610:-,7900:up'
env PAD_SCRIPT="$P" GS_SHOT=/data/local/tmp/b/pic.$o $E ./bmx2 ./libgame.so --no-window --frames $n --image /sdcard/Android/data/bmx2.test/files/disc.bin "$@" d > pic.$o/log.txt 2>&1
echo rc $?; grep -E '^gs: .*(wall|busy|per frame|batches,|downloads|since|GPU|selfcop)|^frames|^gst: .*waits|shader|error' pic.$o/log.txt
