#include "MidiTrainingDatasetWorker.h"

#include "NativeHandModel.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <new>
#include <random>
#include <sstream>
#include <utility>

namespace intellisplit
{
namespace
{
constexpr std::size_t kNativeParameterCount =
  kNativeHandHiddenUnits * kMidiFeatureCount +
  kNativeHandHiddenUnits +
  2 * kNativeHandHiddenUnits +
  2;
constexpr std::size_t kNativeInputWeightCount = kNativeHandHiddenUnits * kMidiFeatureCount;
constexpr std::size_t kNativeHiddenBiasOffset = kNativeInputWeightCount;
constexpr std::size_t kNativeOutputWeightOffset = kNativeHiddenBiasOffset + kNativeHandHiddenUnits;
constexpr std::size_t kNativeOutputBiasOffset = kNativeOutputWeightOffset + 2 * kNativeHandHiddenUnits;
constexpr std::size_t kTrainingEpochCount = 40;
constexpr std::size_t kTrainingBatchSize = 64;
constexpr float kMinimumCoveredValidationAccuracy = 0.9f;

struct OrderedExample
{
  std::uint32_t sessionId;
  std::uint64_t sampleTime;
  std::size_t exampleIndex;
};

void ComputeProbabilities(
  const NativeHandModel& model,
  const MidiFeatureVector& features,
  std::array<float, 2>& probabilities)
{
  std::array<float, kNativeHandHiddenUnits> hidden{};
  for (std::size_t unit = 0; unit < kNativeHandHiddenUnits; ++unit)
  {
    float activation = model.hiddenBiases[unit];
    const std::size_t weightOffset = unit * kMidiFeatureCount;
    for (std::size_t feature = 0; feature < kMidiFeatureCount; ++feature)
      activation += model.inputWeights[weightOffset + feature] * features[feature];
    hidden[unit] = std::max(0.0f, activation);
  }

  std::array<float, 2> logits = model.outputBiases;
  for (std::size_t label = 0; label < logits.size(); ++label)
  {
    const std::size_t weightOffset = label * kNativeHandHiddenUnits;
    for (std::size_t unit = 0; unit < hidden.size(); ++unit)
      logits[label] += model.outputWeights[weightOffset + unit] * hidden[unit];
  }

  const float maxLogit = std::max(logits[0], logits[1]);
  const float right = std::exp(logits[0] - maxLogit);
  const float left = std::exp(logits[1] - maxLogit);
  const float total = right + left;
  probabilities = {right / total, left / total};
}

void ApplyRandomTransposition(MidiFeatureVector& features, std::mt19937& random)
{
  int minimumPitch = static_cast<int>(std::lround(features[384] * 127.0f));
  int maximumPitch = minimumPitch;
  for (std::size_t index = 0; index < kMidiContextFeatureCount - 4; ++index)
  {
    if (features[index] <= 0.0f)
      continue;
    const int pitch = static_cast<int>(index % kMidiNoteCount);
    minimumPitch = std::min(minimumPitch, pitch);
    maximumPitch = std::max(maximumPitch, pitch);
  }

  const int minimumShift = std::max(-12, -minimumPitch);
  const int maximumShift = std::min(12, 127 - maximumPitch);
  if (minimumShift > maximumShift)
    return;

  std::uniform_int_distribution<int> shiftDistribution(minimumShift, maximumShift);
  const int shift = shiftDistribution(random);
  if (shift == 0)
    return;

  std::array<float, kMidiContextFeatureCount - 4> shiftedProfiles{};
  for (std::size_t group = 0; group < 3; ++group)
  {
    for (std::size_t pitch = 0; pitch < kMidiNoteCount; ++pitch)
    {
      const int shiftedPitch = static_cast<int>(pitch) + shift;
      if (shiftedPitch >= 0 && shiftedPitch < static_cast<int>(kMidiNoteCount))
      {
        shiftedProfiles[group * kMidiNoteCount + static_cast<std::size_t>(shiftedPitch)] =
          features[group * kMidiNoteCount + pitch];
      }

  std::copy(shiftedProfiles.begin(), shiftedProfiles.end(), features.begin());
  features[384] = static_cast<float>(static_cast<int>(std::lround(features[384] * 127.0f)) + shift) / 127.0f;
}
}
}
}
}

intellisplit::MidiTrainingDatasetWorker::MidiTrainingDatasetWorker(
  MidiTrainingCapture& capture, bool startWorker)
  : mCapture(capture)
{
  mExamples.reserve(256);
  if (startWorker)
    mThread = std::thread(&MidiTrainingDatasetWorker::Run, this);
}

intellisplit::MidiTrainingDatasetWorker::~MidiTrainingDatasetWorker()
{
  mCapture.Stop();
  mStopRequested.store(true, std::memory_order_release);
  mClearCondition.notify_all();
  if (mThread.joinable())
    mThread.join();
}

bool intellisplit::MidiTrainingDatasetWorker::ClearExamples()
{
  const DatasetTrainingState trainingState = mTrainingState.load(std::memory_order_acquire);
  if (trainingState == DatasetTrainingState::Queued || trainingState == DatasetTrainingState::Training)
    return false;

  mCapture.Stop();
  mClearSessionId.store(mCapture.CurrentSessionId(), std::memory_order_release);
  const std::uint64_t request = mClearRequested.fetch_add(1, std::memory_order_acq_rel) + 1;
  if (WorkerAvailable())
  {
    std::unique_lock<std::mutex> lock(mClearMutex);
    mClearCondition.wait(lock, [this, request] {
      return mClearCompleted >= request ||
        mWorkerFailed.load(std::memory_order_acquire) ||
        mStopRequested.load(std::memory_order_acquire);
    });
    if (mClearCompleted < request)
      return false;
  }
  else if (!HandleClearRequest())
  {
    return false;
  }

  {
    std::lock_guard<std::mutex> resultLock(mTrainingResultMutex);
    mTrainingResultReady = false;
    mTrainingResultSucceeded = false;
    mTrainedModelBytes.clear();
    mTrainingMetrics = DatasetTrainingMetrics{};
    mTrainingError.clear();
  }
  mTrainingProgress.store(0, std::memory_order_relaxed);
  mTrainingState.store(DatasetTrainingState::Idle, std::memory_order_release);
  return true;
}

