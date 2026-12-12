#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace intellisplit
{
enum class TrainingHand : std::uint8_t
{
  Right,
  Left,
  Full
};

enum class MidiTrainingEventType : std::uint8_t
{
  NoteOn,
  NoteOff,
  Sustain
};

struct MidiTrainingEvent
{
  std::uint64_t sampleTime = 0;
  double sampleRate = 48000.0;
  std::uint32_t sessionId = 0;
  std::uint8_t channel = 0;
  std::uint8_t data1 = 0;
  std::uint8_t data2 = 0;
  MidiTrainingEventType type = MidiTrainingEventType::NoteOn;
  TrainingHand hand = TrainingHand::Right;
};

template<std::size_t Capacity>
class SpscMidiEventQueue
{
  static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
  static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "MIDI capture queue must be lock-free");

public:
  bool TryPush(const MidiTrainingEvent& event) noexcept
  {
    const std::uint32_t write = mWrite.load(std::memory_order_relaxed);
    const std::uint32_t read = mRead.load(std::memory_order_acquire);
    if (write - read >= Capacity)
    {
      mDropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }

    mEvents[write & (Capacity - 1)] = event;
    mWrite.store(write + 1, std::memory_order_release);
    return true;
  }

  bool TryPop(MidiTrainingEvent& event) noexcept
  {
    const std::uint32_t read = mRead.load(std::memory_order_relaxed);
    if (read == mWrite.load(std::memory_order_acquire))
      return false;

    event = mEvents[read & (Capacity - 1)];
    mRead.store(read + 1, std::memory_order_release);
    return true;
  }

  std::uint32_t DroppedEvents() const noexcept
  {
    return mDropped.load(std::memory_order_relaxed);
  }

private:
  std::array<MidiTrainingEvent, Capacity> mEvents{};
  std::atomic<std::uint32_t> mWrite{0};
  std::atomic<std::uint32_t> mRead{0};
  std::atomic<std::uint32_t> mDropped{0};
};

class MidiTrainingCapture
{
public:
  static constexpr std::size_t kQueueCapacity = 8192;

  bool Begin(TrainingHand hand) noexcept;
  bool Pause() noexcept;
  bool Resume() noexcept;
  void Stop() noexcept;
  bool CurrentHand(TrainingHand& hand) const noexcept;
  bool IsCapturing() const noexcept;
  bool IsPaused() const noexcept;
  bool TryCapture(MidiTrainingEvent event) noexcept;
  bool TryPop(MidiTrainingEvent& event) noexcept;
  std::uint32_t CurrentSessionId() const noexcept;
  std::uint32_t DroppedEvents() const noexcept;

private:
  enum class State : std::uint32_t
  {
    Idle,
    CapturingRight,
    CapturingLeft,
    CapturingFull,
    PausedRight,
    PausedLeft,
    PausedFull
  };

  static constexpr std::uint32_t kStateMask = 0x7;
  static constexpr std::uint32_t kMaxSessionId = (1u << 29) - 1;
  static State GetState(std::uint32_t token) noexcept;
  static TrainingHand GetHand(State state) noexcept;

  SpscMidiEventQueue<kQueueCapacity> mQueue;
  std::atomic<std::uint32_t> mStateSessionToken{0};
};
}
