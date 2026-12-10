#!/usr/bin/env bash
set -eu
root="$HOME/.local/share/smart-hospital/mosquitto"
mkdir -p "$root/packages" "$root/root"
cd "$root/packages"
apt-get download mosquitto mosquitto-clients libmosquitto1 libcjson1 libdlt2 libwebsockets16 libwrap0 libev4
for package in ./*.deb; do
  dpkg-deb -x "$package" "$root/root"
done
export LD_LIBRARY_PATH="$root/root/usr/lib/x86_64-linux-gnu"
"$root/root/usr/sbin/mosquitto" -h | head -9