bool intellisplit::MidiTrainingDatasetWorker::RequestTraining(std::string& error)
{
  if (!WorkerAvailable())
  {
    error = "Neural training is unavailable because this build cannot start background workers.";
    return false;
  }

  if (mWorkerFailed.load(std::memory_order_acquire) ||
      mStopRequested.load(std::memory_order_acquire))
  {
    error = "The training worker is unavailable.";
    return false;
  }

  const DatasetTrainingState state = mTrainingState.load(std::memory_order_acquire);
  if (state == DatasetTrainingState::Queued || state == DatasetTrainingState::Training)
  {
    error = "Training is already in progress.";
    return false;
  }

  mCapture.Stop();
  {
    std::lock_guard<std::mutex> lock(mTrainingResultMutex);
    mTrainingResultReady = false;
    mTrainingResultSucceeded = false;
    mTrainedModelBytes.clear();
    mTrainingError.clear();
    mTrainingMetrics = DatasetTrainingMetrics{};
  }
  mTrainingProgress.store(0, std::memory_order_relaxed);
  mTrainingState.store(DatasetTrainingState::Queued, std::memory_order_release);
  mTrainingRequested.store(true, std::memory_order_release);
  error.clear();
  return true;
}

bool intellisplit::MidiTrainingDatasetWorker::TakeTrainingResult(
  std::vector<std::uint8_t>& modelBytes,
  DatasetTrainingMetrics& metrics,
  bool& succeeded,
  std::string& error)
{
  std::lock_guard<std::mutex> lock(mTrainingResultMutex);
  if (!mTrainingResultReady)
    return false;

  modelBytes.swap(mTrainedModelBytes);
  metrics = mTrainingMetrics;
  succeeded = mTrainingResultSucceeded;
  error = std::move(mTrainingError);
  mTrainingResultReady = false;
  return true;
}

intellisplit::DatasetTrainingState intellisplit::MidiTrainingDatasetWorker::TrainingState() const noexcept
{
  return mTrainingState.load(std::memory_order_relaxed);
}

bool intellisplit::MidiTrainingDatasetWorker::WorkerAvailable() const noexcept
{
  return mThread.joinable();
}

std::uint32_t intellisplit::MidiTrainingDatasetWorker::TrainingProgress() const noexcept
{
  return mTrainingProgress.load(std::memory_order_relaxed);
}

bool intellisplit::MidiTrainingDatasetWorker::ExportCsv(const char* path, std::string& error) const
{
  if (!path || !path[0])
  {
    error = "No output path was selected.";
    return false;
  }

  try
  {
    std::lock_guard<std::mutex> lock(mExamplesMutex);
    if (mRightTemplate.empty() || mLeftTemplate.empty() || mFullTarget.empty())
    {
      error = "Capture RIGHT, LEFT and FULL before exporting the sequence CSV.";
      return false;
    }

    std::ofstream output(std::filesystem::u8path(path), std::ios::out | std::ios::trunc);
    if (!output)
    {
      error = "Could not create the training CSV file.";
      return false;
    }

    output << "sequence,sample_time,channel,note,velocity,duration\n";
    const auto writeSequence = [&output](const char* sequence,
      const std::vector<NeuralSequenceNote>& notes)
    {
      for (const NeuralSequenceNote& note : notes)
        output << sequence << ',' << note.sampleTime << ',' << static_cast<unsigned>(note.channel)
          << ',' << static_cast<unsigned>(note.pitch) << ','
          << static_cast<unsigned>(note.velocity) << ',' << note.duration << '\n';
    };
    writeSequence("RIGHT", mRightTemplate);
    writeSequence("LEFT", mLeftTemplate);
    writeSequence("FULL", mFullTarget);

    output.flush();
    if (!output.good())
    {
      error = "Writing the training CSV failed.";
      return false;
    }

    error.clear();
    return true;
  }
  catch (const std::filesystem::filesystem_error&)
  {
    error = "The training CSV path is invalid or inaccessible.";
    return false;
  }
  catch (const std::bad_alloc&)
  {
    error = "Not enough memory to export the training CSV.";
    return false;
  }
}

