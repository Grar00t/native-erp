#!/bin/sh
set -eu
shim=$1
witness=$2
inspect=$3
pdf_test=$4
store_test=$5
order_test=$6
recovery_test=$7
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
mkdir "$temp/recovery"
"$pdf_test" "$temp/input.pdf" "$temp/edited.pdf" "$temp/reordered.pdf" "$temp/extracted.pdf" "$temp/text.txt"

measure() {
    expected=$1
    shift
    name=$(basename "$1")
    output="$temp/$name.count"
    start=$(date +%s%N)
    rc=0
    NET_SHIM_OUT="$output" LD_PRELOAD="$shim" "$@" || rc=$?
    end=$(date +%s%N)
    count=missing
    if [ -s "$output" ]; then IFS= read -r count < "$output" || count=invalid; fi
    case $count in
        ''|*[!0-9]*) ok=1 ;;
        *) if [ "$expected" = positive ]; then test "$count" -ge 1 && ok=0 || ok=1
           else test "$count" -eq 0 && ok=0 || ok=1
           fi ;;
    esac
    printf '{"phase":"P2","command":"%s","exit_code":%d,"elapsed_ms":%d,"key_output_line":"intercepted_calls=%s"}\n' \
        "$name" "$rc" "$(((end-start)/1000000))" "$count"
    test "$rc" -eq 0 && test "$ok" -eq 0
}
measure positive "$witness"
measure zero "$inspect" "$temp/input.pdf"
measure zero "$store_test" "$temp/store.db"
measure zero "$order_test" "$temp/order.db" "$temp/order.json"
measure zero "$recovery_test" "$temp/recovery"
