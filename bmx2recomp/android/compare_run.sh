# run on the device: compare_run.sh <folder of bmx2> <frames> <name> [VAR=value ...]: the scripted Woodward ride, EE memory dumped at the end
cd /data/local/tmp/b; a=$1; n=$2; o=$3; shift 3
rm -rf run.$o; mkdir run.$o; cp d/SLUS_201.59 run.$o/; printf "gamepad = 0\nvolume = 5\n" > run.$o/bmx2.ini
P='1000:start,1010:-,2600:x,2610:-,3000:x,3010:-,3400:x,3410:-,4000:x,4010:-,4400:x,4410:-,4800:x,4810:-,5200:x,5210:-,5600:x,5610:-,7000:x,7010:-,7300:x,7310:-,7600:x,7610:-,7900:up'
time env PAD_SCRIPT="$P" EE_DUMP=/data/local/tmp/b/run.$o/ee.bin "$@" ./$a/bmx2 ./$a/libgame.so --turbo --no-window --frames $n --image /data/local/tmp/b/disc.bin run.$o > run.$o/log.txt 2>&1
echo "rc $?"; sha256sum run.$o/ee.bin; tail -13 run.$o/log.txt
