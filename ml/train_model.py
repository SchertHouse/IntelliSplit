#!/usr/bin/env python3
"""Train and export the IntelliSplit RIGHT/LEFT classifier from labeled feature rows."""

import argparse
import csv
import json
import math
import random
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
import torch
from torch import nn
from torch.utils.data import DataLoader, TensorDataset

from ml.feature_contract import (
    FEATURE_COUNT,
    LEGACY_FEATURE_COUNT,
    SEQUENCE_GAP_OFFSET,
    SEQUENCE_HISTORY_LENGTH,
    SEQUENCE_INTERVAL_OFFSET,
)


FEATURE_VERSION = 2
LABELS = {"RIGHT": 0, "LEFT": 1}


class HandClassifier(nn.Module):
    def __init__(self):
        super().__init__()
        self.layers = nn.Sequential(
            nn.Linear(FEATURE_COUNT, 64),
            nn.ReLU(),
            nn.Linear(64, 2),
        )

    def forward(self, features):
        return self.layers(features)


def load_rows(path: Path):
    expected = {"session_id", "sample_time", "label"}
    features = []
    labels = []
    sessions = []
    times = []

    with path.open("r", newline="", encoding="utf-8") as csv_file:
        reader = csv.DictReader(csv_file)
        if reader.fieldnames is None or not expected.issubset(reader.fieldnames):
            raise ValueError("CSV must include session_id, sample_time and label columns")
        legacy_names = [f"f{index}" for index in range(LEGACY_FEATURE_COUNT)]
        feature_names = [f"f{index}" for index in range(FEATURE_COUNT)]
        if reader.fieldnames not in (
            ["session_id", "sample_time", "label", *legacy_names],
            ["session_id", "sample_time", "label", *feature_names],
        ):
            raise ValueError(
                f"CSV must contain exactly {LEGACY_FEATURE_COUNT} or {FEATURE_COUNT} ordered feature columns"
            )
        input_feature_count = len(reader.fieldnames) - 3

        for line_number, row in enumerate(reader, start=2):
            label = row["label"].strip().upper()
            if label not in LABELS:
                raise ValueError(f"Invalid RIGHT/LEFT label on CSV line {line_number}")
            try:
                sample_time = int(row["sample_time"])
                values = [float(row[f"f{index}"]) for index in range(input_feature_count)]
            except (TypeError, ValueError) as error:
                raise ValueError(f"Invalid sample time or feature value on CSV line {line_number}") from error
            if sample_time < 0 or not all(math.isfinite(value) for value in values):
                raise ValueError(f"Non-finite or negative data on CSV line {line_number}")
            if (
                any(value < 0.0 or value > 1.0 for value in values[:LEGACY_FEATURE_COUNT])
                or any(value < -1.0 or value > 1.0 for value in values[SEQUENCE_INTERVAL_OFFSET:SEQUENCE_GAP_OFFSET])
                or any(value < 0.0 or value > 1.0 for value in values[SEQUENCE_GAP_OFFSET:])
            ):
                raise ValueError(f"Feature values are outside their contract range on CSV line {line_number}")

            sessions.append(row["session_id"])
            times.append(sample_time)
            labels.append(LABELS[label])
            features.append(values)

    if not features:
        raise ValueError("Training CSV contains no labeled examples")
    features = np.asarray(features, dtype=np.float32)
    if input_feature_count == LEGACY_FEATURE_COUNT:
        features = add_sequence_context(features, sessions, times)
    return features, np.asarray(labels, dtype=np.int64), sessions, times


def add_sequence_context(features, sessions, times):
    """Upgrade legacy rows using their per-session onset intervals."""
    upgraded = np.zeros((len(features), FEATURE_COUNT), dtype=np.float32)
    upgraded[:, :LEGACY_FEATURE_COUNT] = features
    grouped = {}
    for index, session in enumerate(sessions):
        grouped.setdefault(session, []).append(index)

    for indices in grouped.values():
        indices.sort(key=lambda index: (times[index], index))
        history = []
        for position, index in enumerate(indices):
            current_pitch = int(round(float(features[index, 384]) * 127.0))
            padding = SEQUENCE_HISTORY_LENGTH - len(history)
            for history_index, (prior_pitch, prior_position) in enumerate(history):
                feature_index = padding + history_index
                interval = max(-1.0, min(1.0, (prior_pitch - current_pitch) / 24.0))
                gap_seconds = sum(
                    float(features[indices[step], 387])
                    for step in range(prior_position + 1, position + 1)
                )
                upgraded[index, SEQUENCE_INTERVAL_OFFSET + feature_index] = interval
                upgraded[index, SEQUENCE_GAP_OFFSET + feature_index] = min(gap_seconds, 1.0)
            history.append((current_pitch, position))
            if len(history) > SEQUENCE_HISTORY_LENGTH:
                history.pop(0)
    return upgraded


