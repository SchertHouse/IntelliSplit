#!/usr/bin/env python3
"""Generate integration-only toy samples; these do not represent real pianists."""

import argparse
import csv
import random
from pathlib import Path

from ml.feature_contract import (
    FEATURE_COUNT,
    SEQUENCE_GAP_OFFSET,
    SEQUENCE_HISTORY_LENGTH,
    SEQUENCE_INTERVAL_OFFSET,
)


def generate(output: Path, sessions_per_hand: int, examples_per_session: int, seed: int):
    random.seed(seed)
    feature_names = [f"f{index}" for index in range(FEATURE_COUNT)]
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", newline="", encoding="utf-8") as csv_file:
        writer = csv.writer(csv_file)
        writer.writerow(["session_id", "sample_time", "label", *feature_names])
        for label, session_prefix in (("RIGHT", "synthetic-right"), ("LEFT", "synthetic-left")):
            for session_number in range(sessions_per_hand):
                session_id = f"{session_prefix}-{session_number:03d}"
                history = []
                for example in range(examples_per_session):
                    features = [0.0] * FEATURE_COUNT
                    if label == "RIGHT":
                        pitch = random.randint(58, 100)
                    else:
                        pitch = random.randint(24, 70)
                    features[pitch] = 0.25
                    for _ in range(random.randint(0, 3)):
                        context_pitch = random.randint(24, 100)
                        features[context_pitch] = min(features[context_pitch] + 0.25, 1.0)
                    features[128 + pitch] = 0.25
                    features[384] = pitch / 127.0
                    features[385] = random.randint(40, 120) / 127.0
                    features[387] = random.random()
                    padding = SEQUENCE_HISTORY_LENGTH - len(history)
                    for history_index, (previous_pitch, previous_time) in enumerate(history):
                        feature_index = padding + history_index
                        features[SEQUENCE_INTERVAL_OFFSET + feature_index] = max(
                            -1.0, min(1.0, (previous_pitch - pitch) / 24.0)
                        )
                        features[SEQUENCE_GAP_OFFSET + feature_index] = min(
                            (example * 24000 - previous_time) / 48000.0, 1.0
                        )
                    history.append((pitch, example * 24000))
                    if len(history) > SEQUENCE_HISTORY_LENGTH:
                        history.pop(0)
                    writer.writerow([session_id, example * 24000, label, *features])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--sessions-per-hand", type=int, default=5)
    parser.add_argument("--examples-per-session", type=int, default=100)
    parser.add_argument("--seed", type=int, default=4321)
    args = parser.parse_args()
    if args.sessions_per_hand < 1 or args.examples_per_session < 2:
        parser.error("need at least one session per hand and two examples per session")
    generate(args.output, args.sessions_per_hand, args.examples_per_session, args.seed)


if __name__ == "__main__":
    main()