bool intellisplit::MidiTrainingDatasetWorker::ImportCsv(const char* path, std::string& error)
{
  try
  {
      if (!path || !path[0])
      {
        error = "No sequence CSV path was selected.";
        return false;
      }

      const DatasetTrainingState trainingState =
        mTrainingState.load(std::memory_order_acquire);
      if (trainingState == DatasetTrainingState::Queued ||
          trainingState == DatasetTrainingState::Training)
      {
        error = "Wait for training to finish before loading a sequence CSV.";
        return false;
      }

      std::ifstream input(std::filesystem::u8path(path));
      if (!input)
      {
        error = "Could not open the sequence CSV file.";
        return false;
      }

      std::string header;
      if (!std::getline(input, header) ||
          header != "sequence,sample_time,channel,note,velocity,duration")
      {
        error = "The sequence CSV header is invalid.";
        return false;
      }

      std::vector<NeuralSequenceNote> rightTemplate;
      std::vector<NeuralSequenceNote> leftTemplate;
      std::vector<NeuralSequenceNote> fullTarget;
      const auto parseUnsigned = [](const std::string& text, std::uint64_t& value) {
        const char* begin = text.data();
        const char* end = begin + text.size();
        const auto result = std::from_chars(begin, end, value);
        return result.ec == std::errc{} && result.ptr == end;
      };

      std::string line;
      while (std::getline(input, line))
      {
        if (!line.empty() && line.back() == '\r')
          line.pop_back();
        std::stringstream row(line);
        std::string sequence;
        std::string sampleTimeText;
        std::string channelText;
        std::string pitchText;
        std::string velocityText;
        std::string durationText;
        if (!std::getline(row, sequence, ',') ||
            !std::getline(row, sampleTimeText, ',') ||
            !std::getline(row, channelText, ',') ||
            !std::getline(row, pitchText, ',') ||
            !std::getline(row, velocityText, ',') ||
            !std::getline(row, durationText, ',') ||
            row.peek() != std::char_traits<char>::eof())
        {
          error = "The sequence CSV contains an invalid row.";
          return false;
        }

        std::uint64_t sampleTime = 0;
        std::uint64_t channel = 0;
        std::uint64_t pitch = 0;
        std::uint64_t velocity = 0;
        std::uint64_t duration = 0;
        if (!parseUnsigned(sampleTimeText, sampleTime) ||
            !parseUnsigned(channelText, channel) ||
            !parseUnsigned(pitchText, pitch) ||
            !parseUnsigned(velocityText, velocity) ||
            !parseUnsigned(durationText, duration) ||
            channel >= 16 || pitch >= kMidiNoteCount ||
            velocity > 127)
        {
          error = "The sequence CSV contains an invalid value.";
          return false;
        }

        NeuralSequenceNote note;
        note.sampleTime = sampleTime;
        note.channel = static_cast<std::uint8_t>(channel);
        note.pitch = static_cast<std::uint8_t>(pitch);
        note.velocity = static_cast<std::uint8_t>(velocity);
        note.duration = duration;
        if (sequence == "RIGHT")
        {
          note.hand = TrainingHand::Right;
          rightTemplate.push_back(note);
        }
        else if (sequence == "LEFT")
        {
          note.hand = TrainingHand::Left;
          leftTemplate.push_back(note);
        }
        else if (sequence == "FULL")
        {
          note.hand = TrainingHand::Full;
          fullTarget.push_back(note);
        }
        else
        {
          error = "The sequence CSV contains an invalid sequence label.";
          return false;
        }
      }

      if (rightTemplate.empty() || leftTemplate.empty() || fullTarget.empty())
      {
        error = "The sequence CSV must contain RIGHT, LEFT and FULL rows.";
        return false;
      }

      if (!ClearExamples())
      {
        error = "Could not clear the current sequence data.";
        return false;
      }

      {
        std::lock_guard<std::mutex> lock(mExamplesMutex);
        mRightTemplate = std::move(rightTemplate);
        mLeftTemplate = std::move(leftTemplate);
        mFullTarget = std::move(fullTarget);
        mExampleCount.store(
          mRightTemplate.size() + mLeftTemplate.size() + mFullTarget.size(),
          std::memory_order_relaxed);
      }
      mHasSession = false;
      error.clear();
      return true;
  }
  catch (const std::filesystem::filesystem_error&)
  {
    error = "The sequence CSV path is invalid or inaccessible.";
    return false;
  }
  catch (const std::bad_alloc&)
  {
    error = "Not enough memory to load the sequence CSV.";
    return false;
  }
}

std::size_t intellisplit::MidiTrainingDatasetWorker::ExampleCount() const noexcept
{
  return mExampleCount.load(std::memory_order_relaxed);
}

std::uint32_t intellisplit::MidiTrainingDatasetWorker::DroppedExamples() const noexcept
{
  return mDroppedExamples.load(std::memory_order_relaxed);
}

bool intellisplit::MidiTrainingDatasetWorker::HasFailed() const noexcept
{
  return mWorkerFailed.load(std::memory_order_relaxed);
}

bool intellisplit::MidiTrainingDatasetWorker::HandleTrainingRequest()
{
  if (!mTrainingRequested.exchange(false, std::memory_order_acq_rel))
    return false;

  mTrainingState.store(DatasetTrainingState::Training, std::memory_order_release);
  try
  {
    std::vector<NeuralSequenceNote> rightTemplate;
    std::vector<NeuralSequenceNote> leftTemplate;
    std::vector<NeuralSequenceNote> fullTarget;
    {
      std::lock_guard<std::mutex> lock(mExamplesMutex);
      rightTemplate = mRightTemplate;
      leftTemplate = mLeftTemplate;
      fullTarget = mFullTarget;
    }

    std::vector<std::uint8_t> modelBytes;
    DatasetTrainingMetrics metrics;
    std::string error;
    const bool succeeded = BuildSequenceModel(
      rightTemplate, leftTemplate, fullTarget, modelBytes, metrics, error);
    CompleteTraining(std::move(modelBytes), metrics, succeeded, std::move(error));
  }
  catch (const std::bad_alloc&)
  {
    CompleteTraining({}, DatasetTrainingMetrics{}, false, "Not enough memory to build the sequence model.");
  }

  return true;
}

