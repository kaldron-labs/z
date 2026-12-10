"""Emit bare SBE golden records from the FIXP XML pinned in peers.lock."""

import argparse
import hashlib
from pathlib import Path
import struct
import xml.etree.ElementTree as ET


NS = "{http://fixprotocol.io/2016/sbe}"
FORMAT = {"uint8": "B", "uint16": "H", "uint32": "I", "uint64": "Q"}
UUID = bytes.fromhex("00112233445546778899aabbccddeeff")
STAMP = 0x0102030405060708
NEXT = 0x1112131415161718
CREDENTIALS = bytes.fromhex("00ff800041")

VALUES = {
    "SessionId": UUID,
    "Timestamp": STAMP,
    "RequestTimestamp": STAMP,
    "KeepaliveInterval": 0x01020304,
    "NextSeqNo": NEXT,
    "LastSeqNo": NEXT - 1,
    "FromSeqNo": NEXT,
    "Count": 0x11223344,
    "ClientFlow": 1,
    "ServerFlow": 0,
    "Flow": 2,
    "Credentials": CREDENTIALS,
    "Classification": bytes.fromhex("007ffffe"),
    "Reason": b"no",
}
CODES = {
    "NegotiationRejectCode": 2,
    "EstablishmentRejectCode": 4,
    "RetransmitRejectCode": 2,
    "TerminationCode": 3,
}


def load_schema(path):
    lock = Path(__file__).with_name("peers.lock")
    hashes = dict(line.split("=", 1) for line in lock.read_text().splitlines()
                  if line and not line.startswith("#"))
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != hashes["FIXP_STANDARD_SCHEMA_SHA256"]:
        raise ValueError(f"{path} does not match FIXP_STANDARD_SCHEMA_SHA256")
    return ET.fromstring(data)


def pack_value(primitive, value):
    fmt = "<" + FORMAT[primitive]
    if value is None:
        value = (1 << (8 * struct.calcsize(fmt))) - 1
    return struct.pack(fmt, value)


