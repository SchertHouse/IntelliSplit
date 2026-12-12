#include "MidiTrainingCapture.h"

namespace intellisplit
{
bool MidiTrainingCapture::Begin(TrainingHand hand) noexcept
{
  const std::uint32_t currentToken = mStateSessionToken.load(std::memory_order_acquire);
  if (GetState(currentToken) != State::Idle)
    return false;

  std::uint32_t sessionId = (currentToken >> 3) + 1;
  if (sessionId > kMaxSessionId)
    sessionId = 1;

  const State state = hand == TrainingHand::Right
    ? State::CapturingRight
    : hand == TrainingHand::Left ? State::CapturingLeft : State::CapturingFull;
  const std::uint32_t nextToken = (sessionId << 3) | static_cast<std::uint32_t>(state);
  mStateSessionToken.store(nextToken, std::memory_order_release);
  return true;
}

bool MidiTrainingCapture::Pause() noexcept
{
  std::uint32_t token = mStateSessionToken.load(std::memory_order_acquire);
  State nextState;
  switch (GetState(token))
  {
  case State::CapturingRight:
    nextState = State::PausedRight;
    break;
  case State::CapturingLeft:
    nextState = State::PausedLeft;
    break;
  case State::CapturingFull:
    nextState = State::PausedFull;
    break;
  default:
    return false;
  }

  const std::uint32_t nextToken = (token & ~kStateMask) | static_cast<std::uint32_t>(nextState);
  return mStateSessionToken.compare_exchange_strong(token, nextToken, std::memory_order_acq_rel);
}

bool MidiTrainingCapture::Resume() noexcept
{
  std::uint32_t token = mStateSessionToken.load(std::memory_order_acquire);
  State nextState;
  switch (GetState(token))
  {
  case State::PausedRight:
    nextState = State::CapturingRight;
    break;
  case State::PausedLeft:
    nextState = State::CapturingLeft;
    break;
  case State::PausedFull:
    nextState = State::CapturingFull;
    break;
  default:
    return false;
  }

  const std::uint32_t nextToken = (token & ~kStateMask) | static_cast<std::uint32_t>(nextState);
  return mStateSessionToken.compare_exchange_strong(token, nextToken, std::memory_order_acq_rel);
}

void MidiTrainingCapture::Stop() noexcept
{
  std::uint32_t token = mStateSessionToken.load(std::memory_order_acquire);
  while (GetState(token) != State::Idle)
  {
    const std::uint32_t nextToken = token & ~kStateMask;
    if (mStateSessionToken.compare_exchange_weak(token, nextToken, std::memory_order_acq_rel))
      return;
  }
}

bool MidiTrainingCapture::CurrentHand(TrainingHand& hand) const noexcept
{
  const State state = GetState(mStateSessionToken.load(std::memory_order_acquire));
  if (state == State::CapturingRight || state == State::PausedRight)
  {
    hand = TrainingHand::Right;
    return true;
  }
  if (state == State::CapturingLeft || state == State::PausedLeft)
  {
    hand = TrainingHand::Left;
    return true;
  }
  if (state == State::CapturingFull || state == State::PausedFull)
  {
    hand = TrainingHand::Full;
    return true;
  }
  return false;
}

bool MidiTrainingCapture::IsCapturing() const noexcept
{
  const State state = GetState(mStateSessionToken.load(std::memory_order_acquire));
  return state == State::CapturingRight || state == State::CapturingLeft ||
    state == State::CapturingFull;
}

bool MidiTrainingCapture::IsPaused() const noexcept
{
  const State state = GetState(mStateSessionToken.load(std::memory_order_acquire));
  return state == State::PausedRight || state == State::PausedLeft ||
    state == State::PausedFull;
}

bool MidiTrainingCapture::TryCapture(MidiTrainingEvent event) noexcept
{
  const std::uint32_t token = mStateSessionToken.load(std::memory_order_acquire);
  const State state = GetState(token);
  const bool capturing = state == State::CapturingRight ||
    state == State::CapturingLeft || state == State::CapturingFull;
  const bool pausedContextEvent =
    (state == State::PausedRight || state == State::PausedLeft ||
      state == State::PausedFull) &&
    event.type != MidiTrainingEventType::NoteOn;
  if (!capturing && !pausedContextEvent)
    return false;

  event.sessionId = token >> 3;
  event.hand = GetHand(state);
  return mQueue.TryPush(event);
}

bool MidiTrainingCapture::TryPop(MidiTrainingEvent& event) noexcept
{
  return mQueue.TryPop(event);
}

std::uint32_t MidiTrainingCapture::CurrentSessionId() const noexcept
{
  return mStateSessionToken.load(std::memory_order_acquire) >> 3;
}

std::uint32_t MidiTrainingCapture::DroppedEvents() const noexcept
{
  return mQueue.DroppedEvents();
}

MidiTrainingCapture::State MidiTrainingCapture::GetState(std::uint32_t token) noexcept
{
  return static_cast<State>(token & kStateMask);
}

TrainingHand MidiTrainingCapture::GetHand(State state) noexcept
{
  if (state == State::CapturingLeft || state == State::PausedLeft)
    return TrainingHand::Left;
  if (state == State::CapturingFull || state == State::PausedFull)
    return TrainingHand::Full;
  return TrainingHand::Right;
}
}
