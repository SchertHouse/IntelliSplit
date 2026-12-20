#include "NeuralInferenceWorker.h"
#include "config.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <new>
#include <system_error>
#include <utility>

namespace intellisplit
{
namespace
{
constexpr std::size_t kMatcherBeamWidth = 64;
constexpr double kMatcherGapPenalty = 0.65;
constexpr double kMatcherInsertionPenalty = 0.65;
constexpr std::size_t kMatcherMaximumTargetSkip = 24;
constexpr int kMatcherMaximumPitchDifference = 3;
constexpr double kMatcherPitchCostPerSemitone = 0.12;
constexpr double kMatcherTimingCostScale = 0.02;
constexpr double kMatcherChordReorderPenalty = 0.15;
constexpr double kMatcherPositionPenaltyPerNote = 0.03;
constexpr std::size_t kGlobalSearchWindowSize = 8;
constexpr std::size_t kGlobalSearchMinimumNotes = 8;
constexpr std::size_t kReliabilitySuspicionCount = 3;
constexpr double kReliabilityMargin = 0.05;
constexpr double kGlobalSearchMaximumCost = 2.5;
constexpr double kGlobalSearchMinimumMargin = 0.1;
constexpr double kGlobalSearchPositionPenaltyPerNote = 0.03;
constexpr double kGlobalSearchMaximumPositionPenalty = 0.3;
constexpr std::size_t kTrajectoryLookAheadNotes = 16;
constexpr double kMatcherChordToleranceMilliseconds = 15.0;
std::atomic<std::uint32_t> gProgressLogInstance{0};

struct TimingObservation
{
  double position = 0.0;
  double logTempoRatio = 0.0;
};

double TempoAdaptiveTimingCost(
  const std::array<TimingObservation, kGlobalSearchWindowSize - 1>& observations,
  std::size_t count) noexcept
{
  if (count == 0)
    return 0.0;

  double meanPosition = 0.0;
  double meanLogTempoRatio = 0.0;
  for (std::size_t index = 0; index < count; ++index)
  {
    meanPosition += observations[index].position;
    meanLogTempoRatio += observations[index].logTempoRatio;
  }
  meanPosition /= static_cast<double>(count);
  meanLogTempoRatio /= static_cast<double>(count);

  double slope = 0.0;
  if (count >= 4)
  {
    double positionVariance = 0.0;
    double covariance = 0.0;
    for (std::size_t index = 0; index < count; ++index)
    {
      const double positionDelta = observations[index].position - meanPosition;
      positionVariance += positionDelta * positionDelta;
      covariance += positionDelta *
        (observations[index].logTempoRatio - meanLogTempoRatio);
    }
    if (positionVariance > 0.0)
      slope = covariance / positionVariance;
  }

  double cost = 0.0;
  for (std::size_t index = 0; index < count; ++index)
  {
    const double expectedLogTempoRatio = meanLogTempoRatio +
      slope * (observations[index].position - meanPosition);
    cost += std::abs(
      observations[index].logTempoRatio - expectedLogTempoRatio);
  }
  return cost;
}

void AddTimingObservation(
  std::array<TimingObservation, kGlobalSearchWindowSize - 1>& observations,
  std::size_t& count,
  std::size_t position,
  std::uint64_t liveInterval,
  std::uint64_t targetInterval) noexcept
{
  if (liveInterval == 0 || targetInterval == 0 ||
      count == observations.size())
    return;

  observations[count++] = {
    static_cast<double>(position),
    std::log(static_cast<double>(liveInterval)) -
      std::log(static_cast<double>(targetInterval))};
}
}

bool NeuralSequenceMatcher::LoadModel(
  const std::uint8_t* bytes,
  std::size_t size,
  std::string& error)
{
  NeuralSequenceModel model;
  if (!DeserializeNeuralSequenceModel(bytes, size, model, error))
    return false;
  if (model.targetNotes.empty())
  {
    error = "The sequence model does not contain a target piece.";
    return false;
  }
  mModel = std::move(model);
  Reset(mSampleRate);
  error.clear();
  return true;
}

void NeuralSequenceMatcher::Clear() noexcept
{
  mModel.targetNotes.clear();
  mGlobalSearchNotes.clear();
  mAlignmentStates.clear();
  mLiveEventCount = 0;
  mLastEventSampleTime = 0;
  mHasLastEventSampleTime = false;
  mTargetCursor = 0;
  mCandidateCursor = 0;
  mHasTrackedTargetPosition = false;
}

void NeuralSequenceMatcher::Reset(double sampleRate) noexcept
{
  mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
  mGlobalSearchNotes.clear();
  mAlignmentStates = {AlignmentState{}};
  mLiveEventCount = 0;
  mLastEventSampleTime = 0;
  mHasLastEventSampleTime = false;
  mTargetCursor = 0;
  mCandidateCursor = 0;
  mUnreliableCount = 0;
  mHasTrackedTargetPosition = false;
}

void NeuralSequenceMatcher::SetResyncMilliseconds(double milliseconds) noexcept
{
  mResyncMilliseconds = milliseconds >= 0.0 ? milliseconds : 0.0;
}

void NeuralSequenceMatcher::SetGlobalSearchEnabled(bool enabled) noexcept
{
  mGlobalSearchEnabled = enabled;
}

void NeuralSequenceMatcher::ObserveEvent(const MidiTrainingEvent& event) noexcept
{
  const std::uint64_t resyncSilenceSamples =
    mSampleRate > 0.0
      ? static_cast<std::uint64_t>(mResyncMilliseconds * mSampleRate / 1000.0)
      : 0;
  if (mHasLastEventSampleTime &&
      event.sampleTime >= mLastEventSampleTime &&
      event.sampleTime - mLastEventSampleTime >= resyncSilenceSamples)
  {
    mGlobalSearchNotes.clear();
    mAlignmentStates = {AlignmentState{}};
    mLiveEventCount = 0;
    mTargetCursor = 0;
    mCandidateCursor = 0;
    mUnreliableCount = 0;
    mHasTrackedTargetPosition = false;
  }
  mLastEventSampleTime = event.sampleTime;
  mHasLastEventSampleTime = true;
}

bool NeuralSequenceMatcher::IsReady() const noexcept
{
  return !mModel.targetNotes.empty();
}

bool NeuralSequenceMatcher::EstimateTrajectorySplitPoint(
  std::size_t targetIndex,
  float& splitPoint) const noexcept
{
  if (mModel.targetNotes.empty())
    return false;

  targetIndex = std::min(targetIndex, mModel.targetNotes.size() - 1);
  const std::size_t previousStart =
    targetIndex > kTrajectoryLookAheadNotes
      ? targetIndex - kTrajectoryLookAheadNotes : 0;
  int previousLeft = -1;
  int previousRight = -1;
  for (std::size_t index = targetIndex + 1; index > previousStart; --index)
  {
    const NeuralSequenceNote& note = mModel.targetNotes[index - 1];
    if (note.hand == TrainingHand::Left && previousLeft < 0)
      previousLeft = note.pitch;
    else if (note.hand == TrainingHand::Right && previousRight < 0)
      previousRight = note.pitch;
    if (previousLeft >= 0 && previousRight >= 0)
      break;
  }

  const std::size_t futureEnd = std::min(
    mModel.targetNotes.size(),
    targetIndex + 1 + kTrajectoryLookAheadNotes);
  int nextLeft = -1;
  int nextRight = -1;
  for (std::size_t index = targetIndex + 1; index < futureEnd; ++index)
  {
    const NeuralSequenceNote& note = mModel.targetNotes[index];
    if (note.hand == TrainingHand::Left && nextLeft < 0)
      nextLeft = note.pitch;
    else if (note.hand == TrainingHand::Right && nextRight < 0)
      nextRight = note.pitch;
    if (nextLeft >= 0 && nextRight >= 0)
      break;
  }

  const int leftPitch = nextLeft >= 0 ? nextLeft : previousLeft;
  const int rightPitch = nextRight >= 0 ? nextRight : previousRight;
  if (leftPitch < 0 || rightPitch < 0)
    return false;

  splitPoint = static_cast<float>(leftPitch + rightPitch) * 0.5f;
  return true;
}

bool NeuralSequenceMatcher::FindGlobalMatch(
  const std::vector<LiveNote>& notes,
  std::size_t& targetIndex,
  double& cost) const noexcept
{
  if (notes.size() < kGlobalSearchMinimumNotes ||
      mModel.targetNotes.size() < kGlobalSearchWindowSize)
    return false;

  const std::size_t windowSize = std::min(kGlobalSearchWindowSize, notes.size());
  const std::size_t liveStart = notes.size() - windowSize;
  double bestScore = std::numeric_limits<double>::max();
  double secondScore = std::numeric_limits<double>::max();
  double bestSequenceCost = std::numeric_limits<double>::max();
  std::size_t bestTargetIndex = mModel.targetNotes.size();
  for (std::size_t targetIndexCandidate = 0;
       targetIndexCandidate + windowSize <= mModel.targetNotes.size();
       ++targetIndexCandidate)
  {
    double candidateCost = 0.0;
    bool valid = true;
    std::array<TimingObservation, kGlobalSearchWindowSize - 1> timingObservations{};
    std::size_t timingObservationCount = 0;
    for (std::size_t offset = 0; offset < windowSize; ++offset)
    {
      const LiveNote& live = notes[liveStart + offset];
      const NeuralSequenceNote& target =
        mModel.targetNotes[targetIndexCandidate + offset];
      if (live.pitch != target.pitch)
      {
        valid = false;
        break;
      }
      candidateCost += 0.1 * static_cast<double>(std::abs(
        static_cast<int>(live.velocity) - static_cast<int>(target.velocity))) / 127.0;
      if (offset > 0)
      {
        const LiveNote& previousLive = notes[liveStart + offset - 1];
        const NeuralSequenceNote& previousTarget =
          mModel.targetNotes[targetIndexCandidate + offset - 1];
        AddTimingObservation(
          timingObservations,
          timingObservationCount,
          offset - 1,
          live.sampleTime - previousLive.sampleTime,
          target.sampleTime - previousTarget.sampleTime);
      }
    }
    if (!valid)
      continue;
    candidateCost += TempoAdaptiveTimingCost(
      timingObservations, timingObservationCount);
    const double sequenceCost = candidateCost / static_cast<double>(windowSize);
    double candidateScore = sequenceCost;
    if (mTargetCursor > 0)
    {
      const std::size_t expectedTargetIndex = mTargetCursor +
        (mUnreliableCount > 0 ? mUnreliableCount - 1 : 0);
      const std::size_t candidateTargetIndex =
        targetIndexCandidate + windowSize - 1;
      const std::size_t distance = candidateTargetIndex >= expectedTargetIndex
        ? candidateTargetIndex - expectedTargetIndex
        : expectedTargetIndex - candidateTargetIndex;
      const double positionPenalty = std::min(
        static_cast<double>(distance) * kGlobalSearchPositionPenaltyPerNote,
        kGlobalSearchMaximumPositionPenalty);
      candidateScore += positionPenalty;
    }

    if (candidateScore < bestScore)
    {
      secondScore = bestScore;
      bestScore = candidateScore;
      bestSequenceCost = sequenceCost;
      bestTargetIndex = targetIndexCandidate;
    }
    else if (candidateScore < secondScore)
    {
      secondScore = candidateScore;
    }
  }

  if (bestTargetIndex == mModel.targetNotes.size() ||
      bestSequenceCost > kGlobalSearchMaximumCost ||
      secondScore - bestScore < kGlobalSearchMinimumMargin)
    return false;

  targetIndex = bestTargetIndex + windowSize - 1;
  cost = bestSequenceCost;
  return true;
}

bool NeuralSequenceMatcher::Match(
  const MidiTrainingEvent& event,
  TrainingHand& hand,
  float& trajectorySplitPoint,
  bool& hasTrajectory) noexcept
{
  hasTrajectory = false;
  if (event.type != MidiTrainingEventType::NoteOn ||
      event.data1 >= kMidiNoteCount || !IsReady())
    return false;

  mCandidateCursor = mTargetCursor;
  ++mLiveEventCount;
  mGlobalSearchNotes.push_back({event.sampleTime, event.data1, event.data2});
  std::stable_sort(mGlobalSearchNotes.begin(), mGlobalSearchNotes.end(),
    [](const LiveNote& left, const LiveNote& right) {
      return left.sampleTime < right.sampleTime;
    });
  if (mGlobalSearchNotes.size() > kGlobalSearchWindowSize * 2)
    mGlobalSearchNotes.erase(
      mGlobalSearchNotes.begin(),
      mGlobalSearchNotes.end() - kGlobalSearchWindowSize * 2);

  const double sampleRate = event.sampleRate > 0.0 ? event.sampleRate : mSampleRate;
  const std::uint64_t chordTolerance = static_cast<std::uint64_t>(
    std::max(1.0, sampleRate * kMatcherChordToleranceMilliseconds / 1000.0));
  const auto findTargetGroup = [this, chordTolerance](
    std::size_t targetIndex,
    std::size_t& groupStart,
    std::size_t& groupEnd) {
    const std::uint64_t anchorTime = mModel.targetNotes[targetIndex].sampleTime;
    groupStart = targetIndex;
    const std::size_t earliestGroupStart =
      targetIndex >= 63 ? targetIndex - 63 : 0;
    while (groupStart > earliestGroupStart &&
        anchorTime - mModel.targetNotes[groupStart - 1].sampleTime <= chordTolerance)
      --groupStart;
    groupEnd = targetIndex + 1;
    const std::size_t latestGroupEnd =
      std::min(mModel.targetNotes.size(), groupStart + 64);
    while (groupEnd < latestGroupEnd &&
        mModel.targetNotes[groupEnd].sampleTime - anchorTime <= chordTolerance)
      ++groupEnd;
  };
  const auto countUnmatchedGroupNotes = [](const AlignmentState& state) {
    std::size_t unmatched = 0;
    for (std::size_t index = 0; index < state.targetGroupEnd - state.targetGroupStart; ++index)
    {
      if ((state.matchedTargetMask & (std::uint64_t{1} << index)) == 0)
        ++unmatched;
    }
    return unmatched;
  };

  std::vector<AlignmentState> nextStates;
  nextStates.reserve(mAlignmentStates.size() * (kMatcherMaximumTargetSkip + 2));
  for (const AlignmentState& state : mAlignmentStates)
  {
    AlignmentState base = state;
    const bool sameLiveOnset = state.hasLastMatch &&
      event.sampleTime >= state.lastLiveSampleTime &&
      event.sampleTime - state.lastLiveSampleTime <= chordTolerance;
    if (base.hasOpenTargetGroup && !sameLiveOnset)
    {
      base.cost += static_cast<double>(countUnmatchedGroupNotes(base)) *
        kMatcherGapPenalty;
      base.hasOpenTargetGroup = false;
      base.matchedTargetMask = 0;
      base.targetGroupStart = 0;
      base.targetGroupEnd = 0;
    }

    AlignmentState inserted = base;
    inserted.cost += kMatcherInsertionPenalty;
    nextStates.push_back(inserted);

    if (sameLiveOnset && base.hasOpenTargetGroup)
    {
      const std::size_t groupSize = base.targetGroupEnd - base.targetGroupStart;
      for (std::size_t index = 0; index < groupSize; ++index)
      {
        const std::uint64_t bit = std::uint64_t{1} << index;
        if ((base.matchedTargetMask & bit) != 0)
          continue;
        const std::size_t targetIndex = base.targetGroupStart + index;
        const int pitchDifference = std::abs(
          static_cast<int>(event.data1) -
          static_cast<int>(mModel.targetNotes[targetIndex].pitch));
        if (pitchDifference > kMatcherMaximumPitchDifference)
          continue;

        std::size_t unmatchedBefore = 0;
        for (std::size_t preceding = 0; preceding < index; ++preceding)
        {
          if ((base.matchedTargetMask & (std::uint64_t{1} << preceding)) == 0)
            ++unmatchedBefore;
        }
        AlignmentState matched = base;
        matched.cost += pitchDifference * kMatcherPitchCostPerSemitone +
          unmatchedBefore * kMatcherChordReorderPenalty;
        matched.matchedTargetMask |= bit;
        matched.matchedEventCount = mLiveEventCount;
        matched.lastTargetIndex = targetIndex;
        matched.lastLiveSampleTime = event.sampleTime;
        matched.hasLastMatch = true;
        nextStates.push_back(matched);
      }
    }
    else
    {
      const std::size_t targetEnd = std::min(
        mModel.targetNotes.size(),
        base.targetCursor + kMatcherMaximumTargetSkip + 1);
      for (std::size_t targetIndex = base.targetCursor;
           targetIndex < targetEnd; ++targetIndex)
      {
        const int pitchDifference = std::abs(
          static_cast<int>(event.data1) -
          static_cast<int>(mModel.targetNotes[targetIndex].pitch));
        if (pitchDifference > kMatcherMaximumPitchDifference)
          continue;

        std::size_t groupStart = 0;
        std::size_t groupEnd = 0;
        findTargetGroup(targetIndex, groupStart, groupEnd);
        groupStart = std::max(groupStart, base.targetCursor);
        const std::size_t groupOffset = targetIndex - groupStart;
        if (groupOffset >= 64)
          continue;

        double timingCost = 0.0;
        double logTempoRatio = base.logTempoRatio;
        bool hasTempoRatio = base.hasTempoRatio;
        if (base.hasLastMatch &&
            event.sampleTime > base.lastLiveSampleTime &&
            mModel.targetNotes[targetIndex].sampleTime >
              mModel.targetNotes[base.lastTargetIndex].sampleTime)
        {
          const double observedLogTempoRatio =
            std::log(static_cast<double>(
              event.sampleTime - base.lastLiveSampleTime)) -
            std::log(static_cast<double>(
              mModel.targetNotes[targetIndex].sampleTime -
              mModel.targetNotes[base.lastTargetIndex].sampleTime));
          if (hasTempoRatio)
          {
            timingCost = std::min(
              std::abs(observedLogTempoRatio - logTempoRatio), 4.0) *
              kMatcherTimingCostScale;
            logTempoRatio = 0.9 * logTempoRatio + 0.1 * observedLogTempoRatio;
          }
          else
          {
            logTempoRatio = observedLogTempoRatio;
            hasTempoRatio = true;
          }
        }

        AlignmentState matched = base;
        matched.cost +=
          static_cast<double>(groupStart - base.targetCursor) * kMatcherGapPenalty +
          pitchDifference * kMatcherPitchCostPerSemitone +
          groupOffset * kMatcherChordReorderPenalty +
          std::abs(static_cast<double>(targetIndex) -
            static_cast<double>(mTargetCursor)) * kMatcherPositionPenaltyPerNote +
          timingCost;
        matched.targetCursor = groupEnd;
        matched.targetGroupStart = groupStart;
        matched.targetGroupEnd = groupEnd;
        matched.matchedTargetMask = std::uint64_t{1} << groupOffset;
        matched.logTempoRatio = logTempoRatio;
        matched.hasTempoRatio = hasTempoRatio;
        matched.hasOpenTargetGroup = true;
        matched.matchedEventCount = mLiveEventCount;
        matched.lastTargetIndex = targetIndex;
        matched.lastLiveSampleTime = event.sampleTime;
        matched.hasLastMatch = true;
        nextStates.push_back(matched);
      }
    }
  }

  if (nextStates.empty())
    return false;
  std::stable_sort(nextStates.begin(), nextStates.end(),
    [](const AlignmentState& left, const AlignmentState& right) {
      return left.cost < right.cost;
    });
  const auto bestCurrentMatch = std::find_if(
    nextStates.begin(), nextStates.end(), [this](const AlignmentState& state) {
      return state.matchedEventCount == mLiveEventCount;
    });
  std::vector<AlignmentState> pruned;
  pruned.reserve(kMatcherBeamWidth);
  for (AlignmentState& state : nextStates)
  {
    const auto duplicate = std::find_if(pruned.begin(), pruned.end(),
      [&state](const AlignmentState& candidate) {
        return candidate.targetCursor == state.targetCursor &&
          candidate.matchedEventCount == state.matchedEventCount &&
          candidate.targetGroupStart == state.targetGroupStart &&
          candidate.targetGroupEnd == state.targetGroupEnd &&
          candidate.matchedTargetMask == state.matchedTargetMask &&
          candidate.lastTargetIndex == state.lastTargetIndex;
      });
    if (duplicate == pruned.end())
      pruned.push_back(state);
    if (pruned.size() == kMatcherBeamWidth)
      break;
  }
  if (bestCurrentMatch != nextStates.end() &&
      std::find_if(pruned.begin(), pruned.end(),
        [&bestCurrentMatch](const AlignmentState& state) {
          return state.targetCursor == bestCurrentMatch->targetCursor &&
            state.matchedEventCount == bestCurrentMatch->matchedEventCount &&
            state.targetGroupStart == bestCurrentMatch->targetGroupStart &&
            state.targetGroupEnd == bestCurrentMatch->targetGroupEnd &&
            state.matchedTargetMask == bestCurrentMatch->matchedTargetMask &&
            state.lastTargetIndex == bestCurrentMatch->lastTargetIndex;
        }) == pruned.end())
  {
    if (pruned.size() == kMatcherBeamWidth)
      pruned.pop_back();
    pruned.push_back(*bestCurrentMatch);
  }
  mAlignmentStates = std::move(pruned);

  const AlignmentState* bestMatched = nullptr;
  const double bestOverallCost = mAlignmentStates.empty()
    ? std::numeric_limits<double>::max() : mAlignmentStates.front().cost;
  for (const AlignmentState& state : mAlignmentStates)
  {
    if (state.matchedEventCount != mLiveEventCount)
      continue;
    if (!bestMatched || state.cost < bestMatched->cost)
      bestMatched = &state;
  }

  if (!bestMatched)
  {
    if (mHasTrackedTargetPosition)
      hasTrajectory = EstimateTrajectorySplitPoint(mTargetCursor, trajectorySplitPoint);

    ++mUnreliableCount;
    if (mUnreliableCount >= kReliabilitySuspicionCount)
    {
      if (!mGlobalSearchEnabled)
      {
        mUnreliableCount = 0;
        return false;
      }

      std::size_t globalTargetIndex = 0;
      double globalCost = 0.0;
      if (FindGlobalMatch(mGlobalSearchNotes, globalTargetIndex, globalCost))
      {
        mTargetCursor = globalTargetIndex + 1;
        mCandidateCursor = mTargetCursor;
        AlignmentState globalMatch;
        globalMatch.targetCursor = mTargetCursor;
        globalMatch.cost = globalCost;
        globalMatch.matchedEventCount = mLiveEventCount;
        globalMatch.lastTargetIndex = globalTargetIndex;
        globalMatch.lastLiveSampleTime = event.sampleTime;
        globalMatch.hasLastMatch = true;
        mAlignmentStates = {globalMatch};
        mUnreliableCount = 0;
        mHasTrackedTargetPosition = true;
        hand = mModel.targetNotes[globalTargetIndex].hand;
        hasTrajectory = EstimateTrajectorySplitPoint(
          globalTargetIndex, trajectorySplitPoint);
        return true;
      }
    }
    return false;
  }

  const std::size_t bestTargetIndex = bestMatched->lastTargetIndex;
  mCandidateCursor = bestMatched->targetCursor;
  const TrainingHand bestHand = mModel.targetNotes[bestTargetIndex].hand;
  hasTrajectory = EstimateTrajectorySplitPoint(bestTargetIndex, trajectorySplitPoint);
  mHasTrackedTargetPosition = true;
  bool alignmentReliable = bestMatched->cost <= bestOverallCost + kReliabilityMargin;
  bool handReliable = true;
  for (const AlignmentState& state : mAlignmentStates)
  {
    if (&state == bestMatched ||
        state.matchedEventCount != mLiveEventCount ||
        state.lastTargetIndex >= mModel.targetNotes.size() ||
        mModel.targetNotes[state.lastTargetIndex].hand == bestHand)
      continue;
    if (state.cost - bestMatched->cost < kReliabilityMargin)
    {
      handReliable = false;
      break;
    }
  }

  if (alignmentReliable)
  {
    mUnreliableCount = 0;
    mTargetCursor = std::max(mTargetCursor, bestMatched->targetCursor);
  }
  else
  {
    ++mUnreliableCount;
  }

  if (mUnreliableCount >= kReliabilitySuspicionCount)
  {
    if (!mGlobalSearchEnabled)
    {
      mUnreliableCount = 0;
      return false;
    }
    std::size_t globalTargetIndex = 0;
    double globalCost = 0.0;
    if (FindGlobalMatch(mGlobalSearchNotes, globalTargetIndex, globalCost))
    {
      mTargetCursor = globalTargetIndex + 1;
      mCandidateCursor = mTargetCursor;
      AlignmentState globalMatch;
      globalMatch.targetCursor = mTargetCursor;
      globalMatch.cost = globalCost;
      globalMatch.matchedEventCount = mLiveEventCount;
      globalMatch.lastTargetIndex = globalTargetIndex;
      globalMatch.lastLiveSampleTime = event.sampleTime;
      globalMatch.hasLastMatch = true;
      mAlignmentStates = {globalMatch};
      mUnreliableCount = 0;
      mHasTrackedTargetPosition = true;
      hand = mModel.targetNotes[globalTargetIndex].hand;
      hasTrajectory = EstimateTrajectorySplitPoint(
        globalTargetIndex, trajectorySplitPoint);
      return true;
    }
    return false;
  }

  if (!alignmentReliable || !handReliable)
    return false;

  hand = bestHand;
  return true;
}

NeuralInferenceWorker::NeuralInferenceWorker()
{
  mThread = std::thread(&NeuralInferenceWorker::Run, this);
}

NeuralInferenceWorker::~NeuralInferenceWorker()
{
  mStopRequested.store(true, std::memory_order_release);
  if (mThread.joinable())
    mThread.join();
  mProgressLogStopRequested.store(true, std::memory_order_release);
  if (mProgressLogThread.joinable())
    mProgressLogThread.join();
}

bool NeuralInferenceWorker::RequestModelLoad(std::vector<std::uint8_t> modelBytes)
{
  if (modelBytes.empty())
    return false;

  std::lock_guard<std::mutex> lock(mModelMutex);
  mPendingModelBytes = std::move(modelBytes);
  mHasPendingModel = true;
  mPendingModelClear = false;
  mModelStatus.store(NeuralModelStatus::Loading, std::memory_order_release);
  return true;
}

void NeuralInferenceWorker::RequestModelClear()
{
  std::lock_guard<std::mutex> lock(mModelMutex);
  mPendingModelBytes.clear();
  mHasPendingModel = true;
  mPendingModelClear = true;
  mModelError.clear();
  mModelStatus.store(NeuralModelStatus::Empty, std::memory_order_release);
}

bool NeuralInferenceWorker::SubmitEvent(const MidiTrainingEvent& event, std::uint32_t requestId) noexcept
{
  WorkItem item;
  item.event = event;
  item.requestId = requestId;
  if (mWorkQueue.TryPush(item))
    return true;
  mDroppedEvents.fetch_add(1, std::memory_order_relaxed);
  return false;
}

void NeuralInferenceWorker::SetResyncMilliseconds(double milliseconds) noexcept
{
  const double clamped = std::clamp(milliseconds, 0.0, 10000.0);
  mResyncMilliseconds.store(
    static_cast<std::uint32_t>(clamped), std::memory_order_relaxed);
}

void NeuralInferenceWorker::SetGlobalSearchEnabled(bool enabled) noexcept
{
  mGlobalSearchEnabled.store(enabled, std::memory_order_relaxed);
}

bool NeuralInferenceWorker::TryPopResult(NeuralInferenceResult& result) noexcept
{
  return mResultQueue.TryPop(result);
}

NeuralModelStatus NeuralInferenceWorker::ModelStatus() const noexcept
{
  return mModelStatus.load(std::memory_order_acquire);
}

std::string NeuralInferenceWorker::ModelError() const
{
  std::lock_guard<std::mutex> lock(mModelMutex);
  return mModelError;
}

std::string NeuralInferenceWorker::ProgressLogPath() const
{
  std::lock_guard<std::mutex> lock(mProgressLogMutex);
  return mProgressLogPath;
}

std::string NeuralInferenceWorker::ProgressLogError() const
{
  std::lock_guard<std::mutex> lock(mProgressLogMutex);
  return mProgressLogError;
}

bool NeuralInferenceWorker::ProgressLogReady() const noexcept
{
  return mProgressLogReady.load(std::memory_order_acquire);
}

bool NeuralInferenceWorker::ProgressLogFailed() const noexcept
{
  return mProgressLogFailed.load(std::memory_order_acquire);
}

std::uint32_t NeuralInferenceWorker::DroppedProgressLogRecords() const noexcept
{
  return mDroppedProgressLogRecords.load(std::memory_order_relaxed);
}

std::uint32_t NeuralInferenceWorker::DroppedEvents() const noexcept
{
  return mDroppedEvents.load(std::memory_order_relaxed);
}

std::uint32_t NeuralInferenceWorker::DroppedResults() const noexcept
{
  return mDroppedResults.load(std::memory_order_relaxed);
}

void NeuralInferenceWorker::Run() noexcept
{
#if INTELLISPLIT_NEURAL_PROGRESS_LOG_ENABLED
  try
  {
    mProgressLogThread = std::thread(
      &NeuralInferenceWorker::RunProgressLogger, this);
  }
  catch (const std::system_error&)
  {
    SetProgressLogError("Could not start the Neural progress log thread.");
  }
  catch (const std::bad_alloc&)
  {
    SetProgressLogError("Not enough memory to start the Neural progress log thread.");
  }
#endif

  WorkItem item;
  while (true)
  {
    bool processedWork = false;
    try
    {
      if (LoadPendingModel())
        processedWork = true;

      while (mWorkQueue.TryPop(item))
      {
        ProcessWorkItem(item);
        processedWork = true;
      }
    }
    catch (const std::bad_alloc&)
    {
      SetModelError("Not enough memory to run Neural inference.");
      mModelStatus.store(NeuralModelStatus::Failed, std::memory_order_release);
    }

    if (mStopRequested.load(std::memory_order_acquire))
      return;
    if (!processedWork)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

bool NeuralInferenceWorker::LoadPendingModel()
{
  std::vector<std::uint8_t> modelBytes;
  bool clearModel = false;
  {
    std::lock_guard<std::mutex> lock(mModelMutex);
    if (!mHasPendingModel)
      return false;
    modelBytes.swap(mPendingModelBytes);
    mHasPendingModel = false;
    clearModel = mPendingModelClear;
    mPendingModelClear = false;
    mModelError.clear();
  }

  if (clearModel)
  {
    mMatcher.Clear();
    mModelStatus.store(NeuralModelStatus::Empty, std::memory_order_release);
    return true;
  }

  std::string error;
  if (!mMatcher.LoadModel(modelBytes.data(), modelBytes.size(), error))
  {
    SetModelError(error);
    std::lock_guard<std::mutex> lock(mModelMutex);
    mModelStatus.store(mHasPendingModel ? NeuralModelStatus::Loading : NeuralModelStatus::Failed,
      std::memory_order_release);
    return true;
  }

  mMatcher.Reset(mSampleRate);
  for (auto& channel : mAssignedHands)
  {
    for (auto& note : channel)
      note.clear();
  }

  std::lock_guard<std::mutex> lock(mModelMutex);
  mModelStatus.store(mHasPendingModel ? NeuralModelStatus::Loading : NeuralModelStatus::Ready,
    std::memory_order_release);
  return true;
}

void NeuralInferenceWorker::ProcessWorkItem(const WorkItem& item)
{
  if (item.event.channel >= mAssignedHands.size() ||
      item.event.data1 >= kMidiNoteCount)
    return;

  mSampleRate = item.event.sampleRate > 0.0 ? item.event.sampleRate : 48000.0;
  mMatcher.SetResyncMilliseconds(
    static_cast<double>(mResyncMilliseconds.load(std::memory_order_relaxed)));
  mMatcher.SetGlobalSearchEnabled(
    mGlobalSearchEnabled.load(std::memory_order_relaxed));
  mMatcher.ObserveEvent(item.event);
  if (!mHasSession || item.event.sessionId != mLastSessionId)
  {
    mMatcher.Reset(mSampleRate);
    for (auto& channel : mAssignedHands)
    {
      for (auto& note : channel)
        note.clear();
    }
    mLastSessionId = item.event.sessionId;
    mHasSession = true;
  }

  if (item.event.type == MidiTrainingEventType::NoteOff)
  {
    auto& assignments = mAssignedHands[item.event.channel][item.event.data1];
    if (!assignments.empty())
    {
      assignments.pop_back();
    }
    return;
  }

  if (item.event.type == MidiTrainingEventType::Sustain)
    return;

  if (item.event.type != MidiTrainingEventType::NoteOn)
    return;

  NeuralInferenceResult result;
  result.requestId = item.requestId;
  const auto publishResult = [this, &result]() {
    if (!mResultQueue.TryPush(result))
    {
      mDroppedResults.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    return true;
  };
  if (mModelStatus.load(std::memory_order_acquire) != NeuralModelStatus::Ready ||
      !mMatcher.IsReady())
  {
    QueueProgressLogRecord(item, false, TrainingHand::Right);
    publishResult();
    return;
  }

  TrainingHand hand = TrainingHand::Right;
  result.inferenceCompleted = mMatcher.Match(
    item.event, hand, result.trajectorySplitPoint, result.hasTrajectory);
  result.classified = result.inferenceCompleted;
  result.hand = hand;
  QueueProgressLogRecord(item, result.classified, result.hand);
  const bool resultQueued = publishResult();
  auto& assignments = mAssignedHands[item.event.channel][item.event.data1];
  if (result.classified && resultQueued &&
      assignments.size() < kMaxTrackedAssignmentsPerNote)
  {
    assignments.push_back(result.hand);
  }
}

void NeuralInferenceWorker::QueueProgressLogRecord(
  const WorkItem& item,
  bool classified,
  TrainingHand hand) noexcept
{
#if INTELLISPLIT_NEURAL_PROGRESS_LOG_ENABLED
  if (mProgressLogFailed.load(std::memory_order_acquire))
    return;

  ProgressLogRecord record;
  record.requestId = item.requestId;
  record.sessionId = item.event.sessionId;
  record.sampleTime = item.event.sampleTime;
  record.sampleRate = item.event.sampleRate > 0.0
    ? item.event.sampleRate : mSampleRate;
  record.channel = item.event.channel;
  record.pitch = item.event.data1;
  record.hand = hand;
  record.candidateCursor = mMatcher.CandidateCursor();
  record.trackedCursor = mMatcher.TargetCursor();
  record.targetNoteCount = mMatcher.TargetNoteCount();
  record.classified = classified;
  if (!mProgressLogQueue.TryPush(record))
    mDroppedProgressLogRecords.fetch_add(1, std::memory_order_relaxed);
#else
  static_cast<void>(item);
  static_cast<void>(classified);
  static_cast<void>(hand);
#endif
}

void NeuralInferenceWorker::RunProgressLogger() noexcept
{
#if INTELLISPLIT_NEURAL_PROGRESS_LOG_ENABLED
  std::filesystem::path logPath;
  try
  {
    const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
    const std::uint32_t instance =
      gProgressLogInstance.fetch_add(1, std::memory_order_relaxed);
    const std::string fileName = "IntelliSplit_NeuralProgress_" +
      std::to_string(timestamp) + "_" + std::to_string(instance) + ".csv";
    logPath = std::filesystem::temp_directory_path() / fileName;
  }
  catch (const std::filesystem::filesystem_error&)
  {
    SetProgressLogError("Could not resolve the system temporary directory.");
    return;
  }
  catch (const std::bad_alloc&)
  {
    SetProgressLogError("Not enough memory to initialize the Neural progress log.");
    return;
  }

  try
  {
    std::lock_guard<std::mutex> lock(mProgressLogMutex);
    mProgressLogPath = logPath.u8string();
  }
  catch (const std::bad_alloc&)
  {
    SetProgressLogError("Not enough memory to store the Neural progress log path.");
    return;
  }

  std::ofstream output(logPath, std::ios::out | std::ios::trunc);
  if (!output)
  {
    SetProgressLogError("Could not create the Neural progress CSV.");
    return;
  }
  output.imbue(std::locale::classic());
  output << "request_id,session_id,sample_time,sample_time_ms,channel,pitch,"
    "classified,hand,candidate_cursor,candidate_percent,tracked_cursor,"
    "tracked_percent,cursor_delta,progress_delta_percent,anomalous_jump,total_notes\n";
  output.flush();
  if (!output)
  {
    SetProgressLogError("Could not write the Neural progress CSV header.");
    return;
  }
  mProgressLogReady.store(true, std::memory_order_release);

  std::uint32_t previousSessionId = 0;
  std::size_t previousCursor = 0;
  double previousPercent = 0.0;
  bool hasPreviousRecord = false;
  const auto progressPercent = [](std::size_t cursor, std::size_t total) {
    if (total == 0)
      return 0.0;
    return static_cast<double>(std::min(cursor, total)) * 100.0 /
      static_cast<double>(total);
  };

  while (true)
  {
    ProgressLogRecord record;
    bool processedRecord = false;
    while (mProgressLogQueue.TryPop(record))
    {
      if (!hasPreviousRecord || record.sessionId != previousSessionId)
      {
        previousSessionId = record.sessionId;
        previousCursor = 0;
        previousPercent = 0.0;
        hasPreviousRecord = true;
      }

      const std::int64_t cursorDelta =
        static_cast<std::int64_t>(record.candidateCursor) -
        static_cast<std::int64_t>(previousCursor);
      const double candidatePercent =
        progressPercent(record.candidateCursor, record.targetNoteCount);
      const double trackedPercent =
        progressPercent(record.trackedCursor, record.targetNoteCount);
      const double progressDelta = candidatePercent - previousPercent;
      const double eventTimeMilliseconds = record.sampleRate > 0.0
        ? static_cast<double>(record.sampleTime) * 1000.0 / record.sampleRate
        : 0.0;
      const char* hand = !record.classified
        ? "-" : record.hand == TrainingHand::Left ? "LEFT" : "RIGHT";

      output << record.requestId << ',' << record.sessionId << ','
        << record.sampleTime << ',' << std::fixed << std::setprecision(3)
        << eventTimeMilliseconds << ',' << static_cast<unsigned>(record.channel)
        << ',' << static_cast<unsigned>(record.pitch) << ','
        << (record.classified ? 1 : 0) << ',' << hand << ','
        << record.candidateCursor << ',' << candidatePercent << ','
        << record.trackedCursor << ',' << trackedPercent << ','
        << cursorDelta << ',' << progressDelta << ','
        << ((cursorDelta > 1 || cursorDelta < 0) ? 1 : 0) << ','
        << record.targetNoteCount << '\n';
      output.flush();
      if (!output)
      {
        SetProgressLogError("Writing the Neural progress CSV failed.");
        mProgressLogReady.store(false, std::memory_order_release);
        return;
      }

      previousCursor = record.candidateCursor;
      previousPercent = candidatePercent;
      processedRecord = true;
    }

    if (mProgressLogStopRequested.load(std::memory_order_acquire))
      return;
    if (!processedRecord)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
#endif
}

void NeuralInferenceWorker::SetProgressLogError(const std::string& error)
{
  std::lock_guard<std::mutex> lock(mProgressLogMutex);
  mProgressLogError = error;
  mProgressLogFailed.store(true, std::memory_order_release);
}

void NeuralInferenceWorker::SetModelError(const std::string& error)
{
  std::lock_guard<std::mutex> lock(mModelMutex);
  mModelError = error;
}
}
