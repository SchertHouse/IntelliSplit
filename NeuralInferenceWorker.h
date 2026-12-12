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
  NeuralInferenceWorker();
  ~NeuralInferenceWorker();

  NeuralInferenceWorker(const NeuralInferenceWorker&) = delete;
  NeuralInferenceWorker& operator=(const NeuralInferenceWorker&) = delete;

  bool RequestModelLoad(std::vector<std::uint8_t> modelBytes);
  void RequestModelClear();
  bool SubmitEvent(const MidiTrainingEvent& event, std::uint32_t requestId) noexcept;
  void SetResyncMilliseconds(double milliseconds) noexcept;
  void SetGlobalSearchEnabled(bool enabled) noexcept;
  bool TryPopResult(NeuralInferenceResult& result) noexcept;
  NeuralModelStatus ModelStatus() const noexcept;
  std::string ModelError() const;
  std::uint32_t DroppedEvents() const noexcept;
  std::uint32_t DroppedResults() const noexcept;

private:
  struct WorkItem
  {
    MidiTrainingEvent event;
    std::uint32_t requestId = 0;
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
  bool LoadPendingModel();
  void ProcessWorkItem(const WorkItem& item);
  void SetModelError(const std::string& error);

  SpscQueue<WorkItem, 4096> mWorkQueue;
  SpscQueue<NeuralInferenceResult, 4096> mResultQueue;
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
  std::atomic<std::uint32_t> mResyncMilliseconds{3000};
  std::atomic<bool> mGlobalSearchEnabled{true};
  std::atomic<bool> mStopRequested{false};
  std::thread mThread;
  std::uint32_t mLastSessionId = 0;
  double mSampleRate = 48000.0;
  bool mHasSession = false;
};
}
