# On the frame, as root. Writes startup slots, and never any other partition.
#   slot.sh recovery check|write MD5   slot.img into the recovery slot
#   slot.sh boot check|write MD5       slot.img into the main slot, used at every power-on
# The main slot is only written while Linux runs from the recovery slot, so there is a way back
# that has just been seen working. Or with the same image as the recovery slot, or Frameo's original.
D=/data/local/tmp/fr
F=$D/slot.img
FRAMEO=1b632f0ec3e843622b8d39dd4e9aa4fd
sum() { md5sum | cut -c1-32; }
fail() { echo "NOT WRITTEN: $1"; exit 1; }

# Partition numbers differ between Frameo and our OS. So go by name, then check that
# the place on the storage chip is right. Sets P.
find_slot() {
    case $1 in
        recovery) START=114688; SIZE=65536 ;;
        boot) START=90112; SIZE=24576 ;;
        *) fail "unknown slot" ;;
    esac
    L=$(ls -l /dev/block/platform/1021c000.rksdmmc/by-name/$1)
    P=${L##*-> }
    DEV=${P#/dev/block/}
    [ -b "$P" ] || fail "cannot find the $1 slot"
    [ "$(cat /sys/class/block/$DEV/size)" = $SIZE ] || fail "the $1 slot has the wrong size"
    [ "$(cat /sys/class/block/$DEV/start)" = $START ] || fail "the $1 slot is not where the partition map says"
}

[ "$(cat $F | sum)" = "$3" ] || fail "the image arrived damaged"
[ "$(dd if=$F bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "not a startup image"
N=$(($(stat -c %s $F) / 16384))
started_from_recovery() { # its partition is number 7 then, and 6 when the main slot started
    find_slot recovery
    [ "$DEV" = mmcblk0p7 ]
}
if [ "$1" = boot ] && started_from_recovery; then
    [ "$(dd if=$P bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "the recovery slot is empty"
    echo "Linux runs from the recovery slot"
elif [ "$1" = boot ] && [ "$3" != $FRAMEO ]; then
    find_slot recovery
    [ "$(dd if=$P bs=16384 count=$N 2>/dev/null | sum)" = "$3" ] || fail "start Linux from the recovery slot first (adb reboot recovery)"
    echo "the recovery slot holds the same image"
fi
find_slot $1
[ $N -gt 100 ] && [ $N -le $((SIZE / 32)) ] || fail "wrong size"
[ "$(dd if=$P bs=16384 2>/dev/null | sum)" = $FRAMEO ] && echo "the $1 slot holds Frameo's startup, same as the backup"
echo "$1 slot is $P, now holds $(dd if=$P bs=16384 count=$N 2>/dev/null | sum), image is $3, $N blocks"
# Frameo puts the original recovery back at startup. Let it finish first.
i=0
while [ "$(getprop init.svc.flash_recovery)" = running ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
[ $i -lt 60 ] || fail "Frameo is still busy with the recovery slot"
if [ "$2" != write ]; then echo "SLOT OK (checked only, nothing written)"; exit 0; fi

dd if=$F of=$P bs=16384 2>/dev/null
sync
echo 3 > /proc/sys/vm/drop_caches
if [ "$(dd if=$P bs=16384 count=$N 2>/dev/null | sum)" = "$3" ]; then echo "SLOT OK, written and read back"
else echo "WRITE FAILED: the $1 slot does not match. Do not restart the frame; write it again."; exit 1; fi
