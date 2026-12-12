import unittest

from ml.feature_contract import (
    MidiEvent,
    MidiFeatureExtractor,
    SEQUENCE_GAP_OFFSET,
    SEQUENCE_INTERVAL_OFFSET,
)


class MidiFeatureContractTests(unittest.TestCase):
    def setUp(self):
        self.extractor = MidiFeatureExtractor(1000.0)

    def event(self, kind, sample, channel, data1, data2):
        return MidiEvent(sample, channel, data1, data2, kind)

    def test_feature_order_and_normalization(self):
        features = self.extractor.process(self.event("note_on", 0, 0, 60, 127))
        self.assertEqual(len(features), 404)
        self.assertAlmostEqual(features[60], 0.25)
        self.assertAlmostEqual(features[128 + 60], 0.25)
        self.assertAlmostEqual(features[256 + 60], 0.0)
        self.assertAlmostEqual(features[384], 60 / 127.0)
        self.assertAlmostEqual(features[385], 1.0)
        self.assertEqual(features[386], 0.0)
        self.assertEqual(features[387], 0.0)
        self.assertEqual(features[SEQUENCE_INTERVAL_OFFSET:SEQUENCE_INTERVAL_OFFSET + 8], [0.0] * 8)

    def test_sustain_and_duplicate_note_off(self):
        self.extractor.process(self.event("note_on", 0, 0, 60, 100))
        self.extractor.process(self.event("note_on", 100, 0, 60, 100))
        self.extractor.process(self.event("sustain", 110, 0, 64, 127))
        self.extractor.process(self.event("note_off", 120, 0, 60, 0))
        features = self.extractor.process(self.event("note_on", 200, 0, 61, 80))
        self.assertAlmostEqual(features[60], 0.5)
        self.assertEqual(features[386], 1.0)
        self.extractor.process(self.event("note_off", 210, 0, 60, 0))
        self.extractor.process(self.event("sustain", 220, 0, 64, 0))
        features = self.extractor.process(self.event("note_on", 230, 0, 62, 80))
        self.assertEqual(features[60], 0.0)
        self.assertEqual(features[386], 0.0)

    def test_sequence_context_is_ordered_and_transposition_invariant(self):
        self.extractor.process(self.event("note_on", 0, 0, 60, 100))
        self.extractor.process(self.event("note_on", 100, 0, 64, 100))
        features = self.extractor.process(self.event("note_on", 250, 0, 61, 100))
        self.assertAlmostEqual(features[SEQUENCE_INTERVAL_OFFSET + 6], -1.0 / 24.0)
        self.assertAlmostEqual(features[SEQUENCE_INTERVAL_OFFSET + 7], 3.0 / 24.0)
        self.assertAlmostEqual(features[SEQUENCE_GAP_OFFSET + 6], 0.25)
        self.assertAlmostEqual(features[SEQUENCE_GAP_OFFSET + 7], 0.15)

        shifted = MidiFeatureExtractor(1000.0)
        shifted.process(self.event("note_on", 0, 0, 72, 100))
        shifted.process(self.event("note_on", 100, 0, 76, 100))
        shifted_features = shifted.process(self.event("note_on", 250, 0, 73, 100))
        self.assertEqual(
            features[SEQUENCE_INTERVAL_OFFSET:SEQUENCE_INTERVAL_OFFSET + 8],
            shifted_features[SEQUENCE_INTERVAL_OFFSET:SEQUENCE_INTERVAL_OFFSET + 8],
        )
        self.assertEqual(
            features[SEQUENCE_GAP_OFFSET:SEQUENCE_GAP_OFFSET + 8],
            shifted_features[SEQUENCE_GAP_OFFSET:SEQUENCE_GAP_OFFSET + 8],
        )

    def test_recent_onset_window_and_invalid_channel(self):
        self.assertIsNone(self.extractor.process(self.event("note_on", 0, 16, 60, 100)))
        self.extractor.process(self.event("note_on", 0, 0, 60, 100))
        features = self.extractor.process(self.event("note_on", 501, 0, 61, 100))
        self.assertEqual(features[128 + 60], 0.0)

    def test_unknown_event_is_explicit_error(self):
        with self.assertRaises(ValueError):
            self.extractor.process(self.event("pitch_wheel", 0, 0, 0, 0))


if __name__ == "__main__":
    unittest.main()
