# Zrest JSON echo

## Overview

The client and server exchange a single typed JSON message over HTTP/1.1.

## Interface

- [zrest.hh](zrest.hh) defines the message schema, path and port.
- [zrest.cc](zrest.cc) sends a POST and prints the echoed text.
- [zrestd.cc](zrestd.cc) returns the decoded message in a typed reply.

## Invariants

Each program owns its multiplexer. The client waits only for an admitted
call. The server passes the request object to the response by reference.

## Side Effects

The server listens on loopback port 8080 until interrupted. The client
connects to that address and exits after one call.

## Verification

Follow the [manual example](../README.md#json-echo-example).
