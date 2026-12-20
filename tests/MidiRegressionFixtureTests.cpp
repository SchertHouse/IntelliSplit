#include "MidiTrainingCapture.h"
#include "MidiTrainingDatasetWorker.h"
#include "NeuralInferenceWorker.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace
{
struct FixtureEvent
{
  std::uint64_t tick = 0;
  std::uint8_t channel = 0;
  std::uint8_t pitch = 0;
  std::uint8_t velocity = 0;
  bool noteOn = false;
};

bool ReadVariableLength(
  const std::vector<std::uint8_t>& bytes,
  std::size_t& offset,
  std::size_t limit,
  std::uint32_t& value)
{
  value = 0;
  for (int count = 0; count < 4; ++count)
  {
    if (offset >= limit)
      return false;
    const std::uint8_t byte = bytes[offset++];
    value = (value << 7) | (byte & 0x7fu);
    if ((byte & 0x80u) == 0)
      return true;
  }
  return false;
}

bool ReadMidiFixture(const std::filesystem::path& path, std::vector<FixtureEvent>& events)
{
  std::ifstream input(path, std::ios::binary);
  if (!input)
    return false;
  const std::vector<std::uint8_t> bytes(
    (std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
  if (bytes.size() < 14 || std::string(bytes.begin(), bytes.begin() + 4) != "MThd")
    return false;

  const auto readBigEndian = [&bytes](std::size_t offset, std::size_t size) {
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < size; ++index)
      value = (value << 8) | bytes[offset + index];
    return value;
  };
  const std::uint32_t headerSize = readBigEndian(4, 4);
  if (headerSize < 6 || 8u + headerSize > bytes.size())
    return false;
  const std::uint16_t format = static_cast<std::uint16_t>(readBigEndian(8, 2));
  const std::uint16_t trackCount = static_cast<std::uint16_t>(readBigEndian(10, 2));
  const std::uint16_t division = static_cast<std::uint16_t>(readBigEndian(12, 2));
  if (format > 1 || trackCount == 0 || division == 0 || (division & 0x8000u) != 0)
    return false;

  std::size_t chunkOffset = 8 + headerSize;
  for (std::uint16_t track = 0; track < trackCount; ++track)
  {
    if (chunkOffset + 8 > bytes.size() ||
        std::string(bytes.begin() + chunkOffset, bytes.begin() + chunkOffset + 4) != "MTrk")
      return false;
    const std::uint32_t trackSize = readBigEndian(chunkOffset + 4, 4);
    std::size_t offset = chunkOffset + 8;
    const std::size_t trackEnd = offset + trackSize;
    if (trackEnd > bytes.size())
      return false;

    std::uint64_t tick = 0;
    std::uint8_t runningStatus = 0;
    while (offset < trackEnd)
    {
      std::uint32_t delta = 0;
      if (!ReadVariableLength(bytes, offset, trackEnd, delta))
        return false;
      tick += delta;
      if (offset >= trackEnd)
        return false;

      const std::uint8_t first = bytes[offset];
      const bool hasFirstDataByte = first < 0x80u;
      std::uint8_t status = first;
      if (hasFirstDataByte)
      {
        if (runningStatus < 0x80u || runningStatus >= 0xf0u)
          return false;
        status = runningStatus;
      }
      else
      {
        ++offset;
        if (status < 0xf0u)
          runningStatus = status;
        else
          runningStatus = 0;
      }

      if (status == 0xffu)
      {
        if (offset >= trackEnd)
          return false;
        ++offset;
        std::uint32_t metaSize = 0;
        if (!ReadVariableLength(bytes, offset, trackEnd, metaSize) ||
            metaSize > trackEnd - offset)
          return false;
        offset += metaSize;
      }
      else if (status == 0xf0u || status == 0xf7u)
      {
        std::uint32_t sysexSize = 0;
        if (!ReadVariableLength(bytes, offset, trackEnd, sysexSize) ||
            sysexSize > trackEnd - offset)
          return false;
        offset += sysexSize;
      }
      else if (status < 0xf0u)
      {
        const std::uint8_t messageType = status & 0xf0u;
        const std::size_t dataSize =
          messageType == 0xc0u || messageType == 0xd0u ? 1u : 2u;
        std::uint8_t data1 = 0;
        std::uint8_t data2 = 0;
        if (hasFirstDataByte)
        {
          data1 = first;
          if (dataSize == 2)
          {
            if (offset >= trackEnd)
              return false;
            data2 = bytes[offset++];
          }
        }
        else
        {
          if (dataSize > trackEnd - offset)
            return false;
          data1 = bytes[offset++];
          if (dataSize == 2)
            data2 = bytes[offset++];
        }

        if (messageType == 0x80u || messageType == 0x90u)
        {
          const bool noteOn = messageType == 0x90u && data2 > 0;
          events.push_back({
            tick, static_cast<std::uint8_t>(status & 0x0fu),
            data1, data2, noteOn});
        }
      }
      else
      {
        return false;
      }
    }
    chunkOffset = trackEnd;
  }

  if (chunkOffset != bytes.size())
    return false;
  std::stable_sort(events.begin(), events.end(),
    [](const FixtureEvent& left, const FixtureEvent& right) {
      return left.tick < right.tick;
    });
  return !events.empty();
}

std::size_t CountNoteOns(const std::vector<FixtureEvent>& events)
{
  return static_cast<std::size_t>(std::count_if(
    events.begin(), events.end(), [](const FixtureEvent& event) {
      return event.noteOn;
    }));
}

struct FixtureMatchMetrics
{
  std::size_t classified = 0;
  std::size_t correct = 0;
  std::size_t notes = 0;
  std::size_t cursor = 0;
  std::size_t targetNotes = 0;
};

FixtureMatchMetrics MatchFixture(
    intellisplit::NeuralSequenceMatcher& matcher,
    const std::vector<FixtureEvent>& events,
    const std::vector<intellisplit::TrainingHand>& expectedHands)
{
  FixtureMatchMetrics metrics;
  const std::uint64_t firstTick = events.front().tick;
  for (const FixtureEvent& source : events)
  {
    intellisplit::MidiTrainingEvent event;
    event.sampleTime = source.tick - firstTick;
    event.sampleRate = 480.0;
    event.channel = source.channel;
    event.data1 = source.pitch;
    event.data2 = source.velocity;
    event.type = source.noteOn
      ? intellisplit::MidiTrainingEventType::NoteOn
      : intellisplit::MidiTrainingEventType::NoteOff;
    matcher.ObserveEvent(event);
    if (!source.noteOn)
      continue;

    intellisplit::TrainingHand hand = intellisplit::TrainingHand::Right;
    float splitPoint = 0.0f;
    bool hasTrajectory = false;
    if (matcher.Match(event, hand, splitPoint, hasTrajectory))
    {
      ++metrics.classified;
      if (metrics.notes < expectedHands.size() &&
          hand == expectedHands[metrics.notes])
        ++metrics.correct;
    }
    ++metrics.notes;
  }
  metrics.cursor = matcher.TargetCursor();
  metrics.targetNotes = matcher.TargetNoteCount();
  return metrics;
}

void CaptureFixture(
  intellisplit::MidiTrainingCapture& capture,
  intellisplit::TrainingHand hand,
  const std::vector<FixtureEvent>& events)
{
  assert(capture.Begin(hand));
  for (const FixtureEvent& source : events)
  {
    intellisplit::MidiTrainingEvent event;
    event.sampleTime = source.tick;
    event.sampleRate = 480.0;
    event.channel = source.channel;
    event.data1 = source.pitch;
    event.data2 = source.velocity;
    event.type = source.noteOn
      ? intellisplit::MidiTrainingEventType::NoteOn
      : intellisplit::MidiTrainingEventType::NoteOff;
    assert(capture.TryCapture(event));
  }
  capture.Stop();
}

bool TrainFromFixtures(
  const std::vector<FixtureEvent>& left,
  const std::vector<FixtureEvent>& right,
  const std::vector<FixtureEvent>& full,
  std::vector<std::uint8_t>& modelBytes)
{
  using namespace intellisplit;
  MidiTrainingCapture capture;
  MidiTrainingDatasetWorker worker(capture);
  CaptureFixture(capture, TrainingHand::Left, left);
  CaptureFixture(capture, TrainingHand::Right, right);
  CaptureFixture(capture, TrainingHand::Full, full);
  const std::size_t expectedExamples = CountNoteOns(left) + CountNoteOns(right);
  for (int attempt = 0; attempt < 500 &&
       worker.ExampleCount() < expectedExamples; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(worker.ExampleCount() == expectedExamples);

  std::string error;
  assert(worker.RequestTraining(error));
  DatasetTrainingMetrics metrics;
  bool succeeded = false;
  for (int attempt = 0; attempt < 2500; ++attempt)
  {
    if (worker.TakeTrainingResult(modelBytes, metrics, succeeded, error))
      return succeeded && error.empty();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}

void CheckTrainingCombinationMatrix(
    const std::filesystem::path& fixtureDirectory)
{
  using namespace intellisplit;
  constexpr std::size_t kTakeCount = 4;
  std::array<std::vector<FixtureEvent>, kTakeCount> leftTakes;
  std::array<std::vector<FixtureEvent>, kTakeCount> rightTakes;
  std::vector<FixtureEvent> trainingFull;
  std::vector<FixtureEvent> playbackFull;
  std::vector<FixtureEvent> oracleLeft;
  std::vector<FixtureEvent> oracleRight;
  for (std::size_t take = 0; take < kTakeCount; ++take)
  {
    const std::string takeNumber = std::to_string(take + 1);
    assert(ReadMidiFixture(
      fixtureDirectory / ("Chorinho_LEFT_" + takeNumber + ".mid"),
      leftTakes[take]));
    assert(ReadMidiFixture(
      fixtureDirectory / ("Chorinho_RIGHT_" + takeNumber + ".mid"),
      rightTakes[take]));
  }
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_FULL_2.mid", trainingFull));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_FULL_3.mid", playbackFull));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_LEFT_3.mid", oracleLeft));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_RIGHT_3.mid", oracleRight));

  std::vector<std::uint8_t> oracleModelBytes;
  assert(TrainFromFixtures(
    oracleLeft, oracleRight, playbackFull, oracleModelBytes));
  NeuralSequenceModel oracleModel;
  std::string error;
  assert(DeserializeNeuralSequenceModel(
    oracleModelBytes.data(), oracleModelBytes.size(), oracleModel, error));
  assert(oracleModel.targetNotes.size() == CountNoteOns(playbackFull));
  std::vector<TrainingHand> expectedHands;
  expectedHands.reserve(oracleModel.targetNotes.size());
  for (const NeuralSequenceNote& note : oracleModel.targetNotes)
    expectedHands.push_back(note.hand);

  std::array<FixtureMatchMetrics, 2> aggregateMetrics{};
  for (std::size_t leftIndex = 0; leftIndex < kTakeCount; ++leftIndex)
  {
    for (std::size_t rightIndex = 0; rightIndex < kTakeCount; ++rightIndex)
    {
      std::vector<std::uint8_t> modelBytes;
      assert(TrainFromFixtures(
        leftTakes[leftIndex], rightTakes[rightIndex], trainingFull, modelBytes));

      NeuralSequenceModel model;
      assert(DeserializeNeuralSequenceModel(
        modelBytes.data(), modelBytes.size(), model, error));
      assert(model.targetNotes.size() == CountNoteOns(trainingFull));
      std::vector<TrainingHand> trainedHands;
      trainedHands.reserve(model.targetNotes.size());
      for (const NeuralSequenceNote& note : model.targetNotes)
        trainedHands.push_back(note.hand);

      NeuralSequenceMatcher exactMatcher;
      assert(exactMatcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
      exactMatcher.SetGlobalSearchEnabled(false);
      exactMatcher.SetResyncMilliseconds(3600000.0);
      const FixtureMatchMetrics exactMetrics =
        MatchFixture(exactMatcher, trainingFull, trainedHands);
      assert(exactMetrics.notes == CountNoteOns(trainingFull));
      assert(exactMetrics.classified * 100 >= exactMetrics.notes * 95);
      assert(exactMetrics.correct * 100 >= exactMetrics.classified * 95);
      assert(exactMetrics.cursor * 100 >= exactMetrics.targetNotes * 95);

      for (const bool globalSearchEnabled : {false, true})
      {
        NeuralSequenceMatcher matcher;
        assert(matcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
        matcher.SetGlobalSearchEnabled(globalSearchEnabled);
        matcher.SetResyncMilliseconds(3600000.0);
        const FixtureMatchMetrics metrics =
          MatchFixture(matcher, playbackFull, expectedHands);
        assert(metrics.notes == CountNoteOns(playbackFull));

        const std::size_t globalIndex = globalSearchEnabled ? 1u : 0u;
        FixtureMatchMetrics& aggregate = aggregateMetrics[globalIndex];
        aggregate.classified += metrics.classified;
        aggregate.correct += metrics.correct;
        aggregate.notes += metrics.notes;
        aggregate.cursor += metrics.cursor;
        aggregate.targetNotes += metrics.targetNotes;
        assert(metrics.classified * 100 >= metrics.notes *
          (globalSearchEnabled ? 75u : 45u));
        assert(metrics.classified == 0 || metrics.correct * 100 >=
          metrics.classified * (globalSearchEnabled ? 92u : 85u));
        assert(metrics.cursor * 100 >= metrics.targetNotes *
          (globalSearchEnabled ? 95u : 35u));

        std::fprintf(stderr,
          "FULL_3 trained LEFT_%zu RIGHT_%zu FULL_2 GLOBAL_%s: "
          "classified %zu/%zu, agreement %zu/%zu, cursor %zu/%zu\n",
          leftIndex + 1, rightIndex + 1,
          globalSearchEnabled ? "ON" : "OFF",
          metrics.classified, metrics.notes,
          metrics.correct, metrics.classified,
          metrics.cursor, metrics.targetNotes);
      }
    }
  }
  for (const bool globalSearchEnabled : {false, true})
  {
    const std::size_t globalIndex = globalSearchEnabled ? 1u : 0u;
    const FixtureMatchMetrics& aggregate = aggregateMetrics[globalIndex];
    std::fprintf(stderr,
      "16-combination aggregate GLOBAL_%s: classified %zu/%zu, "
      "agreement %zu/%zu, cursor %zu/%zu\n",
      globalSearchEnabled ? "ON" : "OFF",
      aggregate.classified, aggregate.notes,
      aggregate.correct, aggregate.classified,
      aggregate.cursor, aggregate.targetNotes);
  }
}

void CheckSingleHandPlayback(
    const std::filesystem::path& fixtureDirectory)
{
  using namespace intellisplit;
  std::vector<FixtureEvent> left;
  std::vector<FixtureEvent> right;
  std::vector<FixtureEvent> full;
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_LEFT_1.mid", left));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_RIGHT_1.mid", right));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_FULL_1.mid", full));

  std::vector<std::uint8_t> modelBytes;
  assert(TrainFromFixtures(left, right, full, modelBytes));

  std::vector<TrainingHand> expectedHands(CountNoteOns(left), TrainingHand::Left);
  std::array<FixtureMatchMetrics, 2> metricsBySearch{};
  for (const bool globalSearchEnabled : {false, true})
  {
    NeuralSequenceMatcher matcher;
    std::string error;
    assert(matcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
    matcher.SetGlobalSearchEnabled(globalSearchEnabled);
    matcher.SetResyncMilliseconds(3600000.0);
    const FixtureMatchMetrics metrics = MatchFixture(matcher, left, expectedHands);
    std::fprintf(stderr,
      "LEFT_1 trained LEFT_1 RIGHT_1 FULL_1 GLOBAL_%s: "
      "classified %zu/%zu, agreement %zu/%zu\n",
      globalSearchEnabled ? "ON" : "OFF",
      metrics.classified, metrics.notes,
      metrics.correct, metrics.classified);
    assert(metrics.notes == CountNoteOns(left));
    metricsBySearch[globalSearchEnabled ? 1u : 0u] = metrics;
  }

  for (const FixtureMatchMetrics& metrics : metricsBySearch)
  {
    assert(metrics.classified * 100 >= metrics.notes * 90);
    assert(metrics.correct * 100 >= metrics.classified * 90);
  }

  expectedHands.assign(CountNoteOns(right), TrainingHand::Right);
  for (const bool globalSearchEnabled : {false, true})
  {
    NeuralSequenceMatcher matcher;
    std::string error;
    assert(matcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
    matcher.SetGlobalSearchEnabled(globalSearchEnabled);
    matcher.SetResyncMilliseconds(3600000.0);
    const FixtureMatchMetrics metrics = MatchFixture(matcher, right, expectedHands);
    std::fprintf(stderr,
      "RIGHT_1 trained LEFT_1 RIGHT_1 FULL_1 GLOBAL_%s: "
      "classified %zu/%zu, agreement %zu/%zu\n",
      globalSearchEnabled ? "ON" : "OFF",
      metrics.classified, metrics.notes,
      metrics.correct, metrics.classified);
    assert(metrics.classified * 100 >= metrics.notes * 60);
    assert(metrics.correct * 100 >= metrics.classified * 95);
  }
}
}

int main()
{
  using namespace intellisplit;
  const std::filesystem::path fixtureDirectory =
    std::filesystem::path("tests") / "fixtures" / "midi";
  CheckSingleHandPlayback(fixtureDirectory);
  std::vector<FixtureEvent> left;
  std::vector<FixtureEvent> right;
  std::vector<FixtureEvent> trainingFull;
  std::vector<FixtureEvent> playbackFull;
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_LEFT_1.mid", left));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_RIGHT_2.mid", right));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_FULL_3.mid", trainingFull));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_FULL_4.mid", playbackFull));

  std::vector<std::uint8_t> modelBytes;
  assert(TrainFromFixtures(left, right, trainingFull, modelBytes));

  NeuralSequenceMatcher matcher;
  std::string error;
  assert(matcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
  matcher.SetGlobalSearchEnabled(false);
  matcher.SetResyncMilliseconds(3600000.0);
  NeuralSequenceModel trainedModel;
  assert(DeserializeNeuralSequenceModel(
    modelBytes.data(), modelBytes.size(), trainedModel, error));
  assert(trainedModel.targetNotes.size() == CountNoteOns(trainingFull));
  std::vector<TrainingHand> trainedHands;
  trainedHands.reserve(trainedModel.targetNotes.size());
  for (const NeuralSequenceNote& note : trainedModel.targetNotes)
    trainedHands.push_back(note.hand);

  NeuralSequenceMatcher exactMatcher;
  assert(exactMatcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
  exactMatcher.SetGlobalSearchEnabled(false);
  exactMatcher.SetResyncMilliseconds(3600000.0);
  const FixtureMatchMetrics exactMetrics =
    MatchFixture(exactMatcher, trainingFull, trainedHands);
  std::fprintf(stderr, "FULL_3 classified %zu/%zu, agreement %zu/%zu, cursor %zu/%zu\n",
    exactMetrics.classified, exactMetrics.notes,
    exactMetrics.correct, exactMetrics.classified,
    exactMatcher.TargetCursor(), exactMatcher.TargetNoteCount());
  assert(exactMetrics.notes == CountNoteOns(trainingFull));
  assert(exactMetrics.classified * 100 >= exactMetrics.notes * 95);
  assert(exactMetrics.correct * 100 >= exactMetrics.classified * 95);

  std::vector<FixtureEvent> oracleLeft;
  std::vector<FixtureEvent> oracleRight;
  std::vector<std::uint8_t> oracleModelBytes;
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_LEFT_4.mid", oracleLeft));
  assert(ReadMidiFixture(fixtureDirectory / "Chorinho_RIGHT_4.mid", oracleRight));
  assert(TrainFromFixtures(oracleLeft, oracleRight, playbackFull, oracleModelBytes));
  NeuralSequenceModel oracleModel;
  assert(DeserializeNeuralSequenceModel(
    oracleModelBytes.data(), oracleModelBytes.size(), oracleModel, error));
  assert(oracleModel.targetNotes.size() == CountNoteOns(playbackFull));
  std::vector<TrainingHand> oracleHands;
  oracleHands.reserve(oracleModel.targetNotes.size());
  for (const NeuralSequenceNote& note : oracleModel.targetNotes)
    oracleHands.push_back(note.hand);
  const FixtureMatchMetrics playbackMetrics =
    MatchFixture(matcher, playbackFull, oracleHands);

  std::fprintf(stderr, "FULL_4 classified %zu/%zu, agreement %zu/%zu; cursor %zu/%zu\n",
    playbackMetrics.classified, playbackMetrics.notes,
    playbackMetrics.correct, playbackMetrics.classified,
    matcher.TargetCursor(), matcher.TargetNoteCount());
  assert(playbackMetrics.classified * 100 >= CountNoteOns(playbackFull) * 65);
  assert(matcher.TargetCursor() * 100 >= matcher.TargetNoteCount() * 80);
  assert(playbackMetrics.classified == 0 ||
    playbackMetrics.correct * 100 >= playbackMetrics.classified * 75);

  NeuralSequenceMatcher globalMatcher;
  assert(globalMatcher.LoadModel(modelBytes.data(), modelBytes.size(), error));
  globalMatcher.SetGlobalSearchEnabled(true);
  globalMatcher.SetResyncMilliseconds(3600000.0);
  const FixtureMatchMetrics globalPlaybackMetrics =
    MatchFixture(globalMatcher, playbackFull, oracleHands);
  std::fprintf(stderr, "FULL_4 + GLOBAL classified %zu/%zu, agreement %zu/%zu; cursor %zu/%zu\n",
    globalPlaybackMetrics.classified, globalPlaybackMetrics.notes,
    globalPlaybackMetrics.correct, globalPlaybackMetrics.classified,
    globalMatcher.TargetCursor(), globalMatcher.TargetNoteCount());
  assert(globalPlaybackMetrics.classified * 100 >= CountNoteOns(playbackFull) * 75);
  assert(globalMatcher.TargetCursor() * 100 >= globalMatcher.TargetNoteCount() * 95);
  assert(globalPlaybackMetrics.classified == 0 ||
    globalPlaybackMetrics.correct * 100 >= globalPlaybackMetrics.classified * 90);

  CheckTrainingCombinationMatrix(fixtureDirectory);
}
