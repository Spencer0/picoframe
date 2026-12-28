# Runs on the frame as root. Pauses Android, runs pixels, always starts Android again.
# Kept as a file because this frame's `su 0 sh -c '...'` drops the quoted arguments.
D=/data/local/tmp/fr
BL=/sys/class/backlight/rk28_bl
trap '' HUP
exec > $D/log 2>&1
chmod 644 $D/log
echo "adbd before: $(getprop init.svc.adbd)"
OLD=$(cat $BL/brightness)
echo "brightness $OLD of $(cat $BL/max_brightness)"
echo frtest > /sys/power/wake_lock

stop
stop surfaceflinger
stop bootanim
sleep 1
for s in zygote surfaceflinger bootanim adbd; do echo "$s: $(getprop init.svc.$s)"; done
cat $BL/max_brightness > $BL/brightness

$D/pixels ${1:-45}
echo "exit code $?"

echo $OLD > $BL/brightness
start surfaceflinger
start
echo frtest > /sys/power/wake_unlock
echo "android restarting"
