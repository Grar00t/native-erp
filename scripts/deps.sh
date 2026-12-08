#!/usr/bin/env bash
# Third-party software that the documents work added (none of it is a NuGet package; the
# PackageReference list is unchanged). Version, licence and sha256 are read from the installed
# package itself, offline; the engine image is inspected with --network none. A licence the
# package does not state is written as "not stated in package". Writes docs/deps.tsv.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
tsv="$root/docs/deps.tsv"
row() { printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$@"; }
# Names every known licence text found in a file, without guessing. A file with several is a
# bundle, and the list does not say which licence covers the program itself.
licence_text() {
  local f=$1 found=()
  [ -r "$f" ] || { echo "not stated in package"; return; }
  grep -q "Mozilla Public License" "$f" && found+=(MPL)
  grep -q "Permission is hereby granted, free of charge" "$f" && found+=(MIT)
  grep -q "Apache License" "$f" && found+=(Apache)
  grep -q "Redistribution and use in source and binary forms" "$f" && found+=(BSD-style)
  grep -qE "GNU (Lesser )?General Public License" "$f" && found+=(GPL/LGPL)
  case ${#found[@]} in
  0) echo "see $f (no known licence text matched)" ;;
  1) echo "${found[0]} text in $f" ;;
  *) echo "bundle; texts found in $f: ${found[*]} (does not say which covers the program)" ;;
  esac
}
{
row name version licence licence_source sha256 hashed_and_scope

img=$(sed -nE 's/^IMAGE="([^"]+)"/\1/p' "$root/scripts/docserver.sh")
# The image has no shell: copy its licence file out of a created (never started) container.
tmp=$(mktemp -d)
cid=$(docker create --pull never "$img")
docker cp "$cid:/opt/collaboraoffice/LICENSE" "$tmp/LICENSE" >/dev/null 2>&1
docker rm "$cid" >/dev/null
ver=$(docker image inspect "$img" --format '{{index .Config.Labels "commit.history.core"}}' | sed -nE 's#.*/\+log/(.+)$#\1#p')
lab=$(docker image inspect "$img" --format '{{index .Config.Labels "org.opencontainers.image.licenses"}}')
lic=$(licence_text "$tmp/LICENSE"); lic=${lic/ in $tmp\/LICENSE/}
row "collabora/code (image)" "${ver:-not stated in image}" "${lab:+label $lab; }$lic" \
  "/opt/collaboraoffice/LICENSE inside the image; version from label commit.history.core" \
  "${img#*@}" "image digest; runtime, optional (scripts/docserver.sh)"
rm -rf "$tmp"

for p in libreoffice-core:soffice.bin libreoffice-writer:libswlo.so libreoffice-calc:libsclo.so libreoffice-impress:libsdlo.so; do
  pkg=${p%%:*} file=/usr/lib/libreoffice/program/${p#*:}
  v=$(dpkg-query -W -f='${Version}' "$pkg" 2>/dev/null) || continue
  c=/usr/share/doc/$pkg/copyright
  l=$(awk '/^Files: \*$/{f=1} f && /^License:/{print $2; exit}' "$c" 2>/dev/null)
  h=$(sha256sum "$file" 2>/dev/null | cut -d' ' -f1)
  row "$pkg" "$v" "${l:-not stated in package}" "$c (Files: *)" "${h:--}" "$file; runtime for PDF conversion (Converter)"
done

for p in playwright playwright-core; do
  pj=$(node -p "require.resolve('$p/package.json')" 2>/dev/null) || continue
  row "$p (npm)" "$(node -p "require('$pj').version")" "$(node -p "require('$pj').license")" "$pj license field" \
    "$(sha256sum "$pj" | cut -d' ' -f1)" "package.json; test only (EngineTests)"
done

# Only the builds Playwright installs (chromium_headless_shell-<revision>), not other copies.
for bin in $(find /opt/pw-browsers/chromium_headless_shell-* -maxdepth 2 -type f \( -name headless_shell -o -name chrome-headless-shell \) 2>/dev/null); do
  dir=$(dirname "$bin")
  lic=$(find "$dir" -maxdepth 1 -iname 'LICENSE*' | head -1)
  row "chromium headless shell" "$("$bin" --version 2>/dev/null | grep -oE '[0-9]+(\.[0-9]+){3}' | head -1)" \
    "$(licence_text "${lic:-/nonexistent}")" "${lic:-none found next to binary}" "$(sha256sum "$bin" | cut -d' ' -f1)" "$bin; test only (EngineTests)"
done

node_bin=$(readlink -f "$(command -v node)")
node_home=$(dirname "$(dirname "$node_bin")")
for f in "$node_home/LICENSE" "$node_home/share/doc/node/LICENSE" /usr/share/doc/nodejs/copyright; do
  [ -r "$f" ] && { node_lic=$f; break; }
done
row node "$(node --version)" "$(licence_text "${node_lic:-/nonexistent}")" "${node_lic:-none found}" \
  "$(sha256sum "$node_bin" | cut -d' ' -f1)" "$node_bin; test only (EngineTests)"
} >"$tsv"
cat "$tsv"
