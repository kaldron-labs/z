"""Compare data packets in two runs of the isolated IPv4 PGM fixture."""

import argparse
from collections import defaultdict
from pathlib import Path
import struct


def decode(path):
    capture = path.read_bytes()
    assert capture[:4] == b"\xd4\xc3\xb2\xa1", path
    assert struct.unpack_from("<I", capture, 20)[0] == 1, path  # Ethernet

    originals = defaultdict(list)
    repairs = defaultdict(set)
    checked = 0
    offset = 24
    while offset < len(capture):
        captured_size = struct.unpack_from("<I", capture, offset + 8)[0]
        offset += 16
        ipv4 = capture[offset + 14:offset + captured_size]
        offset += captured_size
        assert ipv4[0] >> 4 == 4, path
        ip_header_size = (ipv4[0] & 15) * 4
        source, destination = ipv4[12:16], ipv4[16:20]
        ip_length = int.from_bytes(ipv4[2:4], "big")
        assert len(ipv4) >= ip_length, path
        if ipv4[9] == 17:
            ip_header_size += 8  # UDP encapsulation
        else:
            assert ipv4[9] == 113, path
        pgm = ipv4[ip_header_size:ip_length]
        padded = pgm if len(pgm) % 2 == 0 else pgm + b"\0"
        checksum = sum(word for (word,) in struct.iter_unpack(">H", padded))
        while checksum >> 16:
            checksum = (checksum & 65535) + (checksum >> 16)
        assert checksum == 65535, (path, offset, pgm[4])
        checked += 1

        packet_type = pgm[4]
        if packet_type not in (4, 5):  # ODATA, RDATA
            continue
        source_port, destination_port = struct.unpack_from(">HH", pgm)
        sequence, trail = struct.unpack_from(">II", pgm, 16)
        payload_size = int.from_bytes(pgm[14:16], "big")
        end_of_options = len(pgm) - payload_size
        options, payload = pgm[24:end_of_options], pgm[end_of_options:]
        if packet_type == 4:
            originals[source, source_port].append(
                (destination, destination_port, sequence, trail, options, payload))
        else:
            repairs[source].add(
                (destination, destination_port, sequence, options, payload))
    return sorted(originals.values()), repairs, checked


def compare(before_path, after_path):
    before, before_repairs, before_count = decode(before_path)
    after, after_repairs, after_count = decode(after_path)
    assert before == after, (before_path, after_path)
    for source in before_repairs.keys() | after_repairs.keys():
        marked_before = {packet for packet in before_repairs[source] if packet[-1] == b"L5"}
        marked_after = {packet for packet in after_repairs[source] if packet[-1] == b"L5"}
        assert marked_before == marked_after, (after_path, source)
        if any(packet[-1] == b"repair" for packet in before_repairs[source]):
            assert any(packet[-1] == b"repair" for packet in after_repairs[source]), after_path
    print(f"{after_path.name}: matched {sum(map(len, before))} originals and marked repairs, "
          f"verified {before_count}/{after_count} checksums")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    compare(args.before, args.after)
