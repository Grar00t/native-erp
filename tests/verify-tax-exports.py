"""Independent standard-library verification of emitted bytes; no Phase 2 claim."""
import base64
import csv
import hashlib
import json
import pathlib
import sys
import xml.etree.ElementTree as ET

root = pathlib.Path(sys.argv[1])
ns = {"cbc": "urn:oasis:names:specification:ubl:schema:xsd:CommonBasicComponents-2",
      "cac": "urn:oasis:names:specification:ubl:schema:xsd:CommonAggregateComponents-2"}
previous = bytes(32)
for name in ("invoice-1.xml", "invoice-2.xml", "tax-summary.csv", "tax-summary.json"):
    path = root / name
    raw = path.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    assert path.with_name(name + ".sha256").read_text().strip() == f"{digest}  {name}"
    if name.endswith(".xml"):
        doc = ET.fromstring(raw)
        assert doc.tag == "{urn:oasis:names:specification:ubl:schema:xsd:Invoice-2}Invoice"
        assert doc.findtext("cbc:UBLVersionID", namespaces=ns) == "2.1"
        refs = {node.findtext("cbc:ID", namespaces=ns): node.findtext(
            "cac:Attachment/cbc:EmbeddedDocumentBinaryObject", namespaces=ns)
            for node in doc.findall("cac:AdditionalDocumentReference", ns)}
        assert base64.b64decode(refs["PIH"], validate=True) == previous
        tlv = base64.b64decode(refs["QR"], validate=True)
        fields = []
        offset = 0
        for tag in range(1, 6):
            assert tlv[offset] == tag
            size = tlv[offset + 1]
            fields.append(tlv[offset + 2:offset + 2 + size].decode("utf-8"))
            offset += 2 + size
        assert offset == len(tlv)
        assert fields[0] == "شركة الاختبار & <ألف>"
        assert fields[1] == "300000000000003"
        assert fields[3:] == ["10.24", "0.04"]
        assert len(doc.findall("cac:InvoiceLine", ns)) == 4
        taxes = [node.findtext("cac:TaxTotal/cbc:TaxAmount", namespaces=ns)
                 for node in doc.findall("cac:InvoiceLine", ns)]
        assert taxes == ["0.02", "0.02", "0.00", "0.00"]
        assert doc.findtext("cac:TaxTotal/cbc:TaxAmount", namespaces=ns) == "0.04"
        previous = bytes.fromhex(digest)
    elif name.endswith(".json"):
        report = json.loads(raw)
        assert report["net_halalas"] == "2040" and report["tax_halalas"] == "8"
        assert {r["tax_code"] for r in report["categories"]} == {"standard", "zero", "exempt"}
    else:
        rows = list(csv.DictReader(raw.decode("utf-8").splitlines()))
        assert sum(int(row["tax_halalas"]) for row in rows) == 8
print("PASS: 2 XML documents parsed; TLV fields/PIH checked; 4 exact-byte SHA-256 sidecars verified; CSV/JSON parsed")