bool intellisplit::MidiTrainingDatasetWorker::BuildSequenceModel(
  const std::vector<NeuralSequenceNote>& rightTemplate,
  const std::vector<NeuralSequenceNote>& leftTemplate,
  const std::vector<NeuralSequenceNote>& fullTarget,
  std::vector<std::uint8_t>& modelBytes,
  DatasetTrainingMetrics& metrics,
  std::string& error)
{
  if (rightTemplate.empty() || leftTemplate.empty() || fullTarget.empty())
  {
    error = "Capture RIGHT, LEFT and FULL before building the sequence model.";
    return false;
  }

  const auto normalizeAndSort = [](const std::vector<NeuralSequenceNote>& source) {
    std::vector<NeuralSequenceNote> sequence = source;
    const auto first = std::min_element(sequence.begin(), sequence.end(),
      [](const NeuralSequenceNote& left, const NeuralSequenceNote& right) {
        return left.sampleTime < right.sampleTime;
      });
    const std::uint64_t origin = first->sampleTime;
    for (NeuralSequenceNote& note : sequence)
      note.sampleTime -= origin;
    std::stable_sort(sequence.begin(), sequence.end(),
      [](const NeuralSequenceNote& left, const NeuralSequenceNote& right) {
        return left.sampleTime < right.sampleTime;
      });
    return sequence;
  };

  const std::vector<NeuralSequenceNote> normalizedRight = normalizeAndSort(rightTemplate);
  const std::vector<NeuralSequenceNote> normalizedLeft = normalizeAndSort(leftTemplate);
  const std::vector<NeuralSequenceNote> normalizedTarget = normalizeAndSort(fullTarget);

  const auto sequenceRange = [](const std::vector<NeuralSequenceNote>& sequence,
    std::uint64_t& start, std::uint64_t& end) {
    start = sequence.front().sampleTime;
    end = sequence.back().sampleTime;
    if (end <= start)
      end = start + 1;
  };
  std::uint64_t rightStart = 0;
  std::uint64_t rightEnd = 1;
  std::uint64_t leftStart = 0;
  std::uint64_t leftEnd = 1;
  std::uint64_t targetStart = 0;
  std::uint64_t targetEnd = 1;
  sequenceRange(normalizedRight, rightStart, rightEnd);
  sequenceRange(normalizedLeft, leftStart, leftEnd);
  sequenceRange(normalizedTarget, targetStart, targetEnd);

  const auto matchCost = [targetStart, targetEnd](
    const NeuralSequenceNote& target,
    const NeuralSequenceNote& templateNote,
    std::uint64_t templateStart,
    std::uint64_t templateEnd) {
    if (target.pitch != templateNote.pitch)
      return std::numeric_limits<double>::infinity();

    const double targetPosition = static_cast<double>(target.sampleTime - targetStart) /
      static_cast<double>(targetEnd - targetStart);
    const double templatePosition = static_cast<double>(
      templateNote.sampleTime - templateStart) /
      static_cast<double>(templateEnd - templateStart);
    const double durationScale = static_cast<double>(
      std::max<std::uint64_t>({target.duration, templateNote.duration, 1}));
    const double durationCost = static_cast<double>(
      target.duration > templateNote.duration
        ? target.duration - templateNote.duration
        : templateNote.duration - target.duration) / durationScale;
    const double velocityCost = static_cast<double>(std::abs(
      static_cast<int>(target.velocity) - static_cast<int>(templateNote.velocity))) /
      127.0;
    const double relativeTimeCost = std::abs(targetPosition - templatePosition);
    return 2.0 * relativeTimeCost +
      0.5 * durationCost + 0.1 * velocityCost;
  };

  const auto fallbackCost = [targetStart, targetEnd](
    const NeuralSequenceNote& target,
    const NeuralSequenceNote& templateNote,
    std::uint64_t templateStart,
    std::uint64_t templateEnd) {
    const double targetPosition = static_cast<double>(target.sampleTime - targetStart) /
      static_cast<double>(targetEnd - targetStart);
    const double templatePosition = static_cast<double>(
      templateNote.sampleTime - templateStart) /
      static_cast<double>(templateEnd - templateStart);
    const double pitchCost = static_cast<double>(std::abs(
      static_cast<int>(target.pitch) - static_cast<int>(templateNote.pitch)));
    const double durationCost = static_cast<double>(
      target.duration > templateNote.duration
        ? target.duration - templateNote.duration
        : templateNote.duration - target.duration) /
      static_cast<double>(std::max<std::uint64_t>(
        {target.duration, templateNote.duration, 1}));
    const double velocityCost = static_cast<double>(std::abs(
      static_cast<int>(target.velocity) - static_cast<int>(templateNote.velocity))) /
      127.0;
    return pitchCost + 2.0 * std::abs(targetPosition - templatePosition) +
      0.5 * durationCost + 0.1 * velocityCost;
  };

  NeuralSequenceModel model;
  model.targetNotes.reserve(normalizedTarget.size());
  struct AlignmentState
  {
    std::size_t rightCursor = 0;
    std::size_t leftCursor = 0;
    double cost = 0.0;
    std::vector<std::uint8_t> assignments;
    std::vector<std::size_t> matchedTargetIndices;
    std::size_t matchedCount = 0;
  };
  constexpr std::size_t kAlignmentBeamWidth = 64;
  constexpr std::size_t kAlignmentSearchAhead = 24;
  std::vector<AlignmentState> states(1);
  constexpr double kAlignmentGapPenalty = 0.75;
  mTrainingProgress.store(5, std::memory_order_relaxed);
  for (std::size_t targetIndex = 0; targetIndex < normalizedTarget.size(); ++targetIndex)
  {
    const NeuralSequenceNote& target = normalizedTarget[targetIndex];
    std::vector<AlignmentState> nextStates;
    nextStates.reserve(states.size() * 2);
    for (const AlignmentState& state : states)
    {
      const std::size_t searchRightEnd = std::min(
        normalizedRight.size(), state.rightCursor + kAlignmentSearchAhead);
      for (std::size_t rightIndex = state.rightCursor;
           rightIndex < searchRightEnd; ++rightIndex)
      {
        const NeuralSequenceNote& note = normalizedRight[rightIndex];
        const double cost = matchCost(target, note, rightStart, rightEnd);
        if (!std::isfinite(cost))
          continue;
        AlignmentState next = state;
        next.rightCursor = rightIndex + 1;
        next.cost += cost;
        next.assignments.push_back(0);
        next.matchedTargetIndices.push_back(targetIndex);
        ++next.matchedCount;
        nextStates.push_back(std::move(next));
      }

      const std::size_t searchLeftEnd = std::min(
        normalizedLeft.size(), state.leftCursor + kAlignmentSearchAhead);
      for (std::size_t leftIndex = state.leftCursor;
           leftIndex < searchLeftEnd; ++leftIndex)
      {
        const NeuralSequenceNote& note = normalizedLeft[leftIndex];
        const double cost = matchCost(target, note, leftStart, leftEnd);
        if (!std::isfinite(cost))
          continue;
        AlignmentState next = state;
        next.leftCursor = leftIndex + 1;
        next.cost += cost;
        next.assignments.push_back(1);
        next.matchedTargetIndices.push_back(targetIndex);
        ++next.matchedCount;
        nextStates.push_back(std::move(next));
      }

      AlignmentState skipped = state;
      skipped.cost += kAlignmentGapPenalty;
      skipped.assignments.push_back(2);
      skipped.matchedTargetIndices.push_back(targetIndex);
      nextStates.push_back(std::move(skipped));
    }

    if (nextStates.empty())
      break;
    std::stable_sort(nextStates.begin(), nextStates.end(),
      [](const AlignmentState& left, const AlignmentState& right) {
        if (left.matchedCount != right.matchedCount)
          return left.matchedCount > right.matchedCount;
        return left.cost < right.cost;
      });
    std::vector<AlignmentState> pruned;
    pruned.reserve(kAlignmentBeamWidth);
    for (AlignmentState& state : nextStates)
    {
      const auto duplicate = std::find_if(pruned.begin(), pruned.end(),
        [&state](const AlignmentState& candidate) {
          return candidate.rightCursor == state.rightCursor &&
            candidate.leftCursor == state.leftCursor;
        });
      if (duplicate == pruned.end())
        pruned.push_back(std::move(state));
      if (pruned.size() == kAlignmentBeamWidth)
        break;
    }
    states = std::move(pruned);
    const std::uint32_t progress = static_cast<std::uint32_t>(
      5 + ((targetIndex + 1) * 90) / normalizedTarget.size());
    mTrainingProgress.store(progress, std::memory_order_relaxed);
  }

  if (states.empty())
  {
    error = "The FULL capture did not align to the RIGHT and LEFT templates.";
    return false;
  }

  const AlignmentState& best = *std::min_element(
    states.begin(), states.end(), [](const AlignmentState& left,
      const AlignmentState& right) {
      const std::size_t leftCoverage = left.matchedCount;
      const std::size_t rightCoverage = right.matchedCount;
      if (leftCoverage != rightCoverage)
        return leftCoverage > rightCoverage;
      return left.cost < right.cost;
    });
  for (std::size_t index = 0; index < best.assignments.size(); ++index)
  {
    NeuralSequenceNote alignedNote =
      normalizedTarget[best.matchedTargetIndices[index]];
    if (best.assignments[index] == 2)
    {
      double rightCost = std::numeric_limits<double>::infinity();
      double leftCost = std::numeric_limits<double>::infinity();
      for (const NeuralSequenceNote& note : normalizedRight)
        rightCost = std::min(rightCost,
          fallbackCost(alignedNote, note, rightStart, rightEnd));
      for (const NeuralSequenceNote& note : normalizedLeft)
        leftCost = std::min(leftCost,
          fallbackCost(alignedNote, note, leftStart, leftEnd));
      alignedNote.hand = rightCost <= leftCost
        ? TrainingHand::Right : TrainingHand::Left;
    }
    else
    {
      alignedNote.hand = best.assignments[index] == 0
        ? TrainingHand::Right : TrainingHand::Left;
    }
    model.targetNotes.push_back(alignedNote);
  }
  const std::size_t aligned = best.matchedCount;

  metrics.trainingExamples = normalizedRight.size() + normalizedLeft.size();
  metrics.validationExamples = normalizedTarget.size();
  metrics.accuracy = static_cast<float>(aligned) /
    static_cast<float>(normalizedTarget.size());
  metrics.coverage = metrics.accuracy;
  metrics.coveredAccuracy = metrics.accuracy;
  mTrainingProgress.store(100, std::memory_order_relaxed);
  if (!SerializeNeuralSequenceModel(model, modelBytes))
  {
    error = "Could not serialize the sequence model.";
    return false;
  }
  error.clear();
  return true;
}

