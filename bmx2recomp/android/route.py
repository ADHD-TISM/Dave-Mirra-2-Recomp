"""route.py <level 0-7>: PAD_SCRIPT for Freeride in that level (cheat 7 unlocks them all; NOTES "Levels and cheats")"""
import sys
k=int(sys.argv[1]); ev=[]
def press(f,b,n=8): ev.append(f'{f}:{b}'); ev.append(f'{f+n}:-')
press(1000,'start'); press(1800,'start')
f=2400
for b in 'up left down right up up left right up down square'.split(): press(f,b,6); f+=14
f=2700
for _ in range(3): press(f,'up'); f+=40
for t in (2900,3300,3700,4100): press(t,'x')
for i in range(k): press(4400+i*40,'right')
press(4800,'x')
for t in (6000,6300,6600): press(t,'x')
f=6900
while f<9000: ev.append(f'{f}:up'); ev.append(f'{f+150}:up+x'); ev.append(f'{f+170}:up+square'); ev.append(f'{f+200}:left+up'); f+=230
print(','.join(ev))
