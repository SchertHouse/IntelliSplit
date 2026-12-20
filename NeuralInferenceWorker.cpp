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
constexpr std::size_t kGlobalSearchMaximumEdits = 2;
constexpr std::size_t kReliabilitySuspicionCount = 3;
constexpr double kReliabilityMargin = 0.05;
constexpr double kGlobalSearchMaximumCost = 0.75;
constexpr double kGlobalSearchMinimumMargin = 0.1;
constexpr double kGlobalSearchPositionPenaltyPerNote = 0.03;
constexpr double kGlobalSearchMaximumPositionPenalty = 0.3;
constexpr std::size_t kSoloDetectionWindowSize = 8;
constexpr std::size_t kSoloMinimumHandCursorAdvance = 8;
constexpr std::size_t kSoloMaximumFullCursorAdvance = 2;
constexpr std::size_t kSoloMaximumOtherHandCursorAdvance = 2;
constexpr double kSoloMaximumFullProgress = 0.01;
constexpr double kSoloMinimumHandProgress = 0.08;
constexpr double kSoloMaximumOtherHandProgress = 0.02;
constexpr std::size_t kSoloDetectionStopMinimumCursor = 32;
constexpr double kSoloDetectionStopProgress = 0.05;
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

NeuralSequenceMatcher::NeuralSequenceMatcher() = default;

NeuralSequenceMatcher::NeuralSequenceMatcher(bool enableSoloHandDetection)
  : mEnableSoloHandDetection(enableSoloHandDetection)
{
}

NeuralSequenceMatcher::~NeuralSequenceMatcher() = default;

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
  mLeftHandMatcher.reset();
  mRightHandMatcher.reset();
  Reset(mSampleRate);
  if (mEnableSoloHandDetection)
  {
    NeuralSequenceModel leftModel;
    NeuralSequenceModel rightModel;
    for (const NeuralSequenceNote& note : mModel.targetNotes)
    {
      if (note.hand == TrainingHand::Left)
        leftModel.targetNotes.push_back(note);
      else
        rightModel.targetNotes.push_back(note);
    }

    const auto makeHandMatcher = [this](NeuralSequenceModel handModel) {
      if (handModel.targetNotes.empty())
        return std::unique_ptr<NeuralSequenceMatcher>{};
      auto matcher = std::unique_ptr<NeuralSequenceMatcher>(
        new NeuralSequenceMatcher(false));
      matcher->mModel = std::move(handModel);
      matcher->SetResyncMilliseconds(mResyncMilliseconds);
      matcher->SetGlobalSearchEnabled(mGlobalSearchEnabled);
      matcher->Reset(mSampleRate);
      return matcher;
    };
    mLeftHandMatcher = makeHandMatcher(std::move(leftModel));
    mRightHandMatcher = makeHandMatcher(std::move(rightModel));
  }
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
  mSoloHandMode = SoloHandMode::Undetermined;
  mSoloEvidenceCount = 0;
  mSoloFullCursorStart = 0;
  mSoloLeftCursorStart = 0;
  mSoloRightCursorStart = 0;
  mSoloDetectionClosed = false;
  mHasTrackedTargetPosition = false;
  if (mLeftHandMatcher)
    mLeftHandMatcher->Clear();
  if (mRightHandMatcher)
    mRightHandMatcher->Clear();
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
  mSoloHandMode = SoloHandMode::Undetermined;
  mSoloEvidenceCount = 0;
  mSoloFullCursorStart = 0;
  mSoloLeftCursorStart = 0;
  mSoloRightCursorStart = 0;
  mSoloDetectionClosed = false;
  mHasTrackedTargetPosition = false;
  if (mLeftHandMatcher)
    mLeftHandMatcher->Reset(mSampleRate);
  if (mRightHandMatcher)
    mRightHandMatcher->Reset(mSampleRate);
}

void NeuralSequenceMatcher::SetResyncMilliseconds(double milliseconds) noexcept
{
  mResyncMilliseconds = milliseconds >= 0.0 ? milliseconds : 0.0;
  if (mLeftHandMatcher)
    mLeftHandMatcher->SetResyncMilliseconds(mResyncMilliseconds);
  if (mRightHandMatcher)
    mRightHandMatcher->SetResyncMilliseconds(mResyncMilliseconds);
}

