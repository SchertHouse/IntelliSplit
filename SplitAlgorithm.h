#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace intellisplit
{
constexpr std::size_t kMidiNoteCount = 128;
using MidiNote = std::uint8_t;

struct SplitParameters
{
  int range = 0;
  int minimumNote = 0;
  int maximumNote = static_cast<int>(kMidiNoteCount) - 1;
};

enum class HandAssignment
{
  Left,
  Both,
  Right
};

class ISplitAlgorithm
{
public:
  virtual ~ISplitAlgorithm() = default;

  virtual HandAssignment NoteOn(MidiNote note, const SplitParameters& parameters, float smoothingP) = 0;
  virtual void NoteOff(MidiNote note) = 0;
  virtual void Evolve(float smoothingP) = 0;
  virtual void Reset(float splitPoint) = 0;
  virtual void CancelReset() = 0;
  virtual bool IsJustReset() const = 0;
  virtual bool HasHeldNotes() const = 0;
  virtual float SplitPoint() const = 0;
  virtual std::array<float, kMidiNoteCount>& GetActivity() = 0;
  virtual const std::array<float, kMidiNoteCount>& GetActivity() const = 0;
};

class DynamicSplitAlgorithm final : public ISplitAlgorithm
{
public:
  HandAssignment NoteOn(MidiNote note, const SplitParameters& parameters, float smoothingP) override;
  void NoteOff(MidiNote note) override;
  void Evolve(float smoothingP) override;
  void Reset(float splitPoint) override;
  void CancelReset() override;
  bool IsJustReset() const override;
  bool HasHeldNotes() const override;
  float SplitPoint() const override;
  std::array<float, kMidiNoteCount>& GetActivity() override;
  const std::array<float, kMidiNoteCount>& GetActivity() const override;

private:
  float ComputeCandidateSplit(int range, bool fromLeft) const;
  HandAssignment ProcessNoteOn(MidiNote note, const SplitParameters& parameters);
  void EvolveActivity(float smoothingP, int note = -1);
  void RemoveDynamicNote(std::vector<MidiNote>& notes, MidiNote note);

  std::array<float, kMidiNoteCount> mActivity{};
  std::array<bool, kMidiNoteCount> mHeldNotes{};
  std::array<bool, kMidiNoteCount> mReleasedNotes{};
  std::vector<MidiNote> mLeftDynamicNotes;
  std::vector<MidiNote> mRightDynamicNotes;
  float mSplitPoint = 0.0f;
  bool mJustReset = false;
};
}
