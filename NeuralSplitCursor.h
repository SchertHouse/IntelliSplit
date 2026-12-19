#pragma once

#include "MidiTrainingCapture.h"
#include "SplitAlgorithm.h"

#include <algorithm>
#include <cmath>

namespace intellisplit
{
class NeuralSplitCursor
{
public:
  void Reset(float splitPoint) noexcept
  {
    mSplitPoint = ClampSplitPoint(splitPoint, SplitParameters{});
    mLastLeftNote = -1;
    mLastRightNote = -1;
  }

  float ObserveClassifiedNote(
    int note,
    TrainingHand hand,
    const SplitParameters& parameters) noexcept
  {
    if (note < 0 || note >= static_cast<int>(kMidiNoteCount))
      return mSplitPoint;

    if (hand == TrainingHand::Left)
      mLastLeftNote = note;
    else
      mLastRightNote = note;

    return SetInterpolatedTarget(parameters);
  }

  TrainingHand AssignInterpolatedNote(
    int note,
    const SplitParameters& parameters) noexcept
  {
    MoveTowardInterpolatedTarget(parameters);
    return static_cast<float>(note) < mSplitPoint
      ? TrainingHand::Left : TrainingHand::Right;
  }

  TrainingHand AssignInterpolatedNote(
    int note,
    const SplitParameters& parameters,
    float trajectorySplitPoint) noexcept
  {
    MoveTowardTarget(trajectorySplitPoint, parameters);
    return static_cast<float>(note) < mSplitPoint
      ? TrainingHand::Left : TrainingHand::Right;
  }

  float SplitPoint() const noexcept
  {
    return mSplitPoint;
  }

private:
  static float ClampSplitPoint(
    float splitPoint,
    const SplitParameters& parameters) noexcept
  {
    const float lower = static_cast<float>(std::clamp(
      parameters.minimumNote, 0, static_cast<int>(kMidiNoteCount) - 1));
    const float upper = static_cast<float>(std::clamp(
      parameters.maximumNote, 0, static_cast<int>(kMidiNoteCount) - 1));
    if (lower <= upper)
      return std::clamp(splitPoint, lower, upper);
    return std::clamp(splitPoint, 0.0f, static_cast<float>(kMidiNoteCount - 1));
  }

  float InterpolatedTarget() const noexcept
  {
    float target = mSplitPoint;
    if (mLastLeftNote >= 0 && mLastRightNote >= 0)
      target = static_cast<float>(mLastLeftNote + mLastRightNote) * 0.5f;
    else if (mLastLeftNote >= 0)
      target = static_cast<float>(mLastLeftNote) + 0.5f;
    else if (mLastRightNote >= 0)
      target = static_cast<float>(mLastRightNote) - 0.5f;

    return target;
  }

  float SetInterpolatedTarget(const SplitParameters& parameters) noexcept
  {
    mSplitPoint = ClampSplitPoint(InterpolatedTarget(), parameters);
    return mSplitPoint;
  }

  float MoveTowardInterpolatedTarget(const SplitParameters& parameters) noexcept
  {
    return MoveTowardTarget(InterpolatedTarget(), parameters);
  }

  float MoveTowardTarget(
    float target,
    const SplitParameters& parameters) noexcept
  {
    target = ClampSplitPoint(target, parameters);
    mSplitPoint = ClampSplitPoint(mSplitPoint, parameters);
    const float maximumStep = std::clamp(
      std::isfinite(parameters.maximumSplitPointStep)
        ? parameters.maximumSplitPointStep : kUnrestrictedSplitPointStep,
      kMinimumSplitPointStep,
      kUnrestrictedSplitPointStep);
    mSplitPoint += std::clamp(target - mSplitPoint, -maximumStep, maximumStep);
    return mSplitPoint;
  }

  float mSplitPoint = static_cast<float>((kMidiNoteCount - 1) / 2);
  int mLastLeftNote = -1;
  int mLastRightNote = -1;
};
}
