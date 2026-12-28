# On the frame, as root: slot.sh check|write MD5. Puts slot.img in the recovery
# slot, which Frameo does not need to start. Never touches any other partition.
D=/data/local/tmp/fr
P=/dev/block/mmcblk0p6
F=$D/slot.img
sum() { md5sum | cut -c1-32; }
fail() { echo "NOT WRITTEN: $1"; exit 1; }

L=$(ls -l /dev/block/platform/1021c000.rksdmmc/by-name/recovery)
case "$L" in *"-> $P") ;; *) fail "the recovery slot is not $P" ;; esac
[ "$(cat /sys/class/block/mmcblk0p6/size)" = 65536 ] || fail "the slot is not 32 MB"
[ "$(cat /sys/class/block/mmcblk0p6/start)" = 114688 ] || fail "the slot is not where the partition map says"
[ "$(cat $F | sum)" = "$2" ] || fail "the image arrived damaged"
[ "$(dd if=$F bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "not a startup image"
N=$(($(stat -c %s $F) / 16384))
[ $N -gt 100 ] && [ $N -le 2048 ] || fail "wrong size"
echo "slot now holds $(dd if=$P bs=16384 count=$N 2>/dev/null | sum), image is $2, $N blocks"
if [ "$1" != write ]; then echo "SLOT OK (checked only, nothing written)"; exit 0; fi

dd if=$F of=$P bs=16384 2>/dev/null
sync
echo 3 > /proc/sys/vm/drop_caches
if [ "$(dd if=$P bs=16384 count=$N 2>/dev/null | sum)" = "$2" ]; then echo "SLOT OK, written and read back"
else echo "WRITE FAILED: the slot does not match. Frameo still starts normally."; exit 1; fi
