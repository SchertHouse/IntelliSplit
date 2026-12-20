import re
import unittest
from pathlib import Path


FIXTURE_DIR = Path(__file__).parent / "fixtures" / "midi"
TEMPLATE_TYPES = {"LEFT", "RIGHT", "FULL"}
FIXTURE_FILENAME = re.compile(
    r"(?P<piece>.+)_(?P<template>LEFT|RIGHT|FULL)(?:_(?P<take>\d+))?"
)


def _find_pieces():
    pieces = {}
    invalid_filenames = []
    for path in FIXTURE_DIR.glob("*.mid"):
        match = FIXTURE_FILENAME.fullmatch(path.stem)
        if match is None:
            invalid_filenames.append(path.name)
            continue
        group_id = (match.group("piece"), match.group("take") or "")
        template_type = match.group("template")
        templates = pieces.setdefault(group_id, {})
        if template_type in templates:
            invalid_filenames.append(path.name)
            continue
        templates[template_type] = path
    return pieces, invalid_filenames


def _read_vlq(data, offset, limit):
    value = 0
    while offset < limit:
        byte = data[offset]
        offset += 1
        value = (value << 7) | (byte & 0x7F)
        if byte < 0x80:
            return value, offset
    raise ValueError("truncated variable-length quantity")


def _count_note_events(path):
    data = path.read_bytes()
    if len(data) < 14 or data[:4] != b"MThd":
        raise ValueError("missing Standard MIDI File header")

    header_length = int.from_bytes(data[4:8], "big")
    if header_length < 6 or 8 + header_length > len(data):
        raise ValueError("invalid Standard MIDI File header length")

    midi_format = int.from_bytes(data[8:10], "big")
    track_count = int.from_bytes(data[10:12], "big")
    division = int.from_bytes(data[12:14], "big")
    if midi_format not in (0, 1) or track_count == 0:
        raise ValueError("unsupported MIDI format or empty track list")
    if division == 0 or division & 0x8000:
        raise ValueError("expected a nonzero PPQN time division")

    note_ons = 0
    note_offs = 0
    offset = 8 + header_length
    for _ in range(track_count):
        if offset + 8 > len(data) or data[offset : offset + 4] != b"MTrk":
            raise ValueError("missing MIDI track chunk")
        track_length = int.from_bytes(data[offset + 4 : offset + 8], "big")
        offset += 8
        track_end = offset + track_length
        if track_end > len(data):
            raise ValueError("truncated MIDI track chunk")

        running_status = None
        while offset < track_end:
            _, offset = _read_vlq(data, offset, track_end)
            first = data[offset]
            has_first_data = first < 0x80
            if has_first_data:
                if running_status is None:
                    raise ValueError("data byte without running status")
                status = running_status
            else:
                status = first
                offset += 1
                if status < 0xF0:
                    running_status = status
                else:
                    running_status = None

            if status == 0xFF:
                if offset >= track_end:
                    raise ValueError("truncated MIDI meta event")
                offset += 1
                length, offset = _read_vlq(data, offset, track_end)
                offset += length
            elif status in (0xF0, 0xF7):
                length, offset = _read_vlq(data, offset, track_end)
                offset += length
            elif 0x80 <= status <= 0xEF:
                message_type = status & 0xF0
                data_length = 1 if message_type in (0xC0, 0xD0) else 2
                if has_first_data:
                    values = [first] + list(data[offset : offset + data_length - 1])
                    offset += data_length - 1
                else:
                    values = list(data[offset : offset + data_length])
                    offset += data_length
                if len(values) != data_length or offset > track_end:
                    raise ValueError("truncated MIDI channel event")
                if message_type == 0x90 and values[1] > 0:
                    note_ons += 1
                elif message_type == 0x80 or (
                    message_type == 0x90 and values[1] == 0
                ):
                    note_offs += 1
            else:
                system_lengths = {
                    0xF1: 1,
                    0xF2: 2,
                    0xF3: 1,
                    0xF6: 0,
                    0xF8: 0,
                    0xF9: 0,
                    0xFA: 0,
                    0xFB: 0,
                    0xFC: 0,
                    0xFD: 0,
                    0xFE: 0,
                }
                if status not in system_lengths:
                    raise ValueError("unsupported MIDI system event")
                offset += system_lengths[status]

            if offset > track_end:
                raise ValueError("event exceeds MIDI track boundary")

        offset = track_end

    if offset != len(data):
        raise ValueError("unexpected data after MIDI track chunks")
    if note_ons == 0:
        raise ValueError("MIDI file contains no Note On events")
    return note_ons, note_offs


class MidiRegressionFixtureTests(unittest.TestCase):
    def test_each_piece_has_left_right_and_full_files(self):
        pieces, invalid_filenames = _find_pieces()
        self.assertEqual(invalid_filenames, [])
        self.assertTrue(pieces, "no MIDI regression fixture groups found")
        for piece_id, templates in pieces.items():
            with self.subTest(piece=piece_id):
                self.assertEqual(set(templates), TEMPLATE_TYPES)

    def test_all_reference_midis_are_well_formed_and_contain_notes(self):
        pieces, _ = _find_pieces()
        for piece, templates in pieces.items():
            for template_type, path in templates.items():
                with self.subTest(piece=piece, template=template_type, filename=path.name):
                    note_ons, _ = _count_note_events(path)
                    self.assertGreater(note_ons, 0)


if __name__ == "__main__":
    unittest.main()
