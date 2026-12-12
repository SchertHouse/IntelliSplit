#include "MidiFeatureExtractor.h"

#include <algorithm>

namespace intellisplit
{
namespace
{
constexpr std::size_t kActiveNoteOffset = 0;
constexpr std::size_t kRecentOnsetOffset = kActiveNoteOffset + kMidiNoteCount;
constexpr std::size_t kHeldDurationOffset = kRecentOnsetOffset + kMidiNoteCount;
constexpr std::size_t kCurrentPitchIndex = kHeldDurationOffset + kMidiNoteCount;
constexpr std::size_t kVelocityIndex = kCurrentPitchIndex + 1;
constexpr std::size_t kSustainIndex = kVelocityIndex + 1;
constexpr std::size_t kInterOnsetIndex = kSustainIndex + 1;
std::uint64_t SamplesForMilliseconds(double sampleRate, std::uint64_t milliseconds) noexcept
{
  return static_cast<std::uint64_t>(sampleRate * static_cast<double>(milliseconds) / 1000.0);
}
}

MidiFeatureExtractor::MidiFeatureExtractor(double sampleRate) noexcept
{
  Reset(sampleRate);
}

void MidiFeatureExtractor::Reset(double sampleRate) noexcept
{
  mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
  for (auto& channel : mNotes)
    channel.fill(NoteState{});
  mSustain.fill(false);
  mRecentCounts.fill(0);
  mRecentOnsets.fill(RecentOnset{});
  mSequenceHistory.Reset();
  mRecentHead = 0;
  mRecentCount = 0;
  mLastEventSample = 0;
  mLastNoteOnSample = 0;
  mHasPreviousNoteOn = false;
}

bool MidiFeatureExtractor::Process(const MidiTrainingEvent& event, MidiFeatureVector& features) noexcept
{
  const std::uint64_t sampleTime = std::max(mLastEventSample, event.sampleTime);
  mLastEventSample = sampleTime;
  PruneRecentOnsets(sampleTime);

  if (event.channel >= mNotes.size() || event.data1 >= kMidiNoteCount)
    return false;

  NoteState& note = mNotes[event.channel][event.data1];
  if (event.type == MidiTrainingEventType::NoteOn)
  {
    const std::uint32_t totalBefore =
      static_cast<std::uint32_t>(note.keyDownCount) + note.sustainedCount;
    if (totalBefore == 0)
      note.startedAt = sampleTime;
    if (note.keyDownCount < 65535u)
      ++note.keyDownCount;

    AddRecentOnset(sampleTime, event.data1);
    FillFeatures(event, sampleTime, features);
    mSequenceHistory.Apply(features, sampleTime, event.data1, mSampleRate);
    mSequenceHistory.Push(sampleTime, event.data1);
    mLastNoteOnSample = sampleTime;
    mHasPreviousNoteOn = true;
    return true;
  }

  if (event.type == MidiTrainingEventType::NoteOff)
  {
    if (note.keyDownCount > 0)
    {
      --note.keyDownCount;
      if (mSustain[event.channel] && note.sustainedCount < 65535u)
        ++note.sustainedCount;
      if (note.keyDownCount == 0 && note.sustainedCount == 0)
        note.startedAt = 0;
    }
    return false;
  }

  if (event.type == MidiTrainingEventType::Sustain)
  {
    const bool sustainOn = event.data2 >= 64;
    if (mSustain[event.channel] && !sustainOn)
    {
      for (NoteState& channelNote : mNotes[event.channel])
      {
        channelNote.sustainedCount = 0;
        if (channelNote.keyDownCount == 0)
          channelNote.startedAt = 0;
      }
    }
    mSustain[event.channel] = sustainOn;
    return false;
  }

  return false;
}

void MidiSequenceHistory::Reset() noexcept
{
  mOnsets.fill(NoteOnset{});
  mNext = 0;
  mCount = 0;
}

void MidiSequenceHistory::Push(std::uint64_t sampleTime, std::uint8_t pitch) noexcept
{
  mOnsets[mNext] = {sampleTime, pitch};
  mNext = (mNext + 1) % mOnsets.size();
  mCount = std::min(mCount + 1, mOnsets.size());
}

void MidiSequenceHistory::Apply(
  MidiFeatureVector& features,
  std::uint64_t sampleTime,
  std::uint8_t pitch,
  double sampleRate) const noexcept
{
  const std::size_t padding = mOnsets.size() - mCount;
  for (std::size_t index = 0; index < mCount; ++index)
  {
    const std::size_t onsetIndex = (mNext + mOnsets.size() - mCount + index) % mOnsets.size();
    const NoteOnset& onset = mOnsets[onsetIndex];
    const float interval =
      static_cast<float>(static_cast<int>(onset.pitch) - static_cast<int>(pitch)) / 24.0f;
    const double gapSeconds = sampleRate > 0.0
      ? static_cast<double>(sampleTime - onset.sampleTime) / sampleRate
      : 0.0;
    const std::size_t featureIndex = padding + index;
    features[kMidiSequenceIntervalOffset + featureIndex] =
      std::clamp(interval, -1.0f, 1.0f);
    features[kMidiSequenceGapOffset + featureIndex] =
      static_cast<float>(std::min(gapSeconds, 1.0));
  }
}

void MidiFeatureExtractor::PruneRecentOnsets(std::uint64_t sampleTime) noexcept
{
  const std::uint64_t window = SamplesForMilliseconds(mSampleRate, kRecentOnsetWindowMs);
  while (mRecentCount > 0)
  {
    const RecentOnset& onset = mRecentOnsets[mRecentHead];
    if (sampleTime - onset.sampleTime <= window)
      break;

    if (mRecentCounts[onset.note] > 0)
      --mRecentCounts[onset.note];
    mRecentHead = (mRecentHead + 1) % kRecentOnsetCapacity;
    --mRecentCount;
  }
}

void MidiFeatureExtractor::AddRecentOnset(std::uint64_t sampleTime, std::uint8_t note) noexcept
{
  if (mRecentCount == kRecentOnsetCapacity)
  {
    const RecentOnset& oldest = mRecentOnsets[mRecentHead];
    if (mRecentCounts[oldest.note] > 0)
      --mRecentCounts[oldest.note];
    mRecentHead = (mRecentHead + 1) % kRecentOnsetCapacity;
    --mRecentCount;
  }

  const std::size_t tail = (mRecentHead + mRecentCount) % kRecentOnsetCapacity;
  mRecentOnsets[tail] = {sampleTime, note};
  ++mRecentCount;
  ++mRecentCounts[note];
}

void MidiFeatureExtractor::FillFeatures(
  const MidiTrainingEvent& event,
  std::uint64_t sampleTime,
  MidiFeatureVector& features) const noexcept
{
  features.fill(0.0f);
  bool anySustain = false;
  for (bool sustain : mSustain)
    anySustain = anySustain || sustain;

  for (std::size_t note = 0; note < kMidiNoteCount; ++note)
  {
    std::uint32_t activeCount = 0;
    std::uint64_t oldestStart = sampleTime;
    for (std::size_t channel = 0; channel < mNotes.size(); ++channel)
    {
      const NoteState& state = mNotes[channel][note];
      activeCount += static_cast<std::uint32_t>(state.keyDownCount) + state.sustainedCount;
      if (state.keyDownCount > 0 || state.sustainedCount > 0)
        oldestStart = std::min(oldestStart, state.startedAt);
    }

    features[kActiveNoteOffset + note] = static_cast<float>(std::min(activeCount, 4u)) / 4.0f;
    features[kRecentOnsetOffset + note] = static_cast<float>(std::min<std::uint16_t>(mRecentCounts[note], 4)) / 4.0f;
    const double heldSeconds = static_cast<double>(sampleTime - oldestStart) / mSampleRate;
    features[kHeldDurationOffset + note] = static_cast<float>(std::min(heldSeconds, 2.0) / 2.0);
  }

  features[kCurrentPitchIndex] = static_cast<float>(event.data1) / 127.0f;
  features[kVelocityIndex] = static_cast<float>(event.data2) / 127.0f;
  features[kSustainIndex] = anySustain ? 1.0f : 0.0f;
  if (mHasPreviousNoteOn)
  {
    const double intervalSeconds = static_cast<double>(sampleTime - mLastNoteOnSample) / mSampleRate;
    features[kInterOnsetIndex] = static_cast<float>(std::min(intervalSeconds, 1.0));
  }
}
}
