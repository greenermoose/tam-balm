# Runs once in the test machine: make a real root and start systemd on it.
export PATH=/usr/bin
mount -t proc proc /proc
mount -t tmpfs -o mode=755 root /new
cp -a /skel/. /new/
mkdir -p /new/{dev,proc,sys,run,tmp,var,usr,root,share,home/tam}
mount --bind /usr /new/usr
for d in bin sbin; do ln -s usr/bin /new/$d; done
for d in lib lib64; do ln -s usr/lib /new/$d; done
mount -t 9p -o ro,trans=virtio,version=9p2000.L share /new/share
printf 'PS1="$ "\nPATH=/share:/usr/bin\n' > /new/home/tam/.bash_profile
chown -R 1000:1000 /new/home/tam
mount -t devtmpfs dev /new/dev
umount /proc
exec switch_root /new /usr/lib/systemd/systemd