void NeuralSequenceMatcher::SetGlobalSearchEnabled(bool enabled) noexcept
{
  mGlobalSearchEnabled = enabled;
  if (mLeftHandMatcher)
    mLeftHandMatcher->SetGlobalSearchEnabled(enabled);
  if (mRightHandMatcher)
    mRightHandMatcher->SetGlobalSearchEnabled(enabled);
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
    Reset(mSampleRate);
  }
  mLastEventSampleTime = event.sampleTime;
  mHasLastEventSampleTime = true;
  if (mLeftHandMatcher)
    mLeftHandMatcher->ObserveEvent(event);
  if (mRightHandMatcher)
    mRightHandMatcher->ObserveEvent(event);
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
  const std::size_t livePrefixSize = windowSize - 1;
  const std::size_t maximumTargetSpan =
    windowSize + kGlobalSearchMaximumEdits;
  const std::size_t targetCount = mModel.targetNotes.size();
  const double infinity = std::numeric_limits<double>::max();

  enum class Operation : std::uint8_t
  {
    None,
    Match,
    LiveInsertion,
    TargetDeletion
  };
  struct AlignmentCell
  {
    double cost = std::numeric_limits<double>::max();
    std::uint8_t previousLive = 0;
    std::uint8_t previousTarget = 0;
    std::uint8_t previousInsertions = 0;
    std::uint8_t previousDeletions = 0;
    Operation operation = Operation::None;
  };
  struct MatchedPair
  {
    std::size_t liveIndex = 0;
    std::size_t targetIndex = 0;
  };
  struct CandidateScore
  {
    std::size_t targetIndex;
    double score;
    double sequenceCost;
  };
  constexpr std::size_t kMaxPrefixTargets =
    kGlobalSearchWindowSize + kGlobalSearchMaximumEdits - 1;
  constexpr std::size_t kEditStates = kGlobalSearchMaximumEdits + 1;
  std::array<CandidateScore,
    kGlobalSearchWindowSize + kGlobalSearchMaximumEdits> candidates{};
  for (CandidateScore& candidate : candidates)
    candidate = {targetCount, infinity, infinity};
  double bestScore = infinity;
  double secondScore = infinity;
  double bestSequenceCost = infinity;
  std::size_t bestTargetIndex = targetCount;

  const auto noteCost = [](const LiveNote& live, const NeuralSequenceNote& target) {
    const int pitchDifference = std::abs(
      static_cast<int>(live.pitch) - static_cast<int>(target.pitch));
    if (pitchDifference > kMatcherMaximumPitchDifference)
      return std::numeric_limits<double>::max();
    return pitchDifference * kMatcherPitchCostPerSemitone +
      0.1 * static_cast<double>(std::abs(
        static_cast<int>(live.velocity) - static_cast<int>(target.velocity))) /
        127.0;
  };
  const auto updateCell = [](
      AlignmentCell& destination,
      double candidateCost,
      std::size_t previousLive,
      std::size_t previousTarget,
      std::size_t previousInsertions,
      std::size_t previousDeletions,
      Operation operation) {
    if (candidateCost >= destination.cost)
      return;
    destination.cost = candidateCost;
    destination.previousLive = static_cast<std::uint8_t>(previousLive);
    destination.previousTarget = static_cast<std::uint8_t>(previousTarget);
    destination.previousInsertions = static_cast<std::uint8_t>(previousInsertions);
    destination.previousDeletions = static_cast<std::uint8_t>(previousDeletions);
    destination.operation = operation;
  };

  for (std::size_t targetStart = 0;
       targetStart + windowSize - kGlobalSearchMaximumEdits <= targetCount;
       ++targetStart)
  {
    const std::size_t availableTargetCount = targetCount - targetStart;
    const std::size_t maxPrefixTargetCount = std::min(
      kMaxPrefixTargets, availableTargetCount - 1);
    AlignmentCell cells[kGlobalSearchWindowSize]
      [kMaxPrefixTargets + 1][kEditStates][kEditStates]{};
    cells[0][0][0][0].cost = 0.0;

    for (std::size_t live = 0; live <= livePrefixSize; ++live)
    {
      for (std::size_t target = 0;
           target <= maxPrefixTargetCount; ++target)
      {
        for (std::size_t insertions = 0;
             insertions < kEditStates; ++insertions)
        {
          for (std::size_t deletions = 0;
               deletions < kEditStates; ++deletions)
          {
            const AlignmentCell& current =
              cells[live][target][insertions][deletions];
            if (current.cost == infinity)
              continue;

            if (live < livePrefixSize &&
                insertions < kGlobalSearchMaximumEdits)
            {
              updateCell(
                cells[live + 1][target][insertions + 1][deletions],
                current.cost + kMatcherInsertionPenalty,
                live, target, insertions, deletions, Operation::LiveInsertion);
            }
            if (target < maxPrefixTargetCount &&
                deletions < kGlobalSearchMaximumEdits)
            {
              updateCell(
                cells[live][target + 1][insertions][deletions + 1],
                current.cost + kMatcherGapPenalty,
                live, target, insertions, deletions, Operation::TargetDeletion);
            }
            if (live < livePrefixSize && target < maxPrefixTargetCount)
            {
              const double matchCost = noteCost(
                notes[liveStart + live],
                mModel.targetNotes[targetStart + target]);
              if (matchCost < infinity)
              {
                updateCell(
                  cells[live + 1][target + 1][insertions][deletions],
                  current.cost + matchCost,
                  live, target, insertions, deletions, Operation::Match);
              }
            }
          }
        }
      }
    }

    const std::size_t minimumTargetSpan =
      windowSize - kGlobalSearchMaximumEdits;
    const std::size_t availableMaximumSpan =
      std::min(maximumTargetSpan, availableTargetCount);
    for (std::size_t targetSpan = minimumTargetSpan;
         targetSpan <= availableMaximumSpan; ++targetSpan)
    {
      const std::size_t finalTargetOffset = targetSpan - 1;
      const std::size_t candidateTargetIndex =
        targetStart + finalTargetOffset;
      const double finalNoteCost = noteCost(
        notes[liveStart + windowSize - 1],
        mModel.targetNotes[candidateTargetIndex]);
      if (finalNoteCost == infinity)
        continue;

      const std::size_t prefixTargetCount = finalTargetOffset;
      for (std::size_t insertions = 0;
           insertions < kEditStates; ++insertions)
      {
        for (std::size_t deletions = 0;
             deletions < kEditStates; ++deletions)
        {
          const AlignmentCell& prefix =
            cells[livePrefixSize][prefixTargetCount][insertions][deletions];
          if (prefix.cost == infinity ||
              targetSpan != windowSize - insertions + deletions)
            continue;

          std::array<MatchedPair, kGlobalSearchWindowSize> matchedPairs{};
          std::size_t matchedCount = 0;
          std::size_t live = livePrefixSize;
          std::size_t target = prefixTargetCount;
          std::size_t currentInsertions = insertions;
          std::size_t currentDeletions = deletions;
          while (live > 0 || target > 0)
          {
            const AlignmentCell& cell =
              cells[live][target][currentInsertions][currentDeletions];
            if (cell.operation == Operation::Match)
            {
              matchedPairs[matchedCount++] = {
                liveStart + live - 1, targetStart + target - 1};
            }
            else if (cell.operation == Operation::None)
            {
              matchedCount = 0;
              break;
            }
            live = cell.previousLive;
            target = cell.previousTarget;
            currentInsertions = cell.previousInsertions;
            currentDeletions = cell.previousDeletions;
          }
          if (matchedCount == 0)
            continue;

          for (std::size_t left = 0; left < matchedCount / 2; ++left)
            std::swap(matchedPairs[left], matchedPairs[matchedCount - left - 1]);
          matchedPairs[matchedCount++] = {
            liveStart + windowSize - 1, candidateTargetIndex};

          std::array<TimingObservation, kGlobalSearchWindowSize - 1>
            timingObservations{};
          std::size_t timingObservationCount = 0;
          for (std::size_t pair = 1; pair < matchedCount; ++pair)
          {
            const MatchedPair& previous = matchedPairs[pair - 1];
            const MatchedPair& current = matchedPairs[pair];
            AddTimingObservation(
              timingObservations,
              timingObservationCount,
              pair - 1,
              notes[current.liveIndex].sampleTime -
                notes[previous.liveIndex].sampleTime,
              mModel.targetNotes[current.targetIndex].sampleTime -
                mModel.targetNotes[previous.targetIndex].sampleTime);
          }

          const double sequenceCost =
            (prefix.cost + finalNoteCost +
              TempoAdaptiveTimingCost(
                timingObservations, timingObservationCount)) /
            static_cast<double>(matchedCount);
          double candidateScore = sequenceCost;
          if (mTargetCursor > 0)
          {
            const std::size_t expectedTargetIndex = mTargetCursor +
              (mUnreliableCount > 0 ? mUnreliableCount - 1 : 0);
            const std::size_t distance =
              candidateTargetIndex >= expectedTargetIndex
                ? candidateTargetIndex - expectedTargetIndex
                : expectedTargetIndex - candidateTargetIndex;
            candidateScore += std::min(
              static_cast<double>(distance) *
                kGlobalSearchPositionPenaltyPerNote,
              kGlobalSearchMaximumPositionPenalty);
          }

          CandidateScore& candidate =
            candidates[candidateTargetIndex % candidates.size()];
          if (candidate.targetIndex != candidateTargetIndex)
          {
            candidate = {candidateTargetIndex, infinity, infinity};
          }
          if (candidateScore < candidate.score)
          {
            candidate.score = candidateScore;
            candidate.sequenceCost = sequenceCost;
          }
        }
      }
    }

    const std::size_t finalizedTargetIndex =
      targetStart + minimumTargetSpan - 1;
    const CandidateScore& finalized =
      candidates[finalizedTargetIndex % candidates.size()];
    if (finalized.targetIndex == finalizedTargetIndex)
    {
      if (finalized.score < bestScore)
      {
        secondScore = bestScore;
        bestScore = finalized.score;
        bestSequenceCost = finalized.sequenceCost;
        bestTargetIndex = finalizedTargetIndex;
      }
      else if (finalized.score < secondScore)
      {
        secondScore = finalized.score;
      }
    }
  }

  if (bestTargetIndex == targetCount ||
      bestSequenceCost > kGlobalSearchMaximumCost ||
      secondScore - bestScore < kGlobalSearchMinimumMargin)
    return false;

  targetIndex = bestTargetIndex;
  cost = bestSequenceCost;
  return true;
}

