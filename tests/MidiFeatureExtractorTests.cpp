#include "MidiFeatureExtractor.h"

#include <array>
#include <cassert>
#include <cmath>

namespace
{
constexpr std::size_t kActiveNoteOffset = 0;
constexpr std::size_t kRecentOnsetOffset = 128;
constexpr std::size_t kHeldDurationOffset = 256;
constexpr std::size_t kCurrentPitchIndex = 384;
constexpr std::size_t kVelocityIndex = 385;
constexpr std::size_t kSustainIndex = 386;
constexpr std::size_t kInterOnsetIndex = 387;
constexpr std::size_t kSequenceIntervalOffset = 388;
constexpr std::size_t kSequenceGapOffset = 396;

intellisplit::MidiTrainingEvent MakeEvent(
  intellisplit::MidiTrainingEventType type,
  std::uint64_t sampleTime,
  std::uint8_t channel,
  std::uint8_t data1,
  std::uint8_t data2)
{
  intellisplit::MidiTrainingEvent event;
  event.type = type;
  event.sampleTime = sampleTime;
  event.channel = channel;
  event.data1 = data1;
  event.data2 = data2;
  return event;
}

bool Near(float actual, float expected)
{
  return std::fabs(actual - expected) < 0.0001f;
}
}

int main()
{
  using namespace intellisplit;

  MidiFeatureExtractor extractor(1000.0);
  MidiFeatureVector features{};
  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 0, 0, 60, 127), features));
  assert(Near(features[kActiveNoteOffset + 60], 0.25f));
  assert(Near(features[kRecentOnsetOffset + 60], 0.25f));
  assert(Near(features[kHeldDurationOffset + 60], 0.0f));
  assert(Near(features[kCurrentPitchIndex], 60.0f / 127.0f));
  assert(Near(features[kVelocityIndex], 1.0f));
  assert(Near(features[kSustainIndex], 0.0f));
  assert(Near(features[kInterOnsetIndex], 0.0f));

  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 250, 0, 64, 64), features));
  assert(Near(features[kActiveNoteOffset + 60], 0.25f));
  assert(Near(features[kActiveNoteOffset + 64], 0.25f));
  assert(Near(features[kHeldDurationOffset + 60], 0.125f));
  assert(Near(features[kRecentOnsetOffset + 60], 0.25f));
  assert(Near(features[kInterOnsetIndex], 0.25f));
  assert(Near(features[kSequenceIntervalOffset + 7], -4.0f / 24.0f));
  assert(Near(features[kSequenceGapOffset + 7], 0.25f));

  assert(!extractor.Process(MakeEvent(MidiTrainingEventType::Sustain, 300, 0, 64, 127), features));
  assert(!extractor.Process(MakeEvent(MidiTrainingEventType::NoteOff, 400, 0, 60, 0), features));
  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 500, 0, 67, 80), features));
  assert(Near(features[kActiveNoteOffset + 60], 0.25f));
  assert(Near(features[kSustainIndex], 1.0f));

  assert(!extractor.Process(MakeEvent(MidiTrainingEventType::Sustain, 600, 0, 64, 0), features));
  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 700, 0, 69, 100), features));
  assert(Near(features[kActiveNoteOffset + 60], 0.0f));
  assert(Near(features[kSustainIndex], 0.0f));
  assert(Near(features[kInterOnsetIndex], 0.2f));

  extractor.Reset(1000.0);
  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 0, 0, 60, 100), features));
  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 100, 0, 60, 100), features));
  assert(Near(features[kActiveNoteOffset + 60], 0.5f));
  assert(!extractor.Process(MakeEvent(MidiTrainingEventType::NoteOff, 150, 0, 60, 0), features));
  assert(extractor.Process(MakeEvent(MidiTrainingEventType::NoteOn, 200, 0, 61, 100), features));
  assert(Near(features[kActiveNoteOffset + 60], 0.25f));
  assert(Near(features[kSequenceIntervalOffset + 6], -1.0f / 24.0f));
  assert(Near(features[kSequenceIntervalOffset + 7], -1.0f / 24.0f));

  MidiFeatureExtractor referenceExtractor(1000.0);
  MidiFeatureExtractor transposedExtractor(1000.0);
  MidiFeatureVector referenceFeatures{};
  MidiFeatureVector transposedFeatures{};
  const std::array<std::uint8_t, 3> referenceNotes{60, 64, 61};
  const std::array<std::uint8_t, 3> transposedNotes{72, 76, 73};
  for (std::size_t index = 0; index < referenceNotes.size(); ++index)
  {
    const std::uint64_t sampleTime = index * 100;
    assert(referenceExtractor.Process(
      MakeEvent(MidiTrainingEventType::NoteOn, sampleTime, 0, referenceNotes[index], 100),
      referenceFeatures));
    assert(transposedExtractor.Process(
      MakeEvent(MidiTrainingEventType::NoteOn, sampleTime, 0, transposedNotes[index], 100),
      transposedFeatures));
  }
  for (std::size_t index = 0; index < kMidiSequenceHistoryLength; ++index)
  {
    assert(Near(referenceFeatures[kSequenceIntervalOffset + index],
      transposedFeatures[kSequenceIntervalOffset + index]));
    assert(Near(referenceFeatures[kSequenceGapOffset + index],
      transposedFeatures[kSequenceGapOffset + index]));
  }

  MidiTrainingEvent invalid = MakeEvent(MidiTrainingEventType::NoteOn, 300, 16, 62, 100);
  assert(!extractor.Process(invalid, features));
  invalid.channel = 0;
  invalid.data1 = 128;
  assert(!extractor.Process(invalid, features));
}
