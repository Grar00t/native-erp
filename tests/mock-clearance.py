"""MOCK: evaluate NativeERP's local export contract without contacting a service."""
from pathlib import Path
import sys
from xml.etree import ElementTree as ET

NS = {"cbc": "urn:oasis:names:specification:ubl:schema:xsd:CommonBasicComponents-2",
      "cac": "urn:oasis:names:specification:ubl:schema:xsd:CommonAggregateComponents-2",
      "nerp": "urn:native-erp:zatca:offline-readiness:1"}


def check_shape(doc):
    if doc.tag != "{urn:oasis:names:specification:ubl:schema:xsd:Invoice-2}Invoice":
        raise ValueError("invoice root")
    for field in ("cbc:ID", "cbc:IssueDate", "cbc:IssueTime",
                  "cac:LegalMonetaryTotal/cbc:PayableAmount"):
        if not doc.findtext(field, namespaces=NS):
            raise ValueError(field)
    kind = doc.find("cbc:InvoiceTypeCode", NS)
    if kind is None or kind.text != "388" or kind.get("name") != "0100000":
        raise ValueError("standard invoice type")
    if not doc.findall("cac:InvoiceLine", NS):
        raise ValueError("invoice lines")
    for field in ("Stamp", "Clearance"):
        if doc.findtext(".//nerp:" + field, namespaces=NS) != "UNVERIFIED":
            raise ValueError(field)


if __name__ == "__main__":
    original = Path(sys.argv[1]).read_bytes()
    check_shape(ET.fromstring(original))
    for element in ("cbc:ID", "cbc:InvoiceTypeCode", ".//nerp:Clearance"):
        doc = ET.fromstring(original)
        node = doc.find(element, NS)
        node.text = ""
        try:
            check_shape(doc)
        except ValueError:
            continue
        raise SystemExit("MOCK accepted invalid " + element)
    print("MOCK export shape passed; STAMP=UNVERIFIED CLEARANCE=UNVERIFIED")
