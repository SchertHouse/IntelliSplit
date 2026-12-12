#include "NeuralInferenceWorker.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <new>
#include <utility>

namespace intellisplit
{
namespace
{
constexpr std::size_t kMatcherWindowSize = 8;
constexpr std::size_t kMatcherSearchAhead = 24;
constexpr std::size_t kMatcherSearchBehind = 8;
constexpr std::size_t kMatcherBeamWidth = 64;
constexpr double kMatcherGapPenalty = 0.75;
constexpr std::size_t kGlobalSearchWindowSize = 8;
constexpr std::size_t kGlobalSearchMinimumNotes = 8;
constexpr std::size_t kReliabilitySuspicionCount = 3;
constexpr double kReliabilityMargin = 0.05;
constexpr double kGlobalSearchMaximumCost = 2.5;
constexpr double kGlobalSearchMinimumMargin = 0.1;

double IntervalCost(std::uint64_t left, std::uint64_t right, double sampleRate) noexcept
{
  const double leftSeconds = static_cast<double>(left) / sampleRate;
  const double rightSeconds = static_cast<double>(right) / sampleRate;
  const double scale = std::max({leftSeconds, rightSeconds, 1.0 / sampleRate});
  return std::abs(leftSeconds - rightSeconds) / scale;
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
  mLiveNotes.clear();
  mGlobalSearchNotes.clear();
  mAlignmentStates.clear();
  mLastEventSampleTime = 0;
  mHasLastEventSampleTime = false;
  mTargetCursor = 0;
}

void NeuralSequenceMatcher::Reset(double sampleRate) noexcept
{
  mSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
  mLiveNotes.clear();
  mGlobalSearchNotes.clear();
  mAlignmentStates = {AlignmentState{}};
  mLastEventSampleTime = 0;
  mHasLastEventSampleTime = false;
  mTargetCursor = 0;
  mUnreliableCount = 0;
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
    mLiveNotes.clear();
    mGlobalSearchNotes.clear();
    mAlignmentStates = {AlignmentState{}};
    mTargetCursor = 0;
    mUnreliableCount = 0;
  }
  mLastEventSampleTime = event.sampleTime;
  mHasLastEventSampleTime = true;
}

bool NeuralSequenceMatcher::IsReady() const noexcept
{
  return !mModel.targetNotes.empty();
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
  double bestCost = std::numeric_limits<double>::max();
  double secondCost = std::numeric_limits<double>::max();
  std::size_t bestTargetIndex = mModel.targetNotes.size();
  for (std::size_t targetIndexCandidate = 0;
       targetIndexCandidate + windowSize <= mModel.targetNotes.size();
       ++targetIndexCandidate)
  {
    double candidateCost = 0.0;
    bool valid = true;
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
        candidateCost += IntervalCost(
          live.sampleTime - previousLive.sampleTime,
          target.sampleTime - previousTarget.sampleTime,
          mSampleRate);
      }
    }
    if (!valid)
      continue;
    candidateCost /= static_cast<double>(windowSize);
    if (candidateCost < bestCost)
    {
      secondCost = bestCost;
      bestCost = candidateCost;
      bestTargetIndex = targetIndexCandidate;
    }
    else if (candidateCost < secondCost)
    {
      secondCost = candidateCost;
    }
  }

  if (bestTargetIndex == mModel.targetNotes.size() ||
      bestCost > kGlobalSearchMaximumCost ||
      secondCost - bestCost < kGlobalSearchMinimumMargin)
    return false;

  targetIndex = bestTargetIndex + windowSize - 1;
  cost = bestCost;
  return true;
}

