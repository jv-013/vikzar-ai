"""
VDPP v1.x decoder — the real, production Vikzar Device Data Protocol.

Implements the frozen wire protocol built in
firmware/vikzar-pod-firmware/components/vdpp (see that component's
vdpp.h / vdpp_payloads.h, which are the authoritative byte-layout
source this module was written against). This is a genuinely different,
incompatible protocol from app.etl.validation.vdpp_v01's VDPPv01Decoder,
despite an unfortunate coincidence documented below.

*** PROTOCOL_VERSION COLLISION — READ BEFORE REGISTERING THIS DECODER ***
Both this decoder and VDPPv01Decoder declare PROTOCOL_VERSION = 0x01 on
the wire, because that is genuinely the byte each protocol's own spec
puts there (VDPP_v0.1.md's "0x01" and the firmware's
VDPP_PROTOCOL_VERSION_1_0 are unrelated decisions that happened to
choose the same number). PacketValidator dispatches purely by
`(protocol_version, packet_type)` read from the packet's own bytes
(see validator.py) — so a single PacketValidator instance CANNOT have
both VDPPv01Decoder and VDPPv1Decoder registered for packet_type 0x01
(SENSOR_DATA) or 0x02 (HEARTBEAT) at once; the second registration
would silently shadow the first in the `decoders` dict passed to
PacketValidator.__init__. The two protocols are also structurally
incompatible (19-byte vs. 22-byte header; different payload shapes), so
a packet from one would very likely fail to decode as the other anyway
rather than being silently misread — but the dict-key collision itself
is real and is a decision for whoever wires up the actual
PacketValidator instance used in production (this module does not
construct one), not something this module resolves unilaterally.
VDPPv01Decoder is described elsewhere as a "development-only" protocol
"no physical device implements" — if that is still true when this
decoder is wired up, the natural resolution is to stop registering
VDPPv01Decoder at all, but that is a pipeline-composition decision
outside this module's scope. See app.etl.receiver.vikzar_smart_pod_receiver
for where this decoder is actually registered for production use.

Also unlike VDPPv01Decoder, this module decodes packets for a real
device identifier space that distinguishes left/right laterality
(vdpp_device_identifier_t in vdpp.h has 4 values: SMART_POD_LEFT,
SMART_POD_RIGHT, EMG_BAND_LEFT, EMG_BAND_RIGHT) while
app.config.etl_config only defines two undifferentiated logical device
ids (SMART_POD_DEVICE_ID, EMG_BAND_DEVICE_ID, no laterality) — those
remain the DEFAULT device_identifier -> device_id mapping this decoder
uses when constructed with no arguments (VDPPv1Decoder()), for full
backward compatibility with every existing single-device caller (both
lateralities of a role still collapse onto that role's one etl_config
id by default). For a real two-Smart-Pod/two-EMG-Band-per-player
deployment, the mapping is now an optional constructor argument
(`device_identifier_to_device_id`) rather than hardcoded — this decoder
does not itself decide what a laterality-aware mapping should look like
(that is a deployment-topology decision, not a protocol-decoding one);
see app.etl.production_pipeline.production_device_identifier_mapping()
for where the actual 4-distinct-device_id mapping used in production is
defined and injected.

Similarly, the header's mount_location and status_flags fields (bytes
5-6, see vdpp_header_t) are read and exist nowhere in v0.1's smaller
header — but ValidatedPacket (packet.py) has no field to carry them
forward, and this module does not modify packet.py. They are unpacked
as part of framing but not exposed on the returned ValidatedPacket.
Extending ValidatedPacket with these fields, if ever needed, is out of
scope here.

DEVICE_INFO (packet_type 0x03) is framed by the spec but not decoded by
this module, mirroring VDPPv01Decoder's own precedent for not-yet-needed
packet types. Only SENSOR_DATA and HEARTBEAT are decoded, matching the
two characteristics laptop integration currently subscribes to (see
app.etl.receiver.vikzar_smart_pod_transport). COMMAND_REQ/COMMAND_ACK
(laptop<->device time sync and capture control) are likewise out of
scope: nothing in this phase writes to or reads from the Command & Sync
characteristic.
"""