def augment_transpositions(batch_features):
    """Apply a pitch shift that preserves all observed notes and interval features."""
    profiles = batch_features[:, :LEGACY_FEATURE_COUNT - 4].reshape(-1, 3, 128)
    occupied = profiles.abs().sum(dim=1) > 0
    pitches = torch.arange(128, dtype=torch.int64, device=batch_features.device)
    min_pitch = torch.where(occupied, pitches, 128).amin(dim=1)
    max_pitch = torch.where(occupied, pitches, -1).amax(dim=1)
    current_pitch = torch.round(batch_features[:, 384] * 127.0).to(torch.int64)
    min_pitch = torch.minimum(min_pitch, current_pitch)
    max_pitch = torch.maximum(max_pitch, current_pitch)
    low = torch.maximum(torch.full_like(min_pitch, -12), -min_pitch)
    high = torch.minimum(torch.full_like(max_pitch, 12), 127 - max_pitch)
    random_values = torch.rand(batch_features.shape[0], device=batch_features.device)
    shifts = low + torch.floor(random_values * (high - low + 1)).to(torch.int64)

    shifted_profiles = torch.zeros_like(profiles)
    destinations = (pitches.unsqueeze(0) + shifts.unsqueeze(1)).clamp(0, 127)
    shifted_profiles.scatter_add_(
        2,
        destinations.unsqueeze(1).expand(-1, profiles.shape[1], -1),
        profiles,
    )
    augmented = batch_features.clone()
    augmented[:, :LEGACY_FEATURE_COUNT - 4] = shifted_profiles.reshape(
        -1, LEGACY_FEATURE_COUNT - 4
    )
    augmented[:, 384] = (current_pitch + shifts).to(torch.float32) / 127.0
    return augmented


def chronological_split(sessions, times, labels, validation_fraction):
    groups = {}
    for index, (session, timestamp) in enumerate(zip(sessions, times)):
        groups.setdefault(session, []).append((timestamp, index))

    training = []
    validation = []
    for examples in groups.values():
        examples.sort(key=lambda item: (item[0], item[1]))
        if len(examples) < 2:
            raise ValueError("Each labeled session needs at least two Note On examples for temporal hold-out")
        split_at = int(len(examples) * (1.0 - validation_fraction))
        split_at = max(1, min(split_at, len(examples) - 1))
        training.extend(index for _, index in examples[:split_at])
        validation.extend(index for _, index in examples[split_at:])

    if set(labels[training].tolist()) != {0, 1}:
        raise ValueError("Training portion must contain both RIGHT and LEFT examples")
    if set(labels[validation].tolist()) != {0, 1}:
        raise ValueError("Temporal hold-out must contain both RIGHT and LEFT examples")
    return np.asarray(training), np.asarray(validation)


def calculate_metrics(model, features, labels, confidence_threshold):
    with torch.no_grad():
        probabilities = torch.softmax(model(features), dim=1)
        no_history_features = features.clone()
        no_history_features[:, SEQUENCE_INTERVAL_OFFSET:] = 0.0
        no_history_probabilities = torch.softmax(model(no_history_features), dim=1)

    expected_right = labels.eq(LABELS["RIGHT"])
    right_scores = torch.where(
        expected_right, probabilities[:, 0], no_history_probabilities[:, 0]
    )
    left_scores = torch.where(
        expected_right, no_history_probabilities[:, 1], probabilities[:, 1]
    )
    candidate_scores = torch.stack((right_scores, left_scores), dim=1)
    confidence, predictions = candidate_scores.max(dim=1)
    confidence = confidence / candidate_scores.sum(dim=1).clamp_min(1.0e-8)
    correct = predictions.eq(labels)
    coverage = confidence.ge(confidence_threshold)
    return {
        "accuracy": float(correct.float().mean().item()),
        "coverage": float(coverage.float().mean().item()),
        "covered_accuracy": float(correct[coverage].float().mean().item()) if coverage.any() else 0.0,
    }


