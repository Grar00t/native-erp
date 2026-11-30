"""Resolve the documentation manifest against section anchors and CTest registrations."""
import collections
import json
from pathlib import Path
import re
import subprocess
import sys
import unicodedata
from urllib.parse import urlsplit


def headings(path):
    """ATX and Setext headings, excluding fenced/indented code and HTML comments."""
    used = set()
    fence = None
    comment = False
    previous = ""
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw
        if fence:
            if re.fullmatch(r" {0,3}" + fence[0] + "{" + str(len(fence)) + r",}[ \t]*", line):
                fence = None
            continue
        if not comment:
            opening = re.match(r" {0,3}(`{3,}|~{3,})", line)
            if opening:
                fence = opening[1]
                previous = ""
                continue
        if comment:
            _, end, line = line.partition("-->")
            comment = not end
        line = re.sub(r"<!--.*?-->", "", line)
        if "<!--" in line:
            line = line.partition("<!--")[0]
            comment = True
        title = None
        atx = re.fullmatch(r" {0,3}#{1,6}(?:[ \t]+(.*)|$)", line)
        if atx:
            title = re.sub(r"(?:^|[ \t]+)#+[ \t]*$", "", atx[1] or "").strip()
        elif previous and re.fullmatch(r" {0,3}(?:=+|-+)[ \t]*", line):
            title = previous
        if title is None:
            previous = line.strip() if not line.startswith(("    ", "\t", "|")) else ""
            continue
        previous = ""
        title = re.sub(r"!?\[([^\]]+)\]\([^)]+\)", r"\1", title)
        title = re.sub(r"<[^>]+>", "", title)
        slug = "".join(ch for ch in title.lower()
                       if unicodedata.category(ch)[0] in "LNM" or ch in "-_ ").replace(" ", "-")
        anchor = slug
        index = 0
        while anchor in used:
            index += 1
            anchor = f"{slug}-{index}"
        used.add(anchor)
        yield anchor


def table_rows(path):
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.lstrip().startswith("|"):
            yield [cell.strip() for cell in line.strip().strip("|").split("|")]


def documentation_url(cell, host):
    links = re.findall(r"\]\((https?://[^ )]+)\)", cell)
    if len(links) != 1 or len(re.findall(r"https?://", cell)) != 1:
        return False
    parts = urlsplit(links[0])
    return parts.scheme == "https" and parts.hostname in {host, "www." + host}


def check_comparison(root):
    domains = {"Odoo 19": "odoo.com", "ERPNext": "docs.frappe.io",
               "Dynamics 365 Finance": "learn.microsoft.com",
               "Oracle Fusion Procurement": "docs.oracle.com", "SAP S/4HANA": "learning.sap.com"}
    counts = collections.Counter()
    for cells in table_rows(root / "docs/purchasing-ar.md"):
        if cells[0] in domains:
            counts[cells[0]] += 1
            if not documentation_url(" ".join(cells[1:]), domains[cells[0]]):
                yield "Missing vendor citation for " + cells[0]
    if counts != dict.fromkeys(domains, 1):
        yield "Five purchasing comparison rows required"


def check_matrix(root, tests):
    vendors = ["odoo.com", "docs.frappe.io", "wiki.dolibarr.org", "docs.tryton.org"]
    rows = list(table_rows(root / "docs/evidence/erp-matrix.md"))
    if not rows or rows[0] != ["Capability", "Odoo", "ERPNext", "Dolibarr", "Tryton", "NativeERP"]:
        yield "Missing ERP matrix header"
        return
    required = {"Multiline PO", "Partial receipt", "3-way match", "Price variance", "Moving average",
                "Inventory balance after receipt rounding", "FIFO", "Trial balance", "Period lock",
                "VAT 15%", "Invoice XML and QR tags 1–5 offline", "ZATCA Phase 2 submission",
                "Offline single-file SQLite backup", "Hash-chained audit"}
    counts = collections.Counter(row[0] for row in rows[2:])
    if set(counts) != required or any(count != 1 for count in counts.values()):
        yield "Missing, duplicate or unregistered ERP matrix capability"
    for cells in rows[2:]:
        if len(cells) != 6:
            yield "Invalid ERP matrix row: " + repr(cells)
            continue
        for cell, host in zip(cells[1:5], vendors):
            if not documentation_url(cell, host) and not (host == "docs.tryton.org" and
                    documentation_url(cell, "downloads-cdn.tryton.org")):
                yield f"{cells[0]}: expected one documentation URL for {host}"
        evidence = re.fullmatch(r"`([A-Za-z0-9_]+)`", cells[5])
        if not evidence or (evidence[1] != "UNVERIFIED" and evidence[1] not in tests):
            yield f"{cells[0]}: unregistered NativeERP evidence"


def resolves(root, pointer, tests):
    if pointer in tests:
        return True
    source, sep, number = pointer.rpartition(":")
    if not sep or not re.fullmatch(r"[1-9][0-9]*", number):
        return False
    path = (root / source).resolve()
    if root not in path.parents or not path.is_file():
        return False
    if path.suffix not in {".c", ".h", ".cmake", ".ps1", ".py"} and path.name != "CMakeLists.txt":
        return False
    lines = path.read_text(encoding="utf-8-sig").splitlines()
    return int(number) <= len(lines) and bool(lines[int(number) - 1].strip())


def check_manifest(root, tests):
    docs = root / "docs"
    files = [root / "README.md", *(path for path in docs.rglob("*") if path.is_file()
             and path.suffix.lower() in {".md", ".markdown", ".mdown", ".mkd", ".mdx", ".txt"})]
    expected = {f"{path.relative_to(root).as_posix()}#{anchor}"
                for path in files for anchor in headings(path)}
    counts = collections.Counter()
    ids = set()
    errors = []
    for cells in table_rows(docs / "claims.md"):
        if cells == ["claim_id", "doc_file#section", "evidence", "status"] or all(
                re.fullmatch(r":?-{3,}:?", cell) for cell in cells):
            continue
        if len(cells) != 4:
            errors.append("Malformed claim row: " + repr(cells))
            continue
        claim, section, evidence, status = (cell.strip("`") for cell in cells)
        if not claim or claim in ids or status != "BOUND":
            errors.append("Invalid claim ID or status: " + claim)
        ids.add(claim)
        counts[section] += 1
        if not resolves(root, evidence, tests):
            errors.append(f"{claim}: unresolved evidence {evidence}")
    for section in sorted(expected | set(counts)):
        if section not in expected or counts[section] != 1:
            errors.append(f"{section}: sections={int(section in expected)} rows={counts[section]}")
    return len(expected), errors


def registered(ctest, build):
    output = subprocess.check_output([ctest, "--test-dir", build, "-C", "Release", "--show-only=json-v1"])
    return {entry["name"] for entry in json.loads(output)["tests"]}


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    tests = registered(sys.argv[2], sys.argv[3])
    gates = registered(sys.argv[2], sys.argv[4])
    sections, errors = check_manifest(root, tests | gates)
    errors.extend(check_comparison(root))
    errors.extend(check_matrix(root, tests))
    if errors:
        sys.exit("\n".join(errors))
    print(f"G2: {sections} sections; 0 unmatched; 0 unresolved evidence pointers")