from __future__ import annotations

import struct
from typing import Dict, Mapping, Optional, Tuple

from app.config import etl_config
from app.etl.receiver import RawPacket

from .exceptions import PacketDecodeError
from .packet import ValidatedPacket
from .rejection import RejectionReason
from .validator import PACKET_ENVELOPE_MAGIC

PROTOCOL_VERSION: int = 0x01
"""VDPP_PROTOCOL_VERSION_1_0 in firmware vdpp.h. See module docstring —
this value collides with vdpp_v01.PROTOCOL_VERSION; the two are
different, incompatible protocols that happen to share this byte."""

PACKET_TYPE_SENSOR_DATA: int = 0x01
PACKET_TYPE_HEARTBEAT: int = 0x02
PACKET_TYPE_DEVICE_INFO: int = 0x03
"""DEVICE_INFO is framed by the spec but not implemented by this
decoder — see module docstring."""

DEVICE_IDENTIFIER_SMART_POD_LEFT: int = 0x01
DEVICE_IDENTIFIER_SMART_POD_RIGHT: int = 0x02
DEVICE_IDENTIFIER_EMG_BAND_LEFT: int = 0x03
DEVICE_IDENTIFIER_EMG_BAND_RIGHT: int = 0x04

_DEVICE_IDENTIFIER_TO_DEVICE_ID: Dict[int, str] = {
    DEVICE_IDENTIFIER_SMART_POD_LEFT: etl_config.SMART_POD_DEVICE_ID,
    DEVICE_IDENTIFIER_SMART_POD_RIGHT: etl_config.SMART_POD_DEVICE_ID,
    DEVICE_IDENTIFIER_EMG_BAND_LEFT: etl_config.EMG_BAND_DEVICE_ID,
    DEVICE_IDENTIFIER_EMG_BAND_RIGHT: etl_config.EMG_BAND_DEVICE_ID,
}
"""See module docstring — both lateralities of a role collapse onto
that role's single etl_config device id; a known gap for future
two-pod-per-player deployments."""

_SMART_POD_IDENTIFIERS = frozenset(
    {DEVICE_IDENTIFIER_SMART_POD_LEFT, DEVICE_IDENTIFIER_SMART_POD_RIGHT}
)

_HEADER_STRUCT = struct.Struct("<2sBBBBBBIQH")
# magic(2s) version(B) packet_type(B) device_identifier(B)
# mount_location(B) status_flags(B) reserved(B) sequence_number(I)
# device_timestamp_ms(Q) payload_length(H)
_HEADER_SIZE = _HEADER_STRUCT.size  # 22, matches firmware's VDPP_HEADER_SIZE
_CRC_SIZE = 2
_MIN_PACKET_SIZE = _HEADER_SIZE + _CRC_SIZE  # 24
_CRC_STRUCT = struct.Struct("<H")

_SMART_POD_V1_0_PAYLOAD_STRUCT = struct.Struct("<hhhhhhHHH")
_SMART_POD_V1_0_CHANNEL_NAMES: Tuple[str, ...] = (
    "accel_x", "accel_y", "accel_z",
    "gyro_x", "gyro_y", "gyro_z",
    # Indexed rather than anatomically named — see VDPPv01Decoder's
    # identical rationale in vdpp_v01.py: the Smart Pod is
    # mount-agnostic, so channel names must not bake in a body-region
    # assumption.
    "fsr_1", "fsr_2", "fsr_3",
)

_SMART_POD_V1_1_PAYLOAD_STRUCT = struct.Struct("<hhhhhhHHHhhh")
_SMART_POD_V1_1_CHANNEL_NAMES: Tuple[str, ...] = _SMART_POD_V1_0_CHANNEL_NAMES + (
    "adxl372_x", "adxl372_y", "adxl372_z",
)

_EMG_BAND_PAYLOAD_STRUCT = struct.Struct("<HHH")
_EMG_BAND_CHANNEL_NAMES: Tuple[str, ...] = ("quadriceps", "hamstring", "raw_emg_ref")

