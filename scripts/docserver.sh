#!/usr/bin/env bash
# Document engine for the Documents module: Collabora Online CODE 26.04.6.2, pinned by digest.
# Flags are the configuration measured in phase 8: listens on 127.0.0.1:9980 only, no update
# check, no update popup, no Zotero, no admin console, home mode (no welcome/feedback popups;
# at most 20 connections and 10 open documents, per the shipped coolwsd.xml).
# The image must already be present: --pull never, so starting it makes no network request.
# Usage: scripts/docserver.sh start|stop|status
set -euo pipefail
IMAGE="collabora/code@sha256:a2f5d4e88addd46033d8440f7a13b82f7e6fe444bf8c6b5a3eadc789f0b5342b"
NAME="${NATIVE_ERP_DOCSERVER_NAME:-native-erp-docs}"
URL="http://127.0.0.1:9980/hosting/discovery"

case "${1:-}" in
start)
  docker rm -f "$NAME" >/dev/null 2>&1 || true
  t0=$(date +%s%N)
  docker run -d --name "$NAME" --network host --pull never "$IMAGE" \
    --o:ssl.enable=false --o:ssl.termination=false --o:net.listen=loopback --o:net.proto=IPv4 \
    --o:fetch_update_check=0 --o:allow_update_popup=false --o:home_mode.enable=true \
    --o:zotero.enable=false --o:admin_console.enable=false >/dev/null
  # One overall deadline (NATIVE_ERP_DOCSERVER_WAIT s, default 60); each probe gets at most 2 s
  # and never more than the time left.
  wait_s=${NATIVE_ERP_DOCSERVER_WAIT:-60}
  deadline=$(( t0 + wait_s * 1000000000 ))
  while :; do
    left_ms=$(( (deadline - $(date +%s%N)) / 1000000 ))
    (( left_ms > 0 )) || break
    m=$(( left_ms < 2000 ? left_ms : 2000 ))
    if curl -sf --noproxy '*' -m "$(printf '%d.%03d' $((m / 1000)) $((m % 1000)))" -o /dev/null "$URL"; then
      echo "ready after $(( ($(date +%s%N) - t0) / 1000000 )) ms: $URL"
      exit 0
    fi
    sleep 0.1
  done
  echo "not ready after $wait_s s: $URL" >&2
  docker logs --tail 20 "$NAME" >&2
  exit 1
  ;;
stop) docker rm -f "$NAME" >/dev/null ;;
status) curl -sf --noproxy '*' -m 2 -o /dev/null "$URL" && echo "up: $URL" || { echo "down: $URL"; exit 1; } ;;
*) echo "usage: $0 start|stop|status" >&2; exit 2 ;;
esac
