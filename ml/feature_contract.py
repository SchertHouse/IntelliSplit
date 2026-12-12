from dataclasses import dataclass


NOTE_COUNT = 128
BASE_FEATURE_COUNT = 388
LEGACY_FEATURE_COUNT = BASE_FEATURE_COUNT
SEQUENCE_HISTORY_LENGTH = 8
SEQUENCE_INTERVAL_OFFSET = BASE_FEATURE_COUNT
SEQUENCE_GAP_OFFSET = SEQUENCE_INTERVAL_OFFSET + SEQUENCE_HISTORY_LENGTH
FEATURE_COUNT = SEQUENCE_GAP_OFFSET + SEQUENCE_HISTORY_LENGTH
RECENT_ONSET_CAPACITY = 64
RECENT_ONSET_WINDOW_MS = 500


@dataclass(frozen=True)
class MidiEvent:
    sample_time: int
    channel: int
    data1: int
    data2: int
    kind: str


class MidiFeatureExtractor:
    def __init__(self, sample_rate: float = 48000.0):
        self.reset(sample_rate)

    def reset(self, sample_rate: float) -> None:
        self.sample_rate = sample_rate if sample_rate > 0 else 48000.0
        self.notes = [
            [{"started_at": 0, "key_down": 0, "sustained": 0} for _ in range(NOTE_COUNT)]
            for _ in range(16)
        ]
        self.sustain = [False] * 16
        self.recent_counts = [0] * NOTE_COUNT
        self.recent_onsets = []
        self.last_event_sample = 0
        self.last_note_on_sample = 0
        self.has_previous_note_on = False
        self.sequence_onsets = []

    def process(self, event: MidiEvent):
        sample_time = max(self.last_event_sample, event.sample_time)
        self.last_event_sample = sample_time
        self._prune_recent(sample_time)

        if not 0 <= event.channel < 16 or not 0 <= event.data1 < NOTE_COUNT:
            return None

        note = self.notes[event.channel][event.data1]
        if event.kind == "note_on":
            if note["key_down"] + note["sustained"] == 0:
                note["started_at"] = sample_time
            note["key_down"] = min(note["key_down"] + 1, 65535)
            self._add_recent(sample_time, event.data1)
            features = self._features(event, sample_time)
            self._add_sequence_features(features, event.data1, sample_time)
            self.sequence_onsets.append((sample_time, event.data1))
            if len(self.sequence_onsets) > SEQUENCE_HISTORY_LENGTH:
                self.sequence_onsets.pop(0)
            self.last_note_on_sample = sample_time
            self.has_previous_note_on = True
            return features

        if event.kind == "note_off":
            if note["key_down"] > 0:
                note["key_down"] -= 1
                if self.sustain[event.channel]:
                    note["sustained"] = min(note["sustained"] + 1, 65535)
                if note["key_down"] == 0 and note["sustained"] == 0:
                    note["started_at"] = 0
            return None

        if event.kind == "sustain":
            sustain_on = event.data2 >= 64
            if self.sustain[event.channel] and not sustain_on:
                for channel_note in self.notes[event.channel]:
                    channel_note["sustained"] = 0
                    if channel_note["key_down"] == 0:
                        channel_note["started_at"] = 0
            self.sustain[event.channel] = sustain_on
            return None

        raise ValueError(f"Unknown MIDI event kind: {event.kind}")

    def _add_sequence_features(self, features, pitch, sample_time):
        padding = SEQUENCE_HISTORY_LENGTH - len(self.sequence_onsets)
        for index, (onset_time, onset_pitch) in enumerate(self.sequence_onsets):
            feature_index = padding + index
            interval = max(-1.0, min(1.0, (onset_pitch - pitch) / 24.0))
            gap = min((sample_time - onset_time) / self.sample_rate, 1.0)
            features[SEQUENCE_INTERVAL_OFFSET + feature_index] = interval
            features[SEQUENCE_GAP_OFFSET + feature_index] = gap

    def _prune_recent(self, sample_time: int) -> None:
        window = int(self.sample_rate * RECENT_ONSET_WINDOW_MS / 1000.0)
        while self.recent_onsets and sample_time - self.recent_onsets[0][0] > window:
            _, note = self.recent_onsets.pop(0)
            self.recent_counts[note] -= 1

    def _add_recent(self, sample_time: int, note: int) -> None:
        if len(self.recent_onsets) == RECENT_ONSET_CAPACITY:
            _, old_note = self.recent_onsets.pop(0)
            self.recent_counts[old_note] -= 1
        self.recent_onsets.append((sample_time, note))
        self.recent_counts[note] += 1

    def _features(self, event: MidiEvent, sample_time: int):
        features = [0.0] * FEATURE_COUNT
        any_sustain = any(self.sustain)

        for pitch in range(NOTE_COUNT):
            active_count = 0
            oldest_start = sample_time
            for channel in range(16):
                state = self.notes[channel][pitch]
                active_count += state["key_down"] + state["sustained"]
                if state["key_down"] or state["sustained"]:
                    oldest_start = min(oldest_start, state["started_at"])

            features[pitch] = min(active_count, 4) / 4.0
            features[128 + pitch] = min(self.recent_counts[pitch], 4) / 4.0
            held_seconds = (sample_time - oldest_start) / self.sample_rate
            features[256 + pitch] = min(held_seconds, 2.0) / 2.0

        features[384] = event.data1 / 127.0
        features[385] = event.data2 / 127.0
        features[386] = 1.0 if any_sustain else 0.0
        if self.has_previous_note_on:
            interval = (sample_time - self.last_note_on_sample) / self.sample_rate
            features[387] = min(interval, 1.0)
        return features