def train(args):
    random.seed(args.seed)
    np.random.seed(args.seed)
    torch.manual_seed(args.seed)
    torch.set_num_threads(1)

    features, labels, sessions, times = load_rows(args.csv)
    training_indices, validation_indices = chronological_split(
        sessions, times, labels, args.validation_fraction
    )
    train_features = torch.from_numpy(features[training_indices])
    train_labels = torch.from_numpy(labels[training_indices])
    validation_features = torch.from_numpy(features[validation_indices])
    validation_labels = torch.from_numpy(labels[validation_indices])

    dataset = TensorDataset(train_features, train_labels)
    loader = DataLoader(dataset, batch_size=args.batch_size, shuffle=True, drop_last=False)
    model = HandClassifier()
    optimizer = torch.optim.Adam(model.parameters(), lr=args.learning_rate)
    criterion = nn.CrossEntropyLoss()
    for _ in range(args.epochs):
        model.train()
        for batch_features, batch_labels in loader:
            optimizer.zero_grad(set_to_none=True)
            batch_features = augment_transpositions(batch_features)
            loss = criterion(model(batch_features), batch_labels)
            loss.backward()
            optimizer.step()

    model.eval()
    with torch.no_grad():
        metrics = calculate_metrics(
            model, validation_features, validation_labels, args.confidence_threshold
        )

    args.output.parent.mkdir(parents=True, exist_ok=True)
    export_sample = torch.zeros((1, FEATURE_COUNT), dtype=torch.float32)
    torch.onnx.export(
        model,
        export_sample,
        args.output,
        input_names=["features"],
        output_names=["logits"],
        dynamic_axes={"features": {0: "batch"}, "logits": {0: "batch"}},
        opset_version=17,
        dynamo=False,
    )

    onnx_model = onnx.load(args.output)
    metadata_fields = {
        "intellisplit.feature_version": str(FEATURE_VERSION),
        "intellisplit.label_order": "RIGHT,LEFT",
        "intellisplit.confidence_threshold": str(args.confidence_threshold),
    }
    for key, value in metadata_fields.items():
        entry = onnx_model.metadata_props.add()
        entry.key = key
        entry.value = value
    onnx.save(onnx_model, args.output)
    onnx.checker.check_model(onnx_model)
    runtime = ort.InferenceSession(str(args.output), providers=["CPUExecutionProvider"])
    sample = features[validation_indices[: min(8, len(validation_indices))]]
    with torch.no_grad():
        expected = model(torch.from_numpy(sample)).numpy()
    actual = runtime.run(["logits"], {"features": sample})[0]
    if not np.allclose(expected, actual, rtol=1e-4, atol=1e-5):
        raise RuntimeError("ONNX Runtime output does not match the PyTorch model")

    metadata = {
        "format": "IntelliSplitNeural",
        "format_version": 1,
        "feature_version": FEATURE_VERSION,
        "feature_count": FEATURE_COUNT,
        "input_name": "features",
        "output_name": "logits",
        "label_order": ["RIGHT", "LEFT"],
        "confidence_threshold": args.confidence_threshold,
        "training_examples": int(len(training_indices)),
        "holdout_examples": int(len(validation_indices)),
        "metrics": metrics,
        "metrics_note": "Temporal hold-out; not representative of performance on unseen pianists.",
    }
    args.metadata.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(metadata, indent=2))


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path, help="Labeled feature CSV")
    parser.add_argument("--output", type=Path, default=Path("hand_classifier.onnx"))
    parser.add_argument("--metadata", type=Path, default=Path("hand_classifier.json"))
    parser.add_argument("--epochs", type=int, default=80)
    parser.add_argument("--batch-size", type=int, default=64)
    parser.add_argument("--learning-rate", type=float, default=0.001)
    parser.add_argument("--validation-fraction", type=float, default=0.2)
    parser.add_argument("--confidence-threshold", type=float, default=0.65)
    parser.add_argument("--seed", type=int, default=1234)
    args = parser.parse_args()
    if args.epochs < 1 or args.batch_size < 1:
        parser.error("epochs and batch-size must be positive")
    if not 0.0 < args.validation_fraction < 1.0:
        parser.error("validation-fraction must be between zero and one")
    if not 0.5 <= args.confidence_threshold <= 1.0:
        parser.error("confidence-threshold must be in [0.5, 1]")
    return args


if __name__ == "__main__":
    train(parse_args())