bool intellisplit::MidiTrainingDatasetWorker::TrainModel(
  const std::vector<TrainingExample>& examples,
  std::vector<std::uint8_t>& modelBytes,
  DatasetTrainingMetrics& metrics,
  std::string& error)
{
  if (examples.size() < 10)
  {
    error = "Collect at least 10 labeled note examples before training.";
    return false;
  }

  std::vector<OrderedExample> ordered;
  ordered.reserve(examples.size());
  for (std::size_t index = 0; index < examples.size(); ++index)
    ordered.push_back({examples[index].sessionId, examples[index].sampleTime, index});
  std::sort(ordered.begin(), ordered.end(), [](const OrderedExample& left, const OrderedExample& right) {
    if (left.sessionId != right.sessionId)
      return left.sessionId < right.sessionId;
    if (left.sampleTime != right.sampleTime)
      return left.sampleTime < right.sampleTime;
    return left.exampleIndex < right.exampleIndex;
  });

  std::vector<std::size_t> trainingIndices;
  std::vector<std::size_t> validationIndices;
  trainingIndices.reserve(examples.size());
  validationIndices.reserve(examples.size() / 4 + 1);
  std::size_t groupStart = 0;
  while (groupStart < ordered.size())
  {
    std::size_t groupEnd = groupStart + 1;
    while (groupEnd < ordered.size() && ordered[groupEnd].sessionId == ordered[groupStart].sessionId)
      ++groupEnd;

    const std::size_t groupSize = groupEnd - groupStart;
    if (groupSize < 2)
    {
      error = "Each training session must contain at least two labeled note examples.";
      return false;
    }
    const std::size_t split = std::max<std::size_t>(1, std::min(groupSize - 1, (groupSize * 4) / 5));
    for (std::size_t position = groupStart; position < groupEnd; ++position)
    {
      if (position < groupStart + split)
        trainingIndices.push_back(ordered[position].exampleIndex);
      else
        validationIndices.push_back(ordered[position].exampleIndex);
    }
    groupStart = groupEnd;
  }

  bool trainingHasRight = false;
  bool trainingHasLeft = false;
  bool validationHasRight = false;
  bool validationHasLeft = false;
  for (std::size_t index : trainingIndices)
  {
    trainingHasRight = trainingHasRight || examples[index].hand == TrainingHand::Right;
    trainingHasLeft = trainingHasLeft || examples[index].hand == TrainingHand::Left;
  }
  for (std::size_t index : validationIndices)
  {
    validationHasRight = validationHasRight || examples[index].hand == TrainingHand::Right;
    validationHasLeft = validationHasLeft || examples[index].hand == TrainingHand::Left;
  }
  if (!trainingHasRight || !trainingHasLeft || !validationHasRight || !validationHasLeft)
  {
    error = "Both RIGHT and LEFT examples must be present in the training and validation portions.";
    return false;
  }

  NativeHandModel model;
  std::mt19937 random(0x4953504Cu);
  const float inputLimit = std::sqrt(6.0f / static_cast<float>(kMidiFeatureCount + kNativeHandHiddenUnits));
  const float outputLimit = std::sqrt(6.0f / static_cast<float>(kNativeHandHiddenUnits + 2));
  std::uniform_real_distribution<float> inputWeights(-inputLimit, inputLimit);
  std::uniform_real_distribution<float> outputWeights(-outputLimit, outputLimit);
  for (float& weight : model.inputWeights)
    weight = inputWeights(random);
  for (float& weight : model.outputWeights)
    weight = outputWeights(random);

  std::array<float, kNativeParameterCount> firstMoment{};
  std::array<float, kNativeParameterCount> secondMoment{};
  std::array<float, kNativeParameterCount> gradients{};
  std::vector<std::size_t> shuffledTrainingIndices = trainingIndices;
  constexpr float betaOne = 0.9f;
  constexpr float betaTwo = 0.999f;
  constexpr float learningRate = 0.001f;
  constexpr float epsilon = 1.0e-8f;
  float betaOnePower = 1.0f;
  float betaTwoPower = 1.0f;

  const auto parameter = [&model](std::size_t index) -> float& {
    if (index < kNativeInputWeightCount)
      return model.inputWeights[index];
    if (index < kNativeOutputWeightOffset)
      return model.hiddenBiases[index - kNativeHiddenBiasOffset];
    if (index < kNativeOutputBiasOffset)
      return model.outputWeights[index - kNativeOutputWeightOffset];
    return model.outputBiases[index - kNativeOutputBiasOffset];
  };

  for (std::size_t epoch = 0; epoch < kTrainingEpochCount; ++epoch)
  {
    std::shuffle(shuffledTrainingIndices.begin(), shuffledTrainingIndices.end(), random);
    for (std::size_t batchStart = 0; batchStart < shuffledTrainingIndices.size(); batchStart += kTrainingBatchSize)
    {
      const std::size_t batchEnd = std::min(batchStart + kTrainingBatchSize, shuffledTrainingIndices.size());
      const std::size_t batchCount = batchEnd - batchStart;
      gradients.fill(0.0f);

      for (std::size_t position = batchStart; position < batchEnd; ++position)
      {
        const TrainingExample& example = examples[shuffledTrainingIndices[position]];
        MidiFeatureVector augmentedFeatures = example.features;
        ApplyRandomTransposition(augmentedFeatures, random);
        std::array<float, kNativeHandHiddenUnits> preActivations{};
        std::array<float, kNativeHandHiddenUnits> hidden{};
        for (std::size_t unit = 0; unit < kNativeHandHiddenUnits; ++unit)
        {
          float activation = model.hiddenBiases[unit];
          const std::size_t weightOffset = unit * kMidiFeatureCount;
          for (std::size_t feature = 0; feature < kMidiFeatureCount; ++feature)
            activation += model.inputWeights[weightOffset + feature] * augmentedFeatures[feature];
          preActivations[unit] = activation;
          hidden[unit] = std::max(0.0f, activation);
        }

        std::array<float, 2> logits = model.outputBiases;
        for (std::size_t label = 0; label < logits.size(); ++label)
        {
          const std::size_t weightOffset = label * kNativeHandHiddenUnits;
          for (std::size_t unit = 0; unit < hidden.size(); ++unit)
            logits[label] += model.outputWeights[weightOffset + unit] * hidden[unit];
        }
        const float maxLogit = std::max(logits[0], logits[1]);
        const float right = std::exp(logits[0] - maxLogit);
        const float left = std::exp(logits[1] - maxLogit);
        const float total = right + left;
        const std::array<float, 2> probabilities{right / total, left / total};
        const std::size_t expectedLabel = example.hand == TrainingHand::Right ? 0 : 1;
        const std::array<float, 2> outputGradient{
          probabilities[0] - (expectedLabel == 0 ? 1.0f : 0.0f),
          probabilities[1] - (expectedLabel == 1 ? 1.0f : 0.0f)};
        for (std::size_t label = 0; label < outputGradient.size(); ++label)
        {
          gradients[kNativeOutputBiasOffset + label] += outputGradient[label];
          const std::size_t weightOffset = label * kNativeHandHiddenUnits;
          for (std::size_t unit = 0; unit < hidden.size(); ++unit)
            gradients[kNativeOutputWeightOffset + weightOffset + unit] += outputGradient[label] * hidden[unit];
        }

        for (std::size_t unit = 0; unit < hidden.size(); ++unit)
        {
          if (preActivations[unit] <= 0.0f)
            continue;
          float hiddenGradient = 0.0f;
          for (std::size_t label = 0; label < outputGradient.size(); ++label)
            hiddenGradient += outputGradient[label] *
              model.outputWeights[label * kNativeHandHiddenUnits + unit];
          gradients[kNativeHiddenBiasOffset + unit] += hiddenGradient;
          const std::size_t weightOffset = unit * kMidiFeatureCount;
          for (std::size_t feature = 0; feature < kMidiFeatureCount; ++feature)
            gradients[weightOffset + feature] += hiddenGradient * augmentedFeatures[feature];
        }
      }

      betaOnePower *= betaOne;
      betaTwoPower *= betaTwo;
      const float correctionOne = 1.0f - betaOnePower;
      const float correctionTwo = 1.0f - betaTwoPower;
      const float inverseBatchCount = 1.0f / static_cast<float>(batchCount);
      for (std::size_t index = 0; index < kNativeParameterCount; ++index)
      {
        const float gradient = gradients[index] * inverseBatchCount;
        firstMoment[index] = betaOne * firstMoment[index] + (1.0f - betaOne) * gradient;
        secondMoment[index] = betaTwo * secondMoment[index] + (1.0f - betaTwo) * gradient * gradient;
        const float adjustedFirstMoment = firstMoment[index] / correctionOne;
        const float adjustedSecondMoment = secondMoment[index] / correctionTwo;
        parameter(index) -= learningRate * adjustedFirstMoment /
          (std::sqrt(adjustedSecondMoment) + epsilon);
      }
    }
    mTrainingProgress.store(
      static_cast<std::uint32_t>(((epoch + 1) * 100) / kTrainingEpochCount),
      std::memory_order_relaxed);
  }

  struct ValidationPrediction
  {
    float confidence;
    bool correct;
  };
  std::vector<ValidationPrediction> validationPredictions;
  validationPredictions.reserve(validationIndices.size());
  std::size_t correct = 0;
  for (std::size_t index : validationIndices)
  {
    const std::size_t expected = examples[index].hand == TrainingHand::Right ? 0 : 1;
    std::array<float, 2> probabilities{};
    std::array<float, 2> noHistoryProbabilities{};
    ComputeProbabilities(model, examples[index].features, probabilities);
    MidiFeatureVector noHistoryFeatures = examples[index].features;
    std::fill(
      noHistoryFeatures.begin() + kMidiSequenceIntervalOffset,
      noHistoryFeatures.end(),
      0.0f);
    ComputeProbabilities(model, noHistoryFeatures, noHistoryProbabilities);
    const float rightScore = expected == 0 ? probabilities[0] : noHistoryProbabilities[0];
    const float leftScore = expected == 1 ? probabilities[1] : noHistoryProbabilities[1];
    const float scoreTotal = rightScore + leftScore;
    const std::size_t predicted = rightScore >= leftScore ? 0 : 1;
    const bool isCorrect = predicted == expected;
    correct += isCorrect ? 1 : 0;
    const float confidence = scoreTotal > 0.0f
      ? std::max(rightScore, leftScore) / scoreTotal
      : 0.5f;
    validationPredictions.push_back({confidence, isCorrect});
  }

  std::sort(validationPredictions.begin(), validationPredictions.end(),
    [](const ValidationPrediction& left, const ValidationPrediction& right) {
      return left.confidence < right.confidence;
    });

  std::size_t bestCovered = 0;
  std::size_t bestCoveredCorrect = 0;
  float calibratedThreshold = 1.0f;
  for (std::size_t candidateIndex = 0; candidateIndex < validationPredictions.size(); ++candidateIndex)
  {
    const float candidateThreshold = validationPredictions[candidateIndex].confidence;
    if (candidateIndex > 0 &&
        candidateThreshold == validationPredictions[candidateIndex - 1].confidence)
      continue;

    std::size_t covered = 0;
    std::size_t coveredCorrect = 0;
    for (const ValidationPrediction& prediction : validationPredictions)
    {
      if (prediction.confidence >= candidateThreshold)
      {
        ++covered;
        coveredCorrect += prediction.correct ? 1 : 0;
      }
    }

    const float coveredAccuracy = covered
      ? static_cast<float>(coveredCorrect) / static_cast<float>(covered)
      : 0.0f;
    if (covered > bestCovered && coveredAccuracy >= kMinimumCoveredValidationAccuracy)
    {
      bestCovered = covered;
      bestCoveredCorrect = coveredCorrect;
      calibratedThreshold = candidateThreshold;
    }
  }

  model.confidenceThreshold = calibratedThreshold;
  metrics.trainingExamples = trainingIndices.size();
  metrics.validationExamples = validationIndices.size();
  metrics.accuracy = static_cast<float>(correct) / static_cast<float>(validationIndices.size());
  metrics.coverage = static_cast<float>(bestCovered) / static_cast<float>(validationIndices.size());
  metrics.coveredAccuracy = bestCovered
    ? static_cast<float>(bestCoveredCorrect) / static_cast<float>(bestCovered)
    : 0.0f;

  if (!SerializeNativeHandModel(model, modelBytes))
  {
    error = "Could not serialize the trained native model.";
    return false;
  }
  error.clear();
  return true;
}

