#!/usr/bin/env bash
# Network proof for the app, its tests, the document engine, a cold package restore and a full
# build. Every AF_INET/AF_INET6 connect, bind, sendto and sendmsg is traced with strace and
# summarised by scripts/netcheck.py into docs/network/*.tsv; raw traces go to RAWDIR.
# A connect to the egress proxy's loopback port counts as leaving the machine.
# Needs: strace, Xvfb, docker with the pinned engine image, a built tree (ui/build.sh),
# node with playwright, LibreOffice. Usage: [NETCHECK_PARTS="live restore build"] scripts/netcheck.sh RAWDIR
# (live = engine, app and tests together; a part left out keeps its earlier trace in RAWDIR.)
set -u
raw=${1:?usage: scripts/netcheck.sh RAWDIR}
parts=" ${NETCHECK_PARTS:-live restore build} "
root=$(cd "$(dirname "$0")/.." && pwd)
out="$root/docs/network"
mkdir -p "$raw" "$out"
export DOTNET_CLI_TELEMETRY_OPTOUT=1 AVALONIA_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
# MSBuild worker nodes and the compiler server outlive the command by minutes, and strace -f
# waits for every traced process; keep them in-process.
export MSBUILDDISABLENODEREUSE=1 DOTNET_CLI_USE_MSBUILD_SERVER=0
msbuild_flags=(-nodeReuse:false -p:UseSharedCompilation=false)
proxy=${HTTPS_PROXY:-${https_proxy:-}}
proxy_port=$(printf '%s' "$proxy" | sed -nE 's#.*:([0-9]+)/?$#\1#p')
echo "telemetry: DOTNET_CLI_TELEMETRY_OPTOUT=$DOTNET_CLI_TELEMETRY_OPTOUT AVALONIA_TELEMETRY_OPTOUT=$AVALONIA_TELEMETRY_OPTOUT; egress proxy port: ${proxy_port:-none}"
trace=(strace -f -qq -s 256 -e trace=%network,write,writev)
status=0
summary() { # part: writes docs/network/connect-<part>.tsv from RAWDIR/<part>.strace
  python3 -I "$root/scripts/netcheck.py" "$raw/$1.strace" "${proxy_port:-none}" >"$out/connect-$1.tsv"
  local rc=$?
  echo "== $1: $(($(wc -l <"$out/connect-$1.tsv") - 1)) distinct rows, netcheck exit $rc"
  cat "$out/connect-$1.tsv"
  return $rc
}
step() { # label command...: runs it, prints exit code and elapsed ms
  local t0 rc; t0=$(date +%s%N); "${@:2}"; rc=$?
  echo "== $1: exit $rc, $(( ($(date +%s%N) - t0) / 1000000 )) ms"; return $rc
}

if [[ $parts == *" live "* ]]; then
# 1. Engine, traced from before its container starts: attach to containerd and follow forks.
containerd_pid=$(pgrep -xo containerd)
strace -f -qq -s 256 -e trace=%network,write,writev -o "$raw/engine.strace" -p "$containerd_pid" &
engine_trace=$!
sleep 2
NATIVE_ERP_DOCSERVER_WAIT=240 step "engine start" "$root/scripts/docserver.sh" start || status=1
echo "== ss -ltnp (engine up)"; ss -ltnp | tee "$raw/ss-ltnp.txt"

# 2. Listeners while the app and the tests run, sampled every 0.5 s.
( while :; do ss -ltnpH; sleep 0.5; done ) >"$raw/ss-samples.txt" 2>/dev/null &
sampler=$!

# 3. The app itself, headless under Xvfb, on an empty workspace for 20 s.
Xvfb :97 -screen 0 1440x900x24 -nolisten tcp >/dev/null 2>&1 &
xvfb=$!
sleep 1
ws=$(mktemp -d)
DISPLAY=:97 NATIVE_ERP_WORKSPACE="$ws" step "app 20 s (timeout exit 124 expected)" \
  timeout 20 "${trace[@]}" --seccomp-bpf -o "$raw/app.strace" \
  "$root/ui/NativeErp.Ui/bin/Release/net8.0/NativeErp.Ui"
ls "$ws"
kill "$xvfb" 2>/dev/null

# 4. Every test, including the engine round trip, against the running engine.
ERP_ENGINE_URL=http://127.0.0.1:9980/ step "dotnet test (all categories)" \
  "${trace[@]}" --seccomp-bpf -o "$raw/tests.strace" \
  dotnet test "$root/ui/NativeErp.Ui.Tests" -c Release --no-build --logger "console;verbosity=minimal" || status=1
kill "$sampler" 2>/dev/null
echo "== listeners seen while the app and tests ran (address, process)"
sed -E 's/,pid=[0-9]+,fd=[0-9]+//g' "$raw/ss-samples.txt" | awk '{print $4"\t"$6}' | sort -u | tee "$out/listeners.tsv"

"$root/scripts/docserver.sh" stop
sleep 2
kill "$engine_trace" 2>/dev/null; wait "$engine_trace" 2>/dev/null
fi

if [[ $parts == *" restore "* ]]; then
# 5. Cold restore: a clean export of ui/, empty package, HTTP and plugin caches.
cold=$(mktemp -d)
git -C "$root" archive HEAD ui | tar -x -C "$cold"
NUGET_PACKAGES="$cold/packages" NUGET_HTTP_CACHE_PATH="$cold/http-cache" \
NUGET_PLUGINS_CACHE_PATH="$cold/plugins-cache" NUGET_SCRATCH="$cold/scratch" \
  step "cold restore" "${trace[@]}" --seccomp-bpf -o "$raw/restore.strace" \
  dotnet restore "$cold/ui/NativeErp.sln" "${msbuild_flags[@]}" || status=1
echo "packages restored into the empty cache: $(find "$cold/packages" -mindepth 1 -maxdepth 1 -type d | wc -l)"
fi

if [[ $parts == *" build "* ]]; then
# 6. A full rebuild from the local package cache.
step "build --no-incremental" "${trace[@]}" --seccomp-bpf -o "$raw/build.strace" \
  dotnet build "$root/ui/NativeErp.sln" -c Release --no-incremental -v q -nologo "${msbuild_flags[@]}" || status=1
fi

for part in engine app tests build; do
  [ -s "$raw/$part.strace" ] && { summary "$part" || status=1; }
done
# The restore must reach the package feed through the proxy: listed, not failed.
[ -s "$raw/restore.strace" ] && summary restore
echo "== netcheck status $status (0: engine, app, tests and build made no off-machine connection)"
exit $status
