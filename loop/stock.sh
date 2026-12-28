# On the frame, as root: stop our program and start Android again.
D=/data/local/tmp/fr
BL=/sys/class/backlight/rk28_bl
if [ -f $D/pid ]; then
    P=$(cat $D/pid)
    case "$(cat /proc/$P/cmdline 2>/dev/null)" in $D/app*) kill -9 $P ;; esac
    rm $D/pid
fi
[ -f $D/brightness ] && cat $D/brightness > $BL/brightness
start surfaceflinger
start
echo frloop > /sys/power/wake_unlock