def fixtures(schema):
    types = {element.get("name"): element for element in schema.find("types")}
    messages = {int(m.get("id")): m for m in schema.findall(f"{NS}message")}
    header = types["messageHeader"]
    schema_id = int(schema.get("id"))
    version = int(schema.get("version"))
    assert [f.get("name") for f in header] == [
        "blockLength", "templateId", "schemaId", "version"]
    assert schema.get("byteOrder") == "littleEndian"

    def header_bytes(block, template, wire_schema=schema_id):
        return b"".join(pack_value(f.get("primitiveType"), value) for f, value in
                        zip(header, (block, template, wire_schema, version), strict=True))

    def message(template, **overrides):
        fixed = bytearray()
        trailing = bytearray()
        for field in messages[template]:
            name = field.get("name")
            type_name = field.get("type")
            wire_type = types[type_name]
            if name in overrides:
                value = overrides[name]
            elif type_name in CODES:
                value = CODES[type_name]
            else:
                value = VALUES[name]
            if field.tag == "field":
                assert value is not None or field.get("presence") == "optional"
                primitive = wire_type.get("primitiveType", wire_type.get("encodingType"))
                if int(wire_type.get("length", "1")) != 1:
                    assert len(value) == int(wire_type.get("length"))
                    fixed.extend(value)
                else:
                    fixed.extend(pack_value(primitive, value))
            else:
                assert field.tag == "data"
                length = wire_type.find("type[@name='length']").get("primitiveType")
                trailing.extend(pack_value(length, len(value)))
                trailing.extend(value)
        return header_bytes(len(fixed), template) + fixed + trailing

    for template in range(1, 19):
        name = messages[template].get("name")
        yield f"v1.{template}.{name}", "valid", message(template)
    for template, name in [(5, "NextSeqNo"), (6, "NextSeqNo"), (15, "LastSeqNo")]:
        yield f"v1.{template}.null", "valid", message(template, **{name: None})
        yield f"v1.{template}.zero", "valid", message(template, **{name: 0})
    for template in range(1, 19):
        for field in messages[template]:
            if field.tag == "field" and types[field.get("type")].tag == "enum":
                name = field.get("name")
                yield f"v1.{template}.open-enum", "raw-enum", message(template, **{name: 0x7e})
            if field.tag == "data":
                name = field.get("name")
                yield f"v1.{template}.empty-data", "valid", message(template, **{name: b""})
    long_credentials = bytes(range(256)) + bytes.fromhex("80ff00")
    yield "v1.1.length-259", "valid", message(1, Credentials=long_credentials)

    # A complete published template 19 is outside the native control catalog.
    yield "v1.19.excluded", "unsupported-template", message(
        19, EncodingType=0xeb50, EffectiveTime=None, Version=b"", Template=b"")
    yield "v1.255.unknown", "unsupported-template", header_bytes(0, 255)
    negotiate = message(1)
    fixed_end = 8 + struct.unpack_from("<H", negotiate)[0]
    yield "bad.header", "malformed", negotiate[:7]
    yield "bad.fixed-block", "malformed", negotiate[:fixed_end - 1]
    yield "bad.fixed-dimension", "malformed", header_bytes(24, 1) + negotiate[8:]
    yield "bad.variable-prefix", "malformed", negotiate[:fixed_end + 1]
    yield "bad.variable-payload", "malformed", negotiate[:-1]
    yield "bad.variable-null-length", "malformed", negotiate[:fixed_end] + b"\xff\xff"

    a, b, c, d = (STAMP + step for step in (0, 1_000_000, 2_000_000, 3_000_000))
    yield "session.negotiate", "state", message(1, Timestamp=a, ClientFlow=1)
    yield "session.negotiation-response", "state", message(2, RequestTimestamp=a, ServerFlow=0)
    yield "session.negotiation-reject", "state", message(
        3, RequestTimestamp=a, Code=0, Reason=b"denied")
    yield "session.establish", "state", message(
        5, Timestamp=b, KeepaliveInterval=1000, NextSeqNo=None)
    yield "session.establishment-ack", "state", message(
        6, RequestTimestamp=b, KeepaliveInterval=1000, NextSeqNo=1)
    yield "session.establishment-reject", "state", message(
        7, RequestTimestamp=b, Code=4, Reason=b"denied")
    yield "session.reestablish", "state", message(
        5, Timestamp=c, KeepaliveInterval=1000, NextSeqNo=None)
    yield "session.reestablishment-ack", "state", message(
        6, RequestTimestamp=c, KeepaliveInterval=1000, NextSeqNo=73)
    yield "session.foreign-reestablish", "state", message(
        5, SessionId=UUID[:-1] + b"\x00", Timestamp=c,
        KeepaliveInterval=1000, NextSeqNo=None)
    yield "session.finalized-reject", "state", message(
        7, RequestTimestamp=c, Code=0, Reason=b"finalized")
    yield "session.terminate", "state", message(14, Code=0, Reason=b"")
    yield "session.finished-sending", "state", message(15, LastSeqNo=73)
    yield "session.finished-receiving", "state", message(16)
    for number in (20, 21, 71):
        yield f"session.sequence-{number}", "state", message(8, NextSeqNo=number)
    yield "session.heartbeat", "state", message(8, NextSeqNo=73)
    yield "session.unsequenced-heartbeat", "state", message(10)
    yield "session.start-replay", "state", message(11, Timestamp=d, FromSeqNo=71, Count=2)
    yield "session.replay-71", "state", message(12, RequestTimestamp=d, NextSeqNo=71, Count=1)
    yield "session.request-remainder", "state", message(
        11, Timestamp=d + 1, FromSeqNo=72, Count=1)
    yield "session.replay-72", "state", message(
        12, RequestTimestamp=d + 1, NextSeqNo=72, Count=1)
    yield "session.replay-unavailable", "state", message(
        13, RequestTimestamp=d, Code=0, Reason=b"unavailable")
    yield "session.not-applied-20", "state", message(18, FromSeqNo=20, Count=1)
    yield "session.applied-21", "state", message(17, FromSeqNo=21, Count=1)

    # Distinct application payloads for admission, gaps and duplicate checks.
    # This fixture schema contains a single uint64 marker at root offset zero.
    for number in (20, 21, 71, 72, 73):
        payload = header_bytes(8, 1, wire_schema=99) + struct.pack("<Q", number)
        yield f"session.application-{number}", "state", payload


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("schema", type=Path, help="published FIXP SBE XML pinned in peers.lock")
    args = parser.parse_args()
    print("# name\texpectation\tbare SBE hex")
    for name, expectation, data in fixtures(load_schema(args.schema)):
        print(f"{name}\t{expectation}\t{data.hex()}")


if __name__ == "__main__":
    main()
