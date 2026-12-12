import unittest

import numpy as np
import torch

from ml.feature_contract import (
    FEATURE_COUNT,
    LEGACY_FEATURE_COUNT,
    SEQUENCE_GAP_OFFSET,
    SEQUENCE_INTERVAL_OFFSET,
)
from ml.train_model import add_sequence_context, augment_transpositions


class TrainModelFeatureTests(unittest.TestCase):
    def test_legacy_rows_gain_ordered_relative_sequence_features(self):
        features = np.zeros((3, LEGACY_FEATURE_COUNT), dtype=np.float32)
        features[:, 384] = np.asarray([60, 64, 61], dtype=np.float32) / 127.0
        features[:, 387] = [0.0, 0.1, 0.15]

        upgraded = add_sequence_context(features, ["session"] * 3, [0, 100, 250])

        self.assertEqual(upgraded.shape, (3, FEATURE_COUNT))
        self.assertAlmostEqual(upgraded[2, SEQUENCE_INTERVAL_OFFSET + 6], -1.0 / 24.0)
        self.assertAlmostEqual(upgraded[2, SEQUENCE_INTERVAL_OFFSET + 7], 3.0 / 24.0)
        self.assertAlmostEqual(upgraded[2, SEQUENCE_GAP_OFFSET + 6], 0.25)
        self.assertAlmostEqual(upgraded[2, SEQUENCE_GAP_OFFSET + 7], 0.15)

    def test_transposition_augmentation_preserves_relative_sequence(self):
        features = torch.zeros((128, FEATURE_COUNT), dtype=torch.float32)
        features[:, 62] = 0.25
        features[:, 128 + 63] = 0.25
        features[:, 256 + 64] = 0.5
        features[:, 384] = 62.0 / 127.0
        features[:, SEQUENCE_INTERVAL_OFFSET + 7] = -1.0 / 24.0
        features[:, SEQUENCE_GAP_OFFSET + 7] = 0.2
        torch.manual_seed(1234)

        augmented = augment_transpositions(features)
        shifts = torch.round((augmented[:, 384] - features[:, 384]) * 127.0).to(torch.int64)

        self.assertTrue(torch.any(shifts != 0))
        self.assertTrue(torch.all((shifts >= -12) & (shifts <= 12)))
        self.assertTrue(
            torch.equal(
                augmented[:, SEQUENCE_INTERVAL_OFFSET:],
                features[:, SEQUENCE_INTERVAL_OFFSET:],
            )
        )
        for row, shift in enumerate(shifts.tolist()):
            self.assertAlmostEqual(float(augmented[row, 62 + shift]), 0.25)
            self.assertAlmostEqual(float(augmented[row, 128 + 63 + shift]), 0.25)
            self.assertAlmostEqual(float(augmented[row, 256 + 64 + shift]), 0.5)


if __name__ == "__main__":
    unittest.main()
