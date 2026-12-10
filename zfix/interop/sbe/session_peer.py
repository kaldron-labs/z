#!/usr/bin/env python3
"""Exercise native FIXP and unmodified fix2 TCP sessions in both roles."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack, contextmanager
from pathlib import Path
import re
import socket
import struct
import subprocess
import tempfile
import time

HOST = "127.0.0.1"
SOFH_SBE_LE = 0xEB50
FIXP = 2748
PROBE = (100, 1)
COUNT = 3
TIMEOUT = 18


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


@contextmanager
def process(args):
    with tempfile.TemporaryDirectory() as directory:
        log = Path(directory) / "session.log"
        with log.open("wb") as output:
            child = subprocess.Popen(args, stdout=output, stderr=subprocess.STDOUT)
        try:
            yield child, log
        finally:
            if child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()
            print(log.read_text(errors="replace"), end="", flush=True)


def ready(child, log, pattern):
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline and child.poll() is None:
        match = re.search(pattern, log.read_bytes())
        if match:
            return int(match[1])
        time.sleep(0.02)
    raise RuntimeError("session listener failed to start")


def read_exact(sock, size, allow_eof=False):
    chunks = bytearray()
    while len(chunks) < size:
        chunk = sock.recv(size - len(chunks))
        if not chunk and not chunks and allow_eof:
            return b""
        require(chunk, "truncated TCP frame")
        chunks.extend(chunk)
    return bytes(chunks)


class Direction:
    def __init__(self, client, drop):
        self.label = "client->server" if client else "server->client"
        self.drop = drop
        self.controls = {}
        self.probes = []
        self.withheld = {}
        self.replayed = []
        self.finished = False
        self.replay_after_finish = False

    def forward(self, src, dst):
        while prefix := read_exact(src, 6, allow_eof=True):
            size, encoding = struct.unpack(">IH", prefix)
            require(14 <= size <= 1024 and encoding == SOFH_SBE_LE, "invalid SOFH")
            bare = read_exact(src, size - len(prefix))
            block, template, schema, version = struct.unpack_from("<HHHH", bare)
            require(version == 0 and block <= len(bare) - 8, "invalid SBE header")
            if (schema, template) == PROBE:
                require(block == 16 and len(bare) == 24, "invalid probe layout")
                marker, stamp = struct.unpack_from("<QQ", bare, 8)
                packet = prefix + bare
                if self.drop and marker in (2, 3):
                    if marker not in self.withheld:
                        self.withheld[marker] = packet
                        self.probes.append(bare)
                        trace(self.label, "withhold", marker=marker, stamp=stamp)
                        continue
                    require(self.withheld[marker] == packet, "replay changed original probe bytes")
                    self.replayed.append(marker)
                    trace(self.label, "replay", marker=marker, stamp=stamp)
                else:
                    self.probes.append(bare)
                    trace(self.label, "probe", marker=marker, stamp=stamp)
            else:
                require(schema == FIXP, f"unexpected schema {schema}")
                self.controls.setdefault(template, []).append(bare[8:])
                if template == 8:
                    require(not self.finished, f"{self.label} sent Sequence after FinishedSending")
                else:
                    trace(self.label, "control", template=template)
                if template == 15:
                    self.finished = True
                elif template == 12:
                    self.replay_after_finish = self.finished
            dst.sendall(prefix + bare)
        try:
            dst.shutdown(socket.SHUT_WR)
        except OSError:
            pass


def trace(direction, event, **fields):
    details = " ".join(f"{key}={value}" for key, value in fields.items())
    print(f"WIRE {direction} {event} {details}", flush=True)


def control(direction, template):
    messages = direction.controls.get(template, [])
    require(len(messages) == 1, f"expected one {direction.label} control {template}, saw {len(messages)}")
    return messages[0]


def verify(client, server, role, recover):
    negotiate, response = control(client, 1), control(server, 2)
    establish, ack = control(client, 5), control(server, 6)
    require(negotiate[:24] == response[:24] and establish[:24] == ack[:24] and
            negotiate[:16] == establish[:16], "uncorrelated FIXP establishment")
    require(negotiate[24] == 1 and response[24] == 0, "unexpected FIXP flows")
    require(len(client.probes) == COUNT and client.probes == server.probes,
            "live echo bytes differ")
    for direction in (client, server):
        require(direction.finished and 16 in direction.controls and 14 in direction.controls,
                f"{direction.label} did not complete the finish exchange")
    require(server.replayed == ([2, 3] if recover else []), "unexpected replay probes")
    if recover:
        request, replay = control(client, 11), control(server, 12)
        require(request == replay and request[:16] == negotiate[:16], "uncorrelated replay range")
        timestamp, first, count = struct.unpack_from("<QQI", request, 16)
        require(timestamp and (first, count) == (2, 2), "unexpected request range")
        if role == "server":
            require(server.replay_after_finish, "native server replay did not follow FinishedSending")
        trace("both", "verified-replay", first=first, count=count, exact="yes")
    else:
        require(11 not in client.controls and 12 not in server.controls, "unexpected recovery")
    trace("both", "verified", encoding="eb50", schema=FIXP,
          client_flow="Idempotent", server_flow="Recoverable", probes=COUNT)


def scenario(native, fix2, role, recover):
    print(f"CASE native={role} recover={int(recover)}", flush=True)
    suffix = [str(COUNT)] + (["recover"] if recover else [])
    wire_client = Direction(client=True, drop=False)
    wire_server = Direction(client=False, drop=recover)
    with ExitStack() as stack:
        listener = stack.enter_context(socket.socket())
        listener.bind((HOST, 0))
        listener.listen(1)
        listener.settimeout(TIMEOUT)
        port = listener.getsockname()[1]
        address = f"{HOST}:{port}"
        if role == "client":
            server, output = stack.enter_context(process([
                fix2, "server", "--listen", f"{HOST}:0", "--keepalive", "500ms",
                "--client-flows", "Idempotent",
            ]))
            target = ready(server, output, rb"msg=listening addr=127\.0\.0\.1:(\d+) ")
            client, _ = stack.enter_context(process([
                native, "client", str(port), *suffix,
            ]))
        else:
            server, output = stack.enter_context(process([native, "server", "0", *suffix]))
            target = ready(server, output, rb"READY port=(\d+)\n")
            client, _ = stack.enter_context(process([
                fix2, "client", "--connect", address, "--count", str(COUNT),
                "--window", str(COUNT), "--size", "24", "--timeout", "12s",
                "--server-flows", "Recoverable",
            ]))
        front = stack.enter_context(listener.accept()[0])
        back = stack.enter_context(socket.create_connection((HOST, target), timeout=TIMEOUT))
        front.settimeout(TIMEOUT)
        back.settimeout(TIMEOUT)
        with ThreadPoolExecutor(max_workers=2) as relay:
            forward = relay.submit(wire_client.forward, front, back)
            reverse = relay.submit(wire_server.forward, back, front)
            forward.result()
            reverse.result()
        require(client.wait(timeout=3) == 0, "client command failed")
        if role == "server":
            require(server.wait(timeout=3) == 0, "native server command failed")
        verify(wire_client, wire_server, role, recover)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native", type=Path, help="path to zfix-sbe-session")
    parser.add_argument("fix2", type=Path, help="path to fix2's unmodified fixpecho")
    parser.add_argument("--role", choices=("client", "server"))
    parser.add_argument("--mode", choices=("live", "recovery"))
    args = parser.parse_args()
    try:
        for role in [args.role] if args.role else ["client", "server"]:
            for mode in [args.mode] if args.mode else ["live", "recovery"]:
                scenario(args.native.resolve(), args.fix2.resolve(), role, mode == "recovery")
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"session_peer: {error}\n")


if __name__ == "__main__":
    main()
