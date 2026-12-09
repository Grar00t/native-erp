#!/usr/bin/env python3
"""Summarise an `strace -f -e trace=%network,write,writev -s 256` log.

Prints one TSV row per (class, syscall, address, port, result) for every AF_INET/AF_INET6
connect, bind, sendto and sendmsg, then one row per HTTP CONNECT target written to a proxy.
Classes: loopback; proxy-egress (loopback address but the egress proxy's port: traffic that
leaves the machine); any-address (bind to 0.0.0.0 or ::); external.
Usage: netcheck.py STRACE_LOG PROXY_PORT  -> exit 1 if any proxy-egress/external/any-address row.
"""
import collections
import ipaddress
import re
import sys

CALL = re.compile(r'^\d+\s+(?:<\.\.\.\s+)?(\w+)\(')
PORT = re.compile(r'sin6?_port=htons\((\d+)\)')
V4 = re.compile(r'inet_addr\("([^"]+)"\)')
V6 = re.compile(r'inet_pton\(AF_INET6, "([^"]+)"')
RESULT = re.compile(r'\)\s+=\s+(-?\d+)(?:\s+(E[A-Z]+))?')
CONNECT = re.compile(r'CONNECT ([A-Za-z0-9.\-]+:\d+) HTTP')


def main(path: str, proxy_port: str) -> int:
    rows = collections.Counter()
    targets = collections.Counter()
    with open(path, errors="replace") as log:
        for line in log:
            hit = CONNECT.search(line)
            if hit:
                targets[hit.group(1)] += 1
            if "AF_INET" not in line:
                continue
            call = CALL.match(line)
            if not call or call.group(1) not in ("connect", "bind", "sendto", "sendmsg"):
                continue
            port, addr = PORT.search(line), V4.search(line) or V6.search(line)
            if not port or not addr:
                continue
            res = RESULT.search(line)
            result = (res.group(2) or res.group(1)) if res else "unfinished"
            ip = ipaddress.ip_address(addr.group(1))
            mapped = getattr(ip, "ipv4_mapped", None)
            if ip.is_loopback or (mapped is not None and mapped.is_loopback):
                kind = "proxy-egress" if port.group(1) == proxy_port else "loopback"
            elif ip.is_unspecified:
                kind = "any-address"
            else:
                kind = "external"
            rows[(kind, call.group(1), addr.group(1), port.group(1), result)] += 1
    print("class\tsyscall\taddress\tport\tresult\tcount")
    for key, count in sorted(rows.items()):
        print("\t".join(key) + f"\t{count}")
    for target, count in sorted(targets.items()):
        print(f"proxy-connect-target\tCONNECT\t{target}\t-\t-\t{count}")
    # A bind to the any-address with port 0 is a client's ephemeral port, not a listener.
    bad = [k for k in rows if k[0] in ("proxy-egress", "external")
           or (k[0] == "any-address" and k[1] == "bind" and k[3] != "0")]
    return 1 if bad or targets else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
