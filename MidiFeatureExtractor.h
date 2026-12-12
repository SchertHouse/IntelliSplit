#pragma once

#include "MidiTrainingCapture.h"
#include "SplitAlgorithm.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace intellisplit
{
constexpr std::size_t kMidiContextFeatureCount = 388;
constexpr std::size_t kMidiSequenceHistoryLength = 8;
constexpr std::size_t kMidiSequenceIntervalOffset = kMidiContextFeatureCount;
constexpr std::size_t kMidiSequenceGapOffset =
  kMidiSequenceIntervalOffset + kMidiSequenceHistoryLength;
constexpr std::size_t kMidiFeatureCount =
  kMidiSequenceGapOffset + kMidiSequenceHistoryLength;
using MidiFeatureVector = std::array<float, kMidiFeatureCount>;

class MidiSequenceHistory
{
public:
  void Reset() noexcept;
  void Push(std::uint64_t sampleTime, std::uint8_t pitch) noexcept;
  void Apply(
    MidiFeatureVector& features,
    std::uint64_t sampleTime,
    std::uint8_t pitch,
    double sampleRate) const noexcept;

private:
  struct NoteOnset
  {
    std::uint64_t sampleTime = 0;
    std::uint8_t pitch = 0;
  };

  std::array<NoteOnset, kMidiSequenceHistoryLength> mOnsets{};
  std::size_t mNext = 0;
  std::size_t mCount = 0;
};

class MidiFeatureExtractor
{
public:
  explicit MidiFeatureExtractor(double sampleRate = 48000.0) noexcept;

  void Reset(double sampleRate) noexcept;
  bool Process(const MidiTrainingEvent& event, MidiFeatureVector& features) noexcept;

private:
  struct NoteState
  {
    std::uint64_t startedAt = 0;
    std::uint16_t keyDownCount = 0;
    std::uint16_t sustainedCount = 0;
  };

  struct RecentOnset
  {
    std::uint64_t sampleTime = 0;
    std::uint8_t note = 0;
  };

  static constexpr std::size_t kRecentOnsetCapacity = 64;
  static constexpr std::uint64_t kRecentOnsetWindowMs = 500;

  void PruneRecentOnsets(std::uint64_t sampleTime) noexcept;
  void AddRecentOnset(std::uint64_t sampleTime, std::uint8_t note) noexcept;
  void FillFeatures(const MidiTrainingEvent& event, std::uint64_t sampleTime, MidiFeatureVector& features) const noexcept;

  double mSampleRate = 48000.0;
  std::array<std::array<NoteState, kMidiNoteCount>, 16> mNotes{};
  std::array<bool, 16> mSustain{};
  std::array<std::uint16_t, kMidiNoteCount> mRecentCounts{};
  std::array<RecentOnset, kRecentOnsetCapacity> mRecentOnsets{};
  MidiSequenceHistory mSequenceHistory;
  std::size_t mRecentHead = 0;
  std::size_t mRecentCount = 0;
  std::uint64_t mLastEventSample = 0;
  std::uint64_t mLastNoteOnSample = 0;
  bool mHasPreviousNoteOn = false;
};
}
