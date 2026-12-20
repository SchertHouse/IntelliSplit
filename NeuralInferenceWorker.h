#pragma once

#include "NeuralSequenceMatcher.h"
#include "MidiFeatureExtractor.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace intellisplit
{
struct NeuralInferenceResult
{
  std::uint32_t requestId = 0;
  TrainingHand hand = TrainingHand::Right;
  bool inferenceCompleted = false;
  bool classified = false;
  float trajectorySplitPoint = 0.0f;
  bool hasTrajectory = false;
};

enum class NeuralModelStatus : std::uint8_t
{
  Empty,
  Loading,
  Ready,
  Failed
};

class NeuralInferenceWorker
{
public:
  explicit NeuralInferenceWorker(bool startWorker = true);
  ~NeuralInferenceWorker();

  NeuralInferenceWorker(const NeuralInferenceWorker&) = delete;
  NeuralInferenceWorker& operator=(const NeuralInferenceWorker&) = delete;

  bool RequestModelLoad(std::vector<std::uint8_t> modelBytes);
  void RequestModelClear();
  bool SubmitEvent(const MidiTrainingEvent& event, std::uint32_t requestId) noexcept;
  bool WorkerAvailable() const noexcept;
  void SetResyncMilliseconds(double milliseconds) noexcept;
  void SetGlobalSearchEnabled(bool enabled) noexcept;
  bool TryPopResult(NeuralInferenceResult& result) noexcept;
  NeuralModelStatus ModelStatus() const noexcept;
  std::string ModelError() const;
  std::string ProgressLogPath() const;
  std::string ProgressLogError() const;
  bool ProgressLogReady() const noexcept;
  bool ProgressLogFailed() const noexcept;
  std::uint32_t DroppedProgressLogRecords() const noexcept;
  std::uint32_t DroppedEvents() const noexcept;
  std::uint32_t DroppedResults() const noexcept;

private:
  struct WorkItem
  {
    MidiTrainingEvent event;
    std::uint32_t requestId = 0;
  };

  struct ProgressLogRecord
  {
    std::uint32_t requestId = 0;
    std::uint32_t sessionId = 0;
    std::uint64_t sampleTime = 0;
    double sampleRate = 48000.0;
    std::uint8_t channel = 0;
    std::uint8_t pitch = 0;
    TrainingHand hand = TrainingHand::Right;
    std::size_t candidateCursor = 0;
    std::size_t trackedCursor = 0;
    std::size_t targetNoteCount = 0;
    bool classified = false;
  };

  static constexpr std::size_t kMaxTrackedAssignmentsPerNote = 64;

  template<typename T, std::size_t Capacity>
  class SpscQueue
  {
    static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0,
      "Queue capacity must be a power of two");

  public:
    bool TryPush(const T& item) noexcept
    {
      const std::uint32_t write = mWrite.load(std::memory_order_relaxed);
      const std::uint32_t read = mRead.load(std::memory_order_acquire);
      if (write - read >= Capacity)
        return false;
      mItems[write & (Capacity - 1)] = item;
      mWrite.store(write + 1, std::memory_order_release);
      return true;
    }

    bool TryPop(T& item) noexcept
    {
      const std::uint32_t read = mRead.load(std::memory_order_relaxed);
      if (read == mWrite.load(std::memory_order_acquire))
        return false;
      item = mItems[read & (Capacity - 1)];
      mRead.store(read + 1, std::memory_order_release);
      return true;
    }

  private:
    std::array<T, Capacity> mItems{};
    std::atomic<std::uint32_t> mWrite{0};
    std::atomic<std::uint32_t> mRead{0};
  };

  void Run() noexcept;
  void RunProgressLogger() noexcept;
  bool LoadPendingModel();
  void QueueProgressLogRecord(const WorkItem& item, bool classified, TrainingHand hand) noexcept;
  void SetProgressLogError(const std::string& error);
  void ProcessWorkItem(const WorkItem& item);
  void SetModelError(const std::string& error);

  SpscQueue<WorkItem, 4096> mWorkQueue;
  SpscQueue<NeuralInferenceResult, 4096> mResultQueue;
  SpscQueue<ProgressLogRecord, 4096> mProgressLogQueue;
  NeuralSequenceMatcher mMatcher;
  std::array<std::array<std::vector<TrainingHand>, kMidiNoteCount>, 16> mAssignedHands;
  mutable std::mutex mModelMutex;
  std::vector<std::uint8_t> mPendingModelBytes;
  bool mHasPendingModel = false;
  bool mPendingModelClear = false;
  std::string mModelError;
  std::atomic<NeuralModelStatus> mModelStatus{NeuralModelStatus::Empty};
  std::atomic<std::uint32_t> mDroppedEvents{0};
  std::atomic<std::uint32_t> mDroppedResults{0};
  std::atomic<std::uint32_t> mDroppedProgressLogRecords{0};
  std::atomic<bool> mProgressLogReady{false};
  std::atomic<bool> mProgressLogFailed{false};
  std::atomic<bool> mProgressLogStopRequested{false};
  std::atomic<std::uint32_t> mResyncMilliseconds{3000};
  std::atomic<bool> mGlobalSearchEnabled{true};
  std::atomic<bool> mStopRequested{false};
  mutable std::mutex mProgressLogMutex;
  std::string mProgressLogPath;
  std::string mProgressLogError;
  std::thread mThread;
  std::thread mProgressLogThread;
  std::uint32_t mLastSessionId = 0;
  double mSampleRate = 48000.0;
  bool mHasSession = false;
};
}