_HEARTBEAT_PAYLOAD_STRUCT = struct.Struct("<BHb")
_HEARTBEAT_CHANNEL_NAMES: Tuple[str, ...] = (
    "battery_percentage", "battery_millivolts", "board_temperature_c",
)


def _crc16_ccitt_false(data: bytes) -> int:
    """CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection/XOR-out).
    Same algorithm as vdpp_v01._crc16_ccitt_false and firmware's
    vdpp_crc16_ccitt_false() — duplicated locally rather than imported,
    matching this codebase's existing precedent (see vdpp_v01.py) of
    each decoder owning its protocol's logic independently."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


class VDPPv1Decoder:
    """
    Decodes real/production VDPP SENSOR_DATA and HEARTBEAT packets
    (Vikzar Smart Pod and EMG Band), per
    firmware/vikzar-pod-firmware/components/vdpp.

    See the module docstring for the protocol_version collision with
    VDPPv01Decoder and other documented gaps. Every structural or
    integrity failure raises PacketDecodeError with a specific
    RejectionReason; nothing is ever silently repaired or guessed at.
    """

    def __init__(
        self, device_identifier_to_device_id: Optional[Mapping[int, str]] = None
    ) -> None:
        """
        Args:
            device_identifier_to_device_id: Overrides the default
                wire device_identifier -> ETL device_id mapping (see
                module docstring). Defaults to the collapsed,
                laterality-blind mapping every existing single-device
                caller already depends on — passing None (the default)
                changes nothing about this decoder's behavior. A caller
                building a real multi-device (left+right) session
                supplies its own 4-entry mapping instead.
        """
        self._device_identifier_to_device_id: Dict[int, str] = (
            dict(device_identifier_to_device_id)
            if device_identifier_to_device_id is not None
            else dict(_DEVICE_IDENTIFIER_TO_DEVICE_ID)
        )

    def decode(self, raw_packet: RawPacket) -> ValidatedPacket:
        """
        Decode one VDPP v1.x SENSOR_DATA or HEARTBEAT packet.

        Args:
            raw_packet: The packet to decode. Not mutated.

        Returns:
            The decoded ValidatedPacket.

        Raises:
            PacketDecodeError: On any structural or integrity failure.
        """
        payload = raw_packet.payload

        if len(payload) < _MIN_PACKET_SIZE:
            raise PacketDecodeError(RejectionReason.TOO_SHORT)

        (
            magic,
            version,
            packet_type,
            device_identifier,
            _mount_location,
            _status_flags,
            _reserved,
            sequence_number,
            device_timestamp_ms,
            payload_length,
        ) = _HEADER_STRUCT.unpack_from(payload, 0)

        # PacketValidator already checks the envelope magic before ever
        # dispatching to a decoder — re-checking here is deliberate
        # defensive programming, matching VDPPv01Decoder's precedent:
        # this decoder must stay correct standalone, not merely as a
        # component only safe when invoked through PacketValidator.
        if magic != PACKET_ENVELOPE_MAGIC:
            raise PacketDecodeError(RejectionReason.INVALID_MAGIC)

        if version != PROTOCOL_VERSION:
            raise PacketDecodeError(
                RejectionReason.UNRECOGNIZED_PROTOCOL_VERSION, protocol_version=version
            )

        if packet_type not in (PACKET_TYPE_SENSOR_DATA, PACKET_TYPE_HEARTBEAT):
            raise PacketDecodeError(
                RejectionReason.UNRECOGNIZED_PACKET_TYPE,
                protocol_version=version,
                packet_type=packet_type,
            )

        expected_total_length = _HEADER_SIZE + payload_length + _CRC_SIZE
        if len(payload) != expected_total_length:
            raise PacketDecodeError(
                RejectionReason.LENGTH_MISMATCH,
                protocol_version=version,
                packet_type=packet_type,
            )

        crc_offset = _HEADER_SIZE + payload_length
        (received_crc,) = _CRC_STRUCT.unpack_from(payload, crc_offset)
        computed_crc = _crc16_ccitt_false(payload[:crc_offset])
        if received_crc != computed_crc:
            raise PacketDecodeError(
                RejectionReason.CHECKSUM_FAILURE,
                protocol_version=version,
                packet_type=packet_type,
            )

        expected_device_id = self._device_identifier_to_device_id.get(device_identifier)
        if expected_device_id is None:
            raise PacketDecodeError(
                RejectionReason.UNRECOGNIZED_DEVICE_IDENTIFIER,
                protocol_version=version,
                packet_type=packet_type,
            )
        if expected_device_id != raw_packet.device_id:
            raise PacketDecodeError(
                RejectionReason.DEVICE_IDENTITY_MISMATCH,
                protocol_version=version,
                packet_type=packet_type,
            )

        body = payload[_HEADER_SIZE:crc_offset]
        if packet_type == PACKET_TYPE_SENSOR_DATA:
            raw_channels = self._decode_sensor_data(
                device_identifier, body, version, packet_type
            )
        else:
            raw_channels = self._decode_heartbeat(body, version, packet_type)

        return ValidatedPacket(
            device_id=raw_packet.device_id,
            received_at=raw_packet.received_at,
            protocol_version=version,
            packet_type=packet_type,
            sequence_number=sequence_number,
            device_timestamp_ms=device_timestamp_ms,
            raw_channels=raw_channels,
        )

    def _decode_sensor_data(
        self,
        device_identifier: int,
        body: bytes,
        version: int,
        packet_type: int,
    ) -> Mapping[str, int]:
        if device_identifier in _SMART_POD_IDENTIFIERS:
            # v1.0 (18 bytes, no ADXL372) and v1.1 (24 bytes, +ADXL372)
            # are both valid Smart Pod SENSOR_DATA shapes under the same
            # wire protocol_version — see VDPP_PAYLOAD_LEN_SMART_POD_
            # SENSOR_DATA_V1_1's comment in firmware vdpp.h. Dispatch by
            # the payload's actual length, not a separate version field
            # (there isn't one).
            if len(body) == _SMART_POD_V1_1_PAYLOAD_STRUCT.size:
                payload_struct = _SMART_POD_V1_1_PAYLOAD_STRUCT
                channel_names = _SMART_POD_V1_1_CHANNEL_NAMES
            elif len(body) == _SMART_POD_V1_0_PAYLOAD_STRUCT.size:
                payload_struct = _SMART_POD_V1_0_PAYLOAD_STRUCT
                channel_names = _SMART_POD_V1_0_CHANNEL_NAMES
            else:
                raise PacketDecodeError(
                    RejectionReason.LENGTH_MISMATCH,
                    protocol_version=version,
                    packet_type=packet_type,
                )
        else:
            # device_identifier is guaranteed to be an EMG Band id here:
            # it was already resolved via _DEVICE_IDENTIFIER_TO_DEVICE_ID
            # above, whose keys are exactly the union of the Smart Pod
            # and EMG Band identifier sets.
            payload_struct = _EMG_BAND_PAYLOAD_STRUCT
            channel_names = _EMG_BAND_CHANNEL_NAMES
            if len(body) != payload_struct.size:
                raise PacketDecodeError(
                    RejectionReason.LENGTH_MISMATCH,
                    protocol_version=version,
                    packet_type=packet_type,
                )

        return self._unpack(payload_struct, channel_names, body, version, packet_type)

    def _decode_heartbeat(
        self, body: bytes, version: int, packet_type: int
    ) -> Mapping[str, int]:
        if len(body) != _HEARTBEAT_PAYLOAD_STRUCT.size:
            raise PacketDecodeError(
                RejectionReason.LENGTH_MISMATCH,
                protocol_version=version,
                packet_type=packet_type,
            )
        return self._unpack(
            _HEARTBEAT_PAYLOAD_STRUCT, _HEARTBEAT_CHANNEL_NAMES, body, version, packet_type
        )

    @staticmethod
    def _unpack(
        payload_struct: struct.Struct,
        channel_names: Tuple[str, ...],
        body: bytes,
        version: int,
        packet_type: int,
    ) -> Mapping[str, int]:
        try:
            values = payload_struct.unpack(body)
        except struct.error as exc:
            raise PacketDecodeError(
                RejectionReason.DECODE_ERROR,
                protocol_version=version,
                packet_type=packet_type,
            ) from exc
        return dict(zip(channel_names, values))
