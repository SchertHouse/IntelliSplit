#pragma once

#include "MidiFeatureExtractor.h"
#include "NeuralSequenceModel.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace intellisplit
{
enum class DatasetTrainingState : std::uint8_t
{
  Idle,
  Queued,
  Training,
  Ready,
  Failed
};

struct DatasetTrainingMetrics
{
  std::size_t trainingExamples = 0;
  std::size_t validationExamples = 0;
  float accuracy = 0.0f;
  float coverage = 0.0f;
  float coveredAccuracy = 0.0f;
};

class MidiTrainingDatasetWorker
{
public:
  explicit MidiTrainingDatasetWorker(MidiTrainingCapture& capture, bool startWorker = true);
  ~MidiTrainingDatasetWorker();

  MidiTrainingDatasetWorker(const MidiTrainingDatasetWorker&) = delete;
  MidiTrainingDatasetWorker& operator=(const MidiTrainingDatasetWorker&) = delete;

  bool ExportCsv(const char* path, std::string& error) const;
  bool ImportCsv(const char* path, std::string& error);
  bool ClearExamples();
  bool RequestTraining(std::string& error);
  bool TakeTrainingResult(
    std::vector<std::uint8_t>& modelBytes,
    DatasetTrainingMetrics& metrics,
    bool& succeeded,
    std::string& error);
  bool WorkerAvailable() const noexcept;
  DatasetTrainingState TrainingState() const noexcept;
  std::uint32_t TrainingProgress() const noexcept;
  std::size_t ExampleCount() const noexcept;
  std::uint32_t DroppedExamples() const noexcept;
  bool HasFailed() const noexcept;

private:
  struct TrainingExample
  {
    std::uint32_t sessionId = 0;
    std::uint64_t sampleTime = 0;
    TrainingHand hand = TrainingHand::Right;
    MidiFeatureVector features{};
  };

  static constexpr std::size_t kMaxTrainingExamples = 20000;

  void Run() noexcept;
  bool HandleClearRequest();
  bool HandleTrainingRequest();
  bool TrainModel(
    const std::vector<TrainingExample>& examples,
    std::vector<std::uint8_t>& modelBytes,
    DatasetTrainingMetrics& metrics,
    std::string& error);
  bool BuildSequenceModel(
    const std::vector<NeuralSequenceNote>& rightTemplate,
    const std::vector<NeuralSequenceNote>& leftTemplate,
    const std::vector<NeuralSequenceNote>& fullTarget,
    std::vector<std::uint8_t>& modelBytes,
    DatasetTrainingMetrics& metrics,
    std::string& error);
  void CompleteTraining(
    std::vector<std::uint8_t> modelBytes,
    DatasetTrainingMetrics metrics,
    bool succeeded,
    std::string error);
  void ProcessEvent(const MidiTrainingEvent& event);
  void RecordSequenceEvent(const MidiTrainingEvent& event);

  MidiTrainingCapture& mCapture;
  MidiFeatureExtractor mFeatureExtractor;
  mutable std::mutex mExamplesMutex;
  std::vector<TrainingExample> mExamples;
  std::vector<NeuralSequenceNote> mRightTemplate;
  std::vector<NeuralSequenceNote> mLeftTemplate;
  std::vector<NeuralSequenceNote> mFullTarget;
  std::array<
    std::array<std::array<std::vector<std::size_t>, kMidiNoteCount>, 16>, 3>
    mActiveSequenceNotes;
  std::atomic<std::size_t> mExampleCount{0};
  std::atomic<std::uint32_t> mDroppedExamples{0};
  std::atomic<std::uint64_t> mClearRequested{0};
  std::atomic<std::uint32_t> mClearSessionId{0};
  std::mutex mClearMutex;
  std::condition_variable mClearCondition;
  std::uint64_t mClearCompleted = 0;
  std::uint64_t mClearHandled = 0;
  std::uint32_t mDiscardedSessionId = 0;
  bool mHasDiscardedSession = false;
  std::atomic<bool> mTrainingRequested{false};
  std::atomic<DatasetTrainingState> mTrainingState{DatasetTrainingState::Idle};
  std::atomic<std::uint32_t> mTrainingProgress{0};
  std::mutex mTrainingResultMutex;
  bool mTrainingResultReady = false;
  bool mTrainingResultSucceeded = false;
  std::vector<std::uint8_t> mTrainedModelBytes;
  DatasetTrainingMetrics mTrainingMetrics;
  std::string mTrainingError;
  std::atomic<bool> mWorkerFailed{false};
  std::atomic<bool> mStopRequested{false};
  std::thread mThread;
  std::uint32_t mLastSessionId = 0;
  bool mHasSession = false;
};
}
