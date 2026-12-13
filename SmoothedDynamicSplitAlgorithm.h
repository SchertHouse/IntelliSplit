#pragma once

#include "SplitAlgorithm.h"

#include <array>
#include <vector>

namespace intellisplit
{
class SmoothedDynamicSplitAlgorithm final : public ISplitAlgorithm
{
public:
  SmoothedDynamicSplitAlgorithm();

  HandAssignment NoteOn(MidiNote note, const SplitParameters& parameters, float smoothingP) override;
  void NoteOff(MidiNote note) override;
  void Evolve(float smoothingP, const SplitParameters& parameters) override;
  void Reset(float splitPoint) override;
  void SetSplitPointImmediately(float splitPoint) override;
  void CancelReset() override;
  bool IsJustReset() const override;
  bool HasHeldNotes() const override;
  float SplitPoint() const override;
  std::array<float, kMidiNoteCount>& GetActivity() override;
  const std::array<float, kMidiNoteCount>& GetActivity() const override;

private:
  static constexpr float kMaxSplitPointStep = 0.5f;

  float ComputeCandidateSplit(const SplitParameters& parameters, bool fromLeft) const;
  HandAssignment ProcessNoteOn(MidiNote note, const SplitParameters& parameters);
  void EvolveActivity(float smoothingP, const SplitParameters& parameters, int note = -1);
  void RemoveDynamicNote(std::vector<MidiNote>& notes, MidiNote note);

  std::array<float, kMidiNoteCount> mActivity{};
  std::array<bool, kMidiNoteCount> mHeldNotes{};
  std::array<bool, kMidiNoteCount> mReleasedNotes{};
  std::vector<MidiNote> mLeftDynamicNotes;
  std::vector<MidiNote> mRightDynamicNotes;
  float mSplitPoint = 0.0f;
  float mTargetSplitPoint = 0.0f;
  bool mJustReset = false;
};
}