void intellisplit::MidiTrainingDatasetWorker::CompleteTraining(
  std::vector<std::uint8_t> modelBytes,
  DatasetTrainingMetrics metrics,
  bool succeeded,
  std::string error)
{
  {
    std::lock_guard<std::mutex> lock(mTrainingResultMutex);
    mTrainedModelBytes = std::move(modelBytes);
    mTrainingMetrics = metrics;
    mTrainingResultSucceeded = succeeded;
    mTrainingError = std::move(error);
    mTrainingResultReady = true;
  }
  mTrainingState.store(
    succeeded ? DatasetTrainingState::Ready : DatasetTrainingState::Failed,
    std::memory_order_release);
}

void intellisplit::MidiTrainingDatasetWorker::Run() noexcept
{
  MidiTrainingEvent event;
  while (true)
  {
    HandleClearRequest();
    bool processedEvent = false;
    while (mCapture.TryPop(event))
    {
      if (HandleClearRequest())
      {
        processedEvent = true;
        break;
      }

      try
      {
        ProcessEvent(event);
      }
      catch (const std::bad_alloc&)
      {
        mWorkerFailed.store(true, std::memory_order_release);
        mStopRequested.store(true, std::memory_order_release);
        const DatasetTrainingState trainingState = mTrainingState.load(std::memory_order_acquire);
        if (trainingState == DatasetTrainingState::Queued || trainingState == DatasetTrainingState::Training)
          CompleteTraining({}, DatasetTrainingMetrics{}, false,
            "Not enough memory to process training data.");
        mClearCondition.notify_all();
        return;
      }
      processedEvent = true;
    }

    if (mStopRequested.load(std::memory_order_acquire))
      return;
    if (HandleTrainingRequest())
      processedEvent = true;
    if (!processedEvent)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

bool intellisplit::MidiTrainingDatasetWorker::HandleClearRequest()
{
  const std::uint64_t request = mClearRequested.load(std::memory_order_acquire);
  if (request == mClearHandled)
    return false;

  MidiTrainingEvent discardedEvent;
  while (mCapture.TryPop(discardedEvent))
  {
  }

  mDiscardedSessionId = mClearSessionId.load(std::memory_order_acquire);
  mHasDiscardedSession = mDiscardedSessionId != 0;

  {
    std::lock_guard<std::mutex> lock(mExamplesMutex);
    mExamples.clear();
    mRightTemplate.clear();
    mLeftTemplate.clear();
    mFullTarget.clear();
    mExampleCount.store(0, std::memory_order_relaxed);
    mDroppedExamples.store(0, std::memory_order_relaxed);
  }

  mHasSession = false;
  for (auto& hand : mActiveSequenceNotes)
  {
    for (auto& channel : hand)
    {
      for (auto& note : channel)
        note.clear();
    }
  }
  mClearHandled = request;
  {
    std::lock_guard<std::mutex> lock(mClearMutex);
    mClearCompleted = request;
  }
  mClearCondition.notify_all();
  return true;
}

void intellisplit::MidiTrainingDatasetWorker::ProcessEvent(const MidiTrainingEvent& event)
{
  if (mHasDiscardedSession && event.sessionId == mDiscardedSessionId)
    return;

  RecordSequenceEvent(event);
  if (event.hand == TrainingHand::Full)
    return;

  if (!mHasSession || event.sessionId != mLastSessionId)
  {
    mFeatureExtractor.Reset(event.sampleRate);
    mLastSessionId = event.sessionId;
    mHasSession = true;
  }

  MidiFeatureVector features;
  if (!mFeatureExtractor.Process(event, features))
    return;

  std::lock_guard<std::mutex> lock(mExamplesMutex);
  if (mExamples.size() >= kMaxTrainingExamples)
  {
    mDroppedExamples.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  TrainingExample example;
  example.sessionId = event.sessionId;
  example.sampleTime = event.sampleTime;
  example.hand = event.hand;
  example.features = features;
  mExamples.push_back(example);
  mExampleCount.store(mExamples.size(), std::memory_order_relaxed);
}

void intellisplit::MidiTrainingDatasetWorker::RecordSequenceEvent(const MidiTrainingEvent& event)
{
  const std::size_t handIndex = event.hand == TrainingHand::Right
    ? 0u : event.hand == TrainingHand::Left ? 1u : 2u;
  std::vector<NeuralSequenceNote>& sequence =
    handIndex == 0u ? mRightTemplate :
    handIndex == 1u ? mLeftTemplate : mFullTarget;

  if (event.type == MidiTrainingEventType::NoteOn)
  {
    NeuralSequenceNote note;
    note.sampleTime = event.sampleTime;
    note.channel = event.channel;
    note.pitch = event.data1;
    note.velocity = event.data2;
    note.hand = event.hand;
    sequence.push_back(note);
    mActiveSequenceNotes[handIndex][event.channel][event.data1].push_back(
      sequence.size() - 1);
    return;
  }

  if (event.type == MidiTrainingEventType::NoteOff)
  {
    auto& active = mActiveSequenceNotes[handIndex][event.channel][event.data1];
    if (active.empty())
      return;
    const std::size_t index = active.back();
    active.pop_back();
    if (index < sequence.size() && event.sampleTime >= sequence[index].sampleTime)
      sequence[index].duration = event.sampleTime - sequence[index].sampleTime;
  }
}
