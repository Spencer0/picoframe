D=/data/local/tmp/fr
mkdir -p $D
rm -f $D/pid
echo $$ > $D/pid
chmod 644 $D/pid
exec /os/app > $D/app.log 2>&1