bool NeuralSequenceMatcher::Match(
  const MidiTrainingEvent& event,
  TrainingHand& hand,
  float& trajectorySplitPoint,
  bool& hasTrajectory) noexcept
{
  const bool classified =
    MatchPrimary(event, hand, trajectorySplitPoint, hasTrajectory);
  if (mSoloHandMode != SoloHandMode::Undetermined)
  {
    hand = mSoloHandMode == SoloHandMode::Left
      ? TrainingHand::Left : TrainingHand::Right;
    return true;
  }
  if (!mLeftHandMatcher || !mRightHandMatcher || mSoloDetectionClosed ||
      event.type != MidiTrainingEventType::NoteOn)
    return classified;

  TrainingHand ignoredHand = TrainingHand::Right;
  float ignoredSplitPoint = 0.0f;
  bool ignoredTrajectory = false;
  const std::size_t leftCursorBefore = mLeftHandMatcher->mTargetCursor;
  const std::size_t rightCursorBefore = mRightHandMatcher->mTargetCursor;
  mLeftHandMatcher->MatchPrimary(
    event, ignoredHand, ignoredSplitPoint, ignoredTrajectory);
  mRightHandMatcher->MatchPrimary(
    event, ignoredHand, ignoredSplitPoint, ignoredTrajectory);
  const bool leftAdvanced = mLeftHandMatcher->mTargetCursor > leftCursorBefore;
  const bool rightAdvanced = mRightHandMatcher->mTargetCursor > rightCursorBefore;

  if (mSoloHandMode == SoloHandMode::Undetermined)
  {
    ++mSoloEvidenceCount;
    if (mSoloEvidenceCount >= kSoloDetectionWindowSize)
    {
      const std::size_t fullAdvance =
        mTargetCursor >= mSoloFullCursorStart
          ? mTargetCursor - mSoloFullCursorStart : 0;
      const std::size_t leftAdvance =
        mLeftHandMatcher->mTargetCursor >= mSoloLeftCursorStart
          ? mLeftHandMatcher->mTargetCursor - mSoloLeftCursorStart : 0;
      const std::size_t rightAdvance =
        mRightHandMatcher->mTargetCursor >= mSoloRightCursorStart
          ? mRightHandMatcher->mTargetCursor - mSoloRightCursorStart : 0;
      const double fullProgress =
        static_cast<double>(mTargetCursor) /
        static_cast<double>(mModel.targetNotes.size());
      const double leftProgress =
        static_cast<double>(mLeftHandMatcher->mTargetCursor) /
        static_cast<double>(mLeftHandMatcher->mModel.targetNotes.size());
      const double rightProgress =
        static_cast<double>(mRightHandMatcher->mTargetCursor) /
        static_cast<double>(mRightHandMatcher->mModel.targetNotes.size());

      if (fullAdvance <= kSoloMaximumFullCursorAdvance &&
          leftAdvance >= kSoloMinimumHandCursorAdvance &&
          rightAdvance <= kSoloMaximumOtherHandCursorAdvance &&
          fullProgress <= kSoloMaximumFullProgress &&
          leftProgress >= kSoloMinimumHandProgress &&
          rightProgress <= kSoloMaximumOtherHandProgress)
        mSoloHandMode = SoloHandMode::Left;
      else if (fullAdvance <= kSoloMaximumFullCursorAdvance &&
          rightAdvance >= kSoloMinimumHandCursorAdvance &&
          leftAdvance <= kSoloMaximumOtherHandCursorAdvance &&
          fullProgress <= kSoloMaximumFullProgress &&
          rightProgress >= kSoloMinimumHandProgress &&
          leftProgress <= kSoloMaximumOtherHandProgress)
        mSoloHandMode = SoloHandMode::Right;

      if (mSoloHandMode == SoloHandMode::Undetermined)
      {
        mSoloEvidenceCount = 0;
        mSoloFullCursorStart = mTargetCursor;
        mSoloLeftCursorStart = mLeftHandMatcher->mTargetCursor;
        mSoloRightCursorStart = mRightHandMatcher->mTargetCursor;
      }
    }
  }

  if (mSoloHandMode != SoloHandMode::Undetermined)
  {
    hand = mSoloHandMode == SoloHandMode::Left
      ? TrainingHand::Left : TrainingHand::Right;
    return true;
  }
  if (leftAdvanced != rightAdvanced)
  {
    hand = leftAdvanced ? TrainingHand::Left : TrainingHand::Right;
    return true;
  }
  const std::size_t soloDetectionLimit = std::max(
    kSoloDetectionStopMinimumCursor,
    static_cast<std::size_t>(
      std::ceil(mModel.targetNotes.size() * kSoloDetectionStopProgress)));
  if (mTargetCursor >= soloDetectionLimit)
    mSoloDetectionClosed = true;
  return classified;
}

bool NeuralSequenceMatcher::MatchPrimary(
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

NeuralInferenceWorker::NeuralInferenceWorker(bool startWorker)
{
  if (startWorker)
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
  if (!WorkerAvailable())
  {
    mModelError = "Neural inference is unavailable because this build cannot start background workers.";
    mModelStatus.store(NeuralModelStatus::Failed, std::memory_order_release);
    return false;
  }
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
  if (!WorkerAvailable())
  {
    mMatcher.Clear();
    mHasPendingModel = false;
    mPendingModelClear = false;
  }
  mModelStatus.store(NeuralModelStatus::Empty, std::memory_order_release);
}

bool NeuralInferenceWorker::SubmitEvent(const MidiTrainingEvent& event, std::uint32_t requestId) noexcept
{
  if (!WorkerAvailable())
    return false;

  WorkItem item;
  item.event = event;
  item.requestId = requestId;
  if (mWorkQueue.TryPush(item))
    return true;
  mDroppedEvents.fetch_add(1, std::memory_order_relaxed);
  return false;
}

bool NeuralInferenceWorker::WorkerAvailable() const noexcept
{
  return mThread.joinable();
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
