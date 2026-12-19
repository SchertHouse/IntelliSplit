#include "SmoothedDynamicSplitAlgorithm.h"

#include "Utils.h"

#include <algorithm>
#include <cmath>

namespace intellisplit
{
SmoothedDynamicSplitAlgorithm::SmoothedDynamicSplitAlgorithm()
{
  mLeftDynamicNotes.reserve(kMidiNoteCount);
  mRightDynamicNotes.reserve(kMidiNoteCount);
}

HandAssignment SmoothedDynamicSplitAlgorithm::NoteOn(
  MidiNote note,
  const SplitParameters& parameters,
  float smoothingP)
{
  mHeldNotes[note] = true;
  mReleasedNotes[note] = false;
  EvolveActivity(smoothingP, parameters, note);
  return ProcessNoteOn(note, parameters);
}

void SmoothedDynamicSplitAlgorithm::NoteOff(MidiNote note)
{
  mHeldNotes[note] = false;
  mReleasedNotes[note] = true;
}

void SmoothedDynamicSplitAlgorithm::Evolve(float smoothingP, const SplitParameters& parameters)
{
  EvolveActivity(smoothingP, parameters);

  const float difference = mTargetSplitPoint - mSplitPoint;
  const float maxStep = std::clamp(
    parameters.maximumSplitPointStep,
    kMinimumSplitPointStep,
    kUnrestrictedSplitPointStep);
  mSplitPoint += std::clamp(difference, -maxStep, maxStep);
}

void SmoothedDynamicSplitAlgorithm::Reset(float splitPoint)
{
  mSplitPoint = splitPoint;
  mTargetSplitPoint = splitPoint;
  mJustReset = true;
}

void SmoothedDynamicSplitAlgorithm::SetSplitPointImmediately(float splitPoint)
{
  const float boundedSplitPoint =
    std::clamp(splitPoint, 0.0f, static_cast<float>(kMidiNoteCount - 1));
  mSplitPoint = boundedSplitPoint;
  mTargetSplitPoint = boundedSplitPoint;
}

void SmoothedDynamicSplitAlgorithm::CancelReset()
{
  mJustReset = false;
}

bool SmoothedDynamicSplitAlgorithm::IsJustReset() const
{
  return mJustReset;
}

bool SmoothedDynamicSplitAlgorithm::HasHeldNotes() const
{
  return std::any_of(mHeldNotes.begin(), mHeldNotes.end(), [](bool held) { return held; });
}

float SmoothedDynamicSplitAlgorithm::SplitPoint() const
{
  return mSplitPoint;
}

std::array<float, kMidiNoteCount>& SmoothedDynamicSplitAlgorithm::GetActivity()
{
  return mActivity;
}

const std::array<float, kMidiNoteCount>& SmoothedDynamicSplitAlgorithm::GetActivity() const
{
  return mActivity;
}

float SmoothedDynamicSplitAlgorithm::ComputeCandidateSplit(const SplitParameters& parameters, bool fromLeft) const
{
  const int step = fromLeft ? 1 : -1;
  float weightedSum = 0.0f;
  float weightTotal = 0.0f;
  int borderKey = fromLeft ? static_cast<int>(kMidiNoteCount) : 0;

  for (int i = 0; i < static_cast<int>(kMidiNoteCount); ++i)
  {
    const int key = fromLeft ? i : static_cast<int>(kMidiNoteCount) - 1 - i;
    const float value = mActivity[static_cast<std::size_t>(key)];

    if (value != 0.0f)
    {
      weightedSum += value * key;
      weightTotal += value;

      if (value == 1.0f)
      {
        borderKey = key;
        break;
      }
    }
  }

  const int handRange = parameters.range + (fromLeft ? 1 : 0);

  if (weightTotal > parameters.threshold)
    return static_cast<float>(borderKey) + step * (handRange - std::abs((weightedSum / weightTotal) - borderKey));

  return static_cast<float>(borderKey + step * handRange);
}

HandAssignment SmoothedDynamicSplitAlgorithm::ProcessNoteOn(MidiNote note, const SplitParameters& parameters)
{
  const float leftSplit = ComputeCandidateSplit(parameters, true);
  const float rightSplit = ComputeCandidateSplit(parameters, false);
  const int noteNumber = static_cast<int>(note);
  float nextSplitPoint = mSplitPoint;
  bool doubleNote = false;

  if (noteNumber >= mSplitPoint)
    nextSplitPoint = rightSplit;
  else if (noteNumber < mSplitPoint)
    nextSplitPoint = leftSplit;

  if (!mJustReset)
  {
    if (rightSplit - leftSplit >= 0.0f)
    {
      nextSplitPoint = leftSplit + (rightSplit - leftSplit) / 2.0f;
    }
    else if (rightSplit - leftSplit > -parameters.range &&
             !mRightDynamicNotes.empty() &&
             !mLeftDynamicNotes.empty() &&
             noteNumber >= (*std::max_element(mRightDynamicNotes.begin(), mRightDynamicNotes.end()) - parameters.range) &&
             noteNumber <= (*std::min_element(mLeftDynamicNotes.begin(), mLeftDynamicNotes.end()) + parameters.range))
    {
      nextSplitPoint = static_cast<float>(noteNumber + 1);
      doubleNote = true;
    }
  }

  if (!mLeftDynamicNotes.empty())
    nextSplitPoint = std::max(nextSplitPoint, static_cast<float>(*std::max_element(mLeftDynamicNotes.begin(), mLeftDynamicNotes.end())));

  if (!mRightDynamicNotes.empty())
    nextSplitPoint = std::min(nextSplitPoint, static_cast<float>(*std::min_element(mRightDynamicNotes.begin(), mRightDynamicNotes.end())));

  if (nextSplitPoint < parameters.minimumNote)
    nextSplitPoint = static_cast<float>(parameters.minimumNote);
  else if (nextSplitPoint > parameters.maximumNote)
    nextSplitPoint = static_cast<float>(parameters.maximumNote);

  mTargetSplitPoint = nextSplitPoint;
  mJustReset = false;

  if (doubleNote)
    return HandAssignment::Both;

  if (noteNumber < mSplitPoint)
  {
    if (std::find(mLeftDynamicNotes.begin(), mLeftDynamicNotes.end(), note) == mLeftDynamicNotes.end())
      mLeftDynamicNotes.push_back(note);
    return HandAssignment::Left;
  }

  if (std::find(mRightDynamicNotes.begin(), mRightDynamicNotes.end(), note) == mRightDynamicNotes.end())
    mRightDynamicNotes.push_back(note);
  return HandAssignment::Right;
}

void SmoothedDynamicSplitAlgorithm::EvolveActivity(float smoothingP, const SplitParameters& parameters, int note)
{
  if (note >= 0)
    mActivity[static_cast<std::size_t>(note)] = 1.0f;

  for (std::size_t i = 0; i < kMidiNoteCount; ++i)
  {
    if (!mReleasedNotes[i])
      continue;

    const bool wasSilent = mActivity[i] <= 0.0f;
    mActivity[i] = Utils::Smooth(mActivity[i], 0.0f, smoothingP);

    if (mActivity[i] < parameters.threshold)
    {
      RemoveDynamicNote(mLeftDynamicNotes, static_cast<MidiNote>(i));
      RemoveDynamicNote(mRightDynamicNotes, static_cast<MidiNote>(i));
    }

    if (wasSilent)
      mReleasedNotes[i] = false;
  }
}

void SmoothedDynamicSplitAlgorithm::RemoveDynamicNote(std::vector<MidiNote>& notes, MidiNote note)
{
  notes.erase(std::remove(notes.begin(), notes.end(), note), notes.end());
}
}
