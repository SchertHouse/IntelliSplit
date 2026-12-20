#pragma once

#include "NeuralSequenceModel.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace intellisplit
{
class NeuralSequenceMatcher
{
public:
  bool LoadModel(const std::uint8_t* bytes, std::size_t size, std::string& error);
  void Clear() noexcept;
  void Reset(double sampleRate) noexcept;
  void SetResyncMilliseconds(double milliseconds) noexcept;
  void SetGlobalSearchEnabled(bool enabled) noexcept;
  void ObserveEvent(const MidiTrainingEvent& event) noexcept;
  bool IsReady() const noexcept;
  std::size_t CandidateCursor() const noexcept { return mCandidateCursor; }
  std::size_t TargetCursor() const noexcept { return mTargetCursor; }
  std::size_t TargetNoteCount() const noexcept { return mModel.targetNotes.size(); }
  bool Match(
    const MidiTrainingEvent& event,
    TrainingHand& hand,
    float& trajectorySplitPoint,
    bool& hasTrajectory) noexcept;

private:
  struct LiveNote
  {
    std::uint64_t sampleTime = 0;
    std::uint8_t pitch = 0;
    std::uint8_t velocity = 0;
  };

  struct AlignmentState
  {
    std::size_t targetCursor = 0;
    double cost = 0.0;
    std::size_t matchedEventCount = 0;
    std::size_t lastTargetIndex = 0;
    std::size_t targetGroupStart = 0;
    std::size_t targetGroupEnd = 0;
    std::uint64_t lastLiveSampleTime = 0;
    std::uint64_t matchedTargetMask = 0;
    double logTempoRatio = 0.0;
    bool hasLastMatch = false;
    bool hasTempoRatio = false;
    bool hasOpenTargetGroup = false;
  };

  bool FindGlobalMatch(
    const std::vector<LiveNote>& notes,
    std::size_t& targetIndex,
    double& cost) const noexcept;
  bool EstimateTrajectorySplitPoint(
    std::size_t targetIndex,
    float& splitPoint) const noexcept;

  NeuralSequenceModel mModel;
  std::vector<LiveNote> mGlobalSearchNotes;
  std::vector<AlignmentState> mAlignmentStates;
  std::size_t mLiveEventCount = 0;
  std::uint64_t mLastEventSampleTime = 0;
  bool mHasLastEventSampleTime = false;
  double mResyncMilliseconds = 3000.0;
  bool mGlobalSearchEnabled = true;
  std::size_t mTargetCursor = 0;
  std::size_t mCandidateCursor = 0;
  std::size_t mUnreliableCount = 0;
  bool mHasTrackedTargetPosition = false;
  double mSampleRate = 48000.0;
};
}
