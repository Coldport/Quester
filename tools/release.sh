#!/bin/bash
# Build everything and collect the release files in dist/. Files of other versions there are kept. Needs arduino-cli, Docker and Xcode's command line tools.
set -e
cd "$(dirname "$0")/.."
if pgrep -qx Quester; then echo "Quit the Quester app first."; exit 1; fi
V=$(sed -n 's/.*QUESTER_VERSION "\(.*\)".*/\1/p' firmware/quester/src/core/version.h)
[ "$1" = package ] || tools/build.sh
[ "$1" = package ] || { tools/build-app.sh; tools/build-other.sh linux & L=$!; tools/build-other.sh windows; wait $L; }
rm -rf build/pkg dist/Quester-$V-* dist/SHA256SUMS.txt; mkdir -p dist build/pkg/root
cp build/quester-firmware.bin dist/Quester-$V-firmware.bin
# Mac. Not relocatable, so the installer always puts it in Applications.
cp -R build/Quester.app build/pkg/root/
pkgbuild --quiet --analyze --root build/pkg/root build/pkg/parts.plist
plutil -replace 0.BundleIsRelocatable -bool NO build/pkg/parts.plist
pkgbuild --quiet --root build/pkg/root --component-plist build/pkg/parts.plist --identifier local.quester.desktop --version $V --install-location /Applications build/pkg/app.pkg
productbuild --synthesize --package build/pkg/app.pkg build/pkg/dist.xml
perl -0pi -e 's/hostArchitectures="[^"]*"/hostArchitectures="arm64,x86_64"/; s/(<installer-gui-script[^>]*>)/$1\n    <title>Quester<\/title>\n    <allowed-os-versions><os-version min="13.0"\/><\/allowed-os-versions>/' build/pkg/dist.xml
productbuild --quiet --distribution build/pkg/dist.xml --package-path build/pkg dist/Quester-$V-mac.pkg
# Linux: a .deb with the USB rule and menu entry, and a plain archive for other distributions.
N=Quester-$V-linux-x86_64; mkdir -p build/pkg/$N; cp -R build/linux/. desktop/linux/70-quester.rules build/pkg/$N/
D=build/pkg/deb; mkdir -p $D/DEBIAN $D/opt/quester $D/usr/share/applications $D/lib/udev/rules.d
cp -R build/linux/. $D/opt/quester/; cp desktop/linux/quester.desktop $D/usr/share/applications/; cp desktop/linux/70-quester.rules $D/lib/udev/rules.d/
printf 'Package: quester\nVersion: %s\nArchitecture: amd64\nMaintainer: Quester <noreply@github.com>\nDepends: libc6 (>= 2.35), libcurl4 | libcurl4t64, zlib1g\nSection: utils\nPriority: optional\nDescription: Offline maps for the Quester hiking device\n' $V > $D/DEBIAN/control
printf '#!/bin/sh\nudevadm control --reload-rules 2>/dev/null && udevadm trigger --subsystem-match=tty 2>/dev/null || true\n' > $D/DEBIAN/postinst; chmod 755 $D/DEBIAN/postinst
docker run --rm --platform linux/amd64 -v "$PWD/build/pkg:/p" quester-linux sh -c "dpkg-deb -Zxz --root-owner-group --build /p/deb /p/q.deb >/dev/null && tar -C /p --owner=0 --group=0 -czf /p/$N.tar.gz $N"
mv build/pkg/q.deb dist/Quester-$V-linux-amd64.deb; mv build/pkg/$N.tar.gz dist/
# Windows
N=Quester-$V-windows-x64; mkdir -p build/pkg/$N; cp -R build/windows/. build/pkg/$N/; (cd build/pkg && zip -qr ../../dist/$N.zip $N)
(cd dist && shasum -a 256 Quester-$V-*.{bin,pkg,deb,gz,zip} > SHA256SUMS.txt && cat SHA256SUMS.txt)
