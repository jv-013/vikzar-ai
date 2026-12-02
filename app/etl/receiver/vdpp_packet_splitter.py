"""
Splits a BLE notification buffer that may contain more than one
back-to-back, complete VDPP packet into its individual packets.

Why this exists: the EMG Band firmware batches multiple VDPP SENSOR_DATA
packets into one BLE NOTIFY (see task_ble_service.c's
VIKZAR_EMG_STREAM_BATCH_SIZE — 500 Hz sampling would otherwise mean 500
NOTIFY calls/second). Each embedded packet is byte-identical to a
standalone one; only how many travel in one BLE write differs. Without
splitting, BLEReceiver would wrap an entire batched buffer into a single
RawPacket, and PacketValidator/VDPPv1Decoder would reject it outright
(the packet's own declared payload_length only describes the FIRST
embedded packet, so the actual buffer length would never match — a
LENGTH_MISMATCH rejection that would silently drop every sample in the
batch). Splitting here, in the transport layer, means PacketValidator,
VDPPv1Decoder, and everything downstream never need to know batching
exists at all — they see the same one-complete-packet-per-RawPacket
shape as an unbatched Smart Pod notification. Not a VDPP redesign: this
module does no decoding and no CRC validation, only byte-counting using
the one wire fact every VDPP packet already declares about itself (its
own payload_length). A malformed or corrupted embedded packet is not
caught here — it is still caught downstream, per-packet, by
PacketValidator/VDPPv1Decoder exactly as today; this module's only job
is finding packet boundaries, not judging packet validity.

Header layout assumed here (see app.etl.validation.vdpp's module
docstring for the same 22-byte layout, and firmware's vdpp.h,
VDPP_HEADER_SIZE): payload_length is a little-endian uint16 at byte
offset 20-21 of a fixed 22-byte header. A CRC-16 trailer (2 bytes)
follows the payload. This module duplicates that byte-offset knowledge
locally rather than importing app.etl.validation.vdpp's private
constants, matching this codebase's established precedent (see
vdpp_helpers.py's own docstring) of small, intentional duplication for
module independence over reaching into another module's internals.
"""

from __future__ import annotations

import struct
from typing import List

_HEADER_SIZE = 22
_CRC_SIZE = 2
_PAYLOAD_LENGTH_OFFSET = 20
_PAYLOAD_LENGTH_STRUCT = struct.Struct("<H")


def split_vdpp_packets(buffer: bytes) -> List[bytes]:
    """
    Split `buffer` into zero or more complete VDPP packets, using only
    each packet's own declared payload_length to find boundaries.

    Args:
        buffer: Raw bytes from one BLE notification. May contain a
            single packet (the common, unbatched case — returned as a
            one-element list, unchanged), multiple concatenated packets
            (the batched EMG Band case), or trailing bytes too short to
            form another complete packet (dropped, not returned).

    Returns:
        A list of byte slices, each exactly one complete packet
        (header + payload + CRC trailer) by length — not validated for
        magic/version/CRC correctness, only for having enough bytes to
        exist. An empty list if `buffer` is too short to contain even
        one packet's header.
    """
    packets: List[bytes] = []
    offset = 0
    remaining = len(buffer)

    while remaining >= _HEADER_SIZE:
        (payload_length,) = _PAYLOAD_LENGTH_STRUCT.unpack_from(
            buffer, offset + _PAYLOAD_LENGTH_OFFSET
        )
        packet_length = _HEADER_SIZE + payload_length + _CRC_SIZE

        if packet_length > remaining:
            # Not enough bytes left for a complete packet — a truncated
            # trailing fragment. Dropped, not returned; the caller has
            # no way to know if more bytes are coming in a later
            # notification, and VDPP packets are never split across
            # notifications by design (batching only concatenates whole
            # packets).
            break

        packets.append(buffer[offset : offset + packet_length])
        offset += packet_length
        remaining -= packet_length

    return packets