bool NeuralSequenceMatcher::Match(
  const MidiTrainingEvent& event,
  TrainingHand& hand) noexcept
{
  if (event.type != MidiTrainingEventType::NoteOn ||
      event.data1 >= kMidiNoteCount || !IsReady())
    return false;

  mLiveNotes.push_back({event.sampleTime, event.data1, event.data2});
  mGlobalSearchNotes.push_back({event.sampleTime, event.data1, event.data2});
  std::stable_sort(mLiveNotes.begin(), mLiveNotes.end(),
    [](const LiveNote& left, const LiveNote& right) {
      if (left.sampleTime != right.sampleTime)
        return left.sampleTime < right.sampleTime;
      return left.pitch < right.pitch;
    });
  std::stable_sort(mGlobalSearchNotes.begin(), mGlobalSearchNotes.end(),
    [](const LiveNote& left, const LiveNote& right) {
      if (left.sampleTime != right.sampleTime)
        return left.sampleTime < right.sampleTime;
      return left.pitch < right.pitch;
    });
  if (mLiveNotes.size() > kMatcherWindowSize)
    mLiveNotes.erase(mLiveNotes.begin(), mLiveNotes.end() - kMatcherWindowSize);
  if (mGlobalSearchNotes.size() > kGlobalSearchWindowSize * 2)
    mGlobalSearchNotes.erase(
      mGlobalSearchNotes.begin(),
      mGlobalSearchNotes.end() - kGlobalSearchWindowSize * 2);
  const std::size_t windowSize = std::min(kMatcherWindowSize, mLiveNotes.size());
  std::vector<AlignmentState> nextStates;
  nextStates.reserve(mAlignmentStates.size() * kMatcherSearchAhead);
  for (const AlignmentState& state : mAlignmentStates)
  {
    const std::size_t searchStart = state.targetCursor > kMatcherSearchBehind
      ? state.targetCursor - kMatcherSearchBehind : 0;
    const std::size_t searchEnd = std::min(
      mModel.targetNotes.size(), state.targetCursor + kMatcherSearchAhead);
    for (std::size_t targetIndex = searchStart; targetIndex < searchEnd; ++targetIndex)
    {
      if (mModel.targetNotes[targetIndex].pitch != event.data1 ||
          targetIndex + 1 < windowSize)
        continue;

      const std::size_t targetStart = targetIndex + 1 - windowSize;
      const std::size_t liveStart = mLiveNotes.size() - windowSize;
      double cost = state.cost;
      for (std::size_t offset = 0; offset < windowSize; ++offset)
      {
        const LiveNote& live = mLiveNotes[liveStart + offset];
        const NeuralSequenceNote& target = mModel.targetNotes[targetStart + offset];
        cost += static_cast<double>(std::abs(
          static_cast<int>(live.pitch) - static_cast<int>(target.pitch)));
        cost += 0.1 * static_cast<double>(std::abs(
          static_cast<int>(live.velocity) - static_cast<int>(target.velocity))) / 127.0;
        if (offset > 0)
        {
          const LiveNote& previousLive = mLiveNotes[liveStart + offset - 1];
          const NeuralSequenceNote& previousTarget =
            mModel.targetNotes[targetStart + offset - 1];
          cost += IntervalCost(
            live.sampleTime - previousLive.sampleTime,
            target.sampleTime - previousTarget.sampleTime,
            mSampleRate);
        }
      }
      cost += static_cast<double>(targetIndex >= state.targetCursor
        ? targetIndex - state.targetCursor : state.targetCursor - targetIndex) * 0.001;
      AlignmentState next;
      next.targetCursor = targetIndex + 1;
      next.cost = cost;
      next.matchedLiveCount = mLiveNotes.size();
      nextStates.push_back(next);
    }
    AlignmentState skipped = state;
    skipped.cost += kMatcherGapPenalty;
    nextStates.push_back(skipped);
  }

  if (nextStates.empty())
    return false;
  std::stable_sort(nextStates.begin(), nextStates.end(),
    [](const AlignmentState& left, const AlignmentState& right) {
      return left.cost < right.cost;
    });
  std::vector<AlignmentState> pruned;
  pruned.reserve(kMatcherBeamWidth);
  for (AlignmentState& state : nextStates)
  {
    const auto duplicate = std::find_if(pruned.begin(), pruned.end(),
      [&state](const AlignmentState& candidate) {
        return candidate.targetCursor == state.targetCursor &&
          candidate.matchedLiveCount == state.matchedLiveCount;
      });
    if (duplicate == pruned.end())
      pruned.push_back(state);
    if (pruned.size() == kMatcherBeamWidth)
      break;
  }
  mAlignmentStates = std::move(pruned);

  const AlignmentState* bestMatched = nullptr;
  const AlignmentState* secondMatched = nullptr;
  for (const AlignmentState& state : mAlignmentStates)
  {
    if (state.matchedLiveCount != mLiveNotes.size())
      continue;
    if (!bestMatched)
      bestMatched = &state;
    else if (!secondMatched)
    {
      secondMatched = &state;
      break;
    }
  }

  if (!bestMatched)
    return false;

  bool reliable = bestMatched->targetCursor > mTargetCursor;
  if (secondMatched)
  {
    const double bestAverage = bestMatched->cost /
      static_cast<double>(bestMatched->matchedLiveCount);
    const double secondAverage = secondMatched->cost /
      static_cast<double>(secondMatched->matchedLiveCount);
    reliable = reliable && secondAverage - bestAverage >= kReliabilityMargin;
  }

  if (reliable)
  {
    mUnreliableCount = 0;
    mTargetCursor = bestMatched->targetCursor;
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
      mAlignmentStates = {
        AlignmentState{mTargetCursor, globalCost, mLiveNotes.size()}};
      mUnreliableCount = 0;
      hand = mModel.targetNotes[globalTargetIndex].hand;
      return true;
    }
    return false;
  }

  hand = mModel.targetNotes[bestMatched->targetCursor - 1].hand;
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
      const TrainingHand hand = assignments.back();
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
    publishResult();
    return;
  }

  TrainingHand hand = TrainingHand::Right;
  result.inferenceCompleted = mMatcher.Match(item.event, hand);
  result.classified = result.inferenceCompleted;
  result.hand = hand;
  const bool resultQueued = publishResult();
  auto& assignments = mAssignedHands[item.event.channel][item.event.data1];
  if (result.classified && resultQueued &&
      assignments.size() < kMaxTrackedAssignmentsPerNote)
  {
    assignments.push_back(result.hand);
  }
}

void NeuralInferenceWorker::SetModelError(const std::string& error)
{
  std::lock_guard<std::mutex> lock(mModelMutex);
  mModelError = error;
}
}
