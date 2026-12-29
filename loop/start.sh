# On the frame, as root: pause Android if needed, then swap in the new program.
# In our own OS there is no Android, and only the built-in copy is stopped.
# Android stays paused until stock.sh runs or the frame is power cycled.
D=/data/local/tmp/fr
BL=/sys/class/backlight/rk28_bl
trap '' HUP
exec > $D/loop.log 2>&1
chmod 644 $D/loop.log

if [ -f $D/pid ]; then
    P=$(cat $D/pid)
    # Only stop it if that process is still our own program.
    case "$(cat /proc/$P/cmdline 2>/dev/null)" in $D/app*) kill -9 $P ;; esac
    rm $D/pid
fi

if [ "$(getprop ro.frameos)" = 1 ]; then
    setprop ctl.stop frameos # the built-in copy; "setprop ctl.start frameos" or a restart brings it back
    echo "our own OS, no Android"
elif [ "$(getprop init.svc.zygote)" != stopped ]; then
    cat $BL/brightness > $D/brightness
    echo frloop > /sys/power/wake_lock
    stop
    stop surfaceflinger
    stop bootanim
    sleep 1
    cat $BL/max_brightness > $BL/brightness
    echo "android paused"
else
    echo "android already paused"
fi

mv $D/app.new $D/app
chmod 755 $D/app
$D/app "$@" > $D/app.log 2>&1 &
APP=$!
echo $APP > $D/pid
chmod 644 $D/app.log $D/pid
echo "started $APP"
wait $APP
CODE=$?
# If a newer program has replaced this one, its log is not ours to write to.
[ "$(cat $D/pid 2>/dev/null)" = "$APP" ] && echo "exit code $CODE" >> $D/app.log
