#include "SplitAlgorithm.h"

#include "Utils.h"

#include <algorithm>
#include <cmath>

namespace intellisplit
{
DynamicSplitAlgorithm::DynamicSplitAlgorithm()
{
  mLeftDynamicNotes.reserve(kMidiNoteCount);
  mRightDynamicNotes.reserve(kMidiNoteCount);
}

HandAssignment DynamicSplitAlgorithm::NoteOn(MidiNote note, const SplitParameters& parameters, float smoothingP)
{
  mHeldNotes[note] = true;
  mReleasedNotes[note] = false;
  EvolveActivity(smoothingP, parameters, note);
  return ProcessNoteOn(note, parameters);
}

void DynamicSplitAlgorithm::NoteOff(MidiNote note)
{
  mHeldNotes[note] = false;
  mReleasedNotes[note] = true;
}

void DynamicSplitAlgorithm::Evolve(float smoothingP, const SplitParameters& parameters)
{
  EvolveActivity(smoothingP, parameters);
}

void DynamicSplitAlgorithm::Reset(float splitPoint)
{
  mSplitPoint = splitPoint;
  mJustReset = true;
}

void DynamicSplitAlgorithm::SetSplitPointImmediately(float splitPoint)
{
  mSplitPoint = std::clamp(splitPoint, 0.0f, static_cast<float>(kMidiNoteCount - 1));
}

void DynamicSplitAlgorithm::CancelReset()
{
  mJustReset = false;
}

bool DynamicSplitAlgorithm::IsJustReset() const
{
  return mJustReset;
}

bool DynamicSplitAlgorithm::HasHeldNotes() const
{
  return std::any_of(mHeldNotes.begin(), mHeldNotes.end(), [](bool held) { return held; });
}

float DynamicSplitAlgorithm::SplitPoint() const
{
  return mSplitPoint;
}

std::array<float, kMidiNoteCount>& DynamicSplitAlgorithm::GetActivity()
{
  return mActivity;
}

const std::array<float, kMidiNoteCount>& DynamicSplitAlgorithm::GetActivity() const
{
  return mActivity;
}

float DynamicSplitAlgorithm::ComputeCandidateSplit(const SplitParameters& parameters, bool fromLeft) const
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
  {
    return static_cast<float>(borderKey) + step * (handRange - std::abs((weightedSum / weightTotal) - borderKey));
  }

  return static_cast<float>(borderKey + step * handRange);
}

HandAssignment DynamicSplitAlgorithm::ProcessNoteOn(MidiNote note, const SplitParameters& parameters)
{
  const float leftSplit = ComputeCandidateSplit(parameters, true);
  const float rightSplit = ComputeCandidateSplit(parameters, false);
  const int noteNumber = static_cast<int>(note);
  bool doubleNote = false;

  if (noteNumber >= mSplitPoint)
    mSplitPoint = rightSplit;
  else if (noteNumber < mSplitPoint)
    mSplitPoint = leftSplit;

  if (!mJustReset)
  {
    if (rightSplit - leftSplit >= 0.0f)
    {
      mSplitPoint = leftSplit + (rightSplit - leftSplit) / 2.0f;
    }
    else if (rightSplit - leftSplit > -parameters.range &&
             !mRightDynamicNotes.empty() &&
             !mLeftDynamicNotes.empty() &&
             noteNumber >= (*std::max_element(mRightDynamicNotes.begin(), mRightDynamicNotes.end()) - parameters.range) &&
             noteNumber <= (*std::min_element(mLeftDynamicNotes.begin(), mLeftDynamicNotes.end()) + parameters.range))
    {
      mSplitPoint = static_cast<float>(noteNumber + 1);
      doubleNote = true;
    }
  }

  if (!mLeftDynamicNotes.empty())
    mSplitPoint = std::max(mSplitPoint, static_cast<float>(*std::max_element(mLeftDynamicNotes.begin(), mLeftDynamicNotes.end())));

  if (!mRightDynamicNotes.empty())
    mSplitPoint = std::min(mSplitPoint, static_cast<float>(*std::min_element(mRightDynamicNotes.begin(), mRightDynamicNotes.end())));

  if (mSplitPoint < parameters.minimumNote)
    mSplitPoint = static_cast<float>(parameters.minimumNote);
  else if (mSplitPoint > parameters.maximumNote)
    mSplitPoint = static_cast<float>(parameters.maximumNote);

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

void DynamicSplitAlgorithm::EvolveActivity(float smoothingP, const SplitParameters& parameters, int note)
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

void DynamicSplitAlgorithm::RemoveDynamicNote(std::vector<MidiNote>& notes, MidiNote note)
{
  notes.erase(std::remove(notes.begin(), notes.end(), note), notes.end());
}

}
