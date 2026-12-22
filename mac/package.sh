#!/bin/bash
# package.sh <Spiel> <Mesa-Ordner> <Ausgabeordner> : baut Hell2025.app und packt sie mit der Dateiliste
set -euo pipefail
game=$1; mesa=$2; out=$3
root=$(cd "$(dirname "$0")/.." && pwd)
app="$out/paket/Hell2025.app"
rm -rf "$out/paket"; mkdir -p "$app/Contents/MacOS"
cp -R "$mesa/Frameworks" "$mesa/Resources" "$app/Contents/"
cp "$game" "$app/Contents/MacOS/Hell2025"
cp "$root/mac/start.sh" "$app/Contents/MacOS/start"
chmod +x "$app/Contents/MacOS/"*
cat >"$app/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>start</string>
<key>CFBundleIdentifier</key><string>local.hell2025.game</string>
<key>CFBundleName</key><string>Hell2025</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>LSMinimumSystemVersion</key><string>26.0</string>
<key>LSArchitecturePriority</key><array><string>arm64</string></array>
<key>LSRequiresNativeExecution</key><true/>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
EOF
if command -v codesign >/dev/null; then
    lipo -archs "$app/Contents/MacOS/Hell2025" | grep -qw arm64
    codesign --force --sign - "$app/Contents/MacOS/Hell2025"
    codesign --force --deep --sign - "$app"
    codesign --verify --deep --strict "$app"
fi
git -C "$root" rev-parse HEAD >"$out/paket/commit.txt"
# Pruefsumme, Groesse, Pfad, Pfad fuer die Adresse
git -C "$root" -c core.quotePath=false ls-tree -r -z HEAD:Hell2025/Hell2025/res | perl -0ne '
    chomp; my ($meta, $path) = split /\t/, $_, 2; my $hash = (split / /, $meta)[2];
    next if $path =~ m{^(blender|photoshop|ragdoll scaled models|skinned_models_raw/textures|textures/(unused|compress_me|compress_me_but_unused|compressed_but_unused_currently)|textures/uncompressed/[^/]+)/};
    next if $path =~ /[\t\n"\\]/;
    (my $url = $path) =~ s/([^A-Za-z0-9\/._~-])/sprintf("%%%02X", ord $1)/ge;
    print "$hash\tSIZE\tres/$path\tres/$url\n";' >"$out/liste.tmp"
sizes=$(mktemp)
curl -fsSL "https://api.github.com/repos/brtk-skl/Hell2025/git/trees/$(git -C "$root" rev-parse HEAD:Hell2025/Hell2025/res)?recursive=1" ${GITHUB_TOKEN:+-H "Authorization: Bearer $GITHUB_TOKEN"} |
    perl -MJSON::PP -0ne 'my $t = decode_json($_); die "Liste gekuerzt" if $t->{truncated}; for (@{$t->{tree}}) { print "$_->{sha}\t$_->{size}\n" if $_->{type} eq "blob" }' >"$sizes"
awk -F'\t' -v OFS='\t' 'NR==FNR {s[$1]=$2; next} !($1 in s) {print "Groesse fehlt: " $3 >"/dev/stderr"; exit 1} {$2=s[$1]; print}' "$sizes" "$out/liste.tmp" >"$out/paket/dateien.txt"
wc -l "$out/paket/dateien.txt"
awk -F'\t' '{s+=$2} END {printf "%.2f GB Spieldaten\n", s/1e9}' "$out/paket/dateien.txt"
tar -czf "$out/Hell2025-mac.tar.gz" -C "$out/paket" Hell2025.app commit.txt dateien.txt
ls -la "$out/Hell2025-mac.tar.gz"
