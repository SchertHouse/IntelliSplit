#include "NeuralInferenceWorker.h"
#include "config.h"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

int main()
{
  using namespace intellisplit;

  {
    NeuralInferenceWorker workerWithoutThread(false);
    MidiTrainingEvent unavailableEvent;
    std::vector<std::uint8_t> modelBytes{1};
    assert(!workerWithoutThread.WorkerAvailable());
    assert(!workerWithoutThread.RequestModelLoad(std::move(modelBytes)));
    assert(workerWithoutThread.ModelStatus() == NeuralModelStatus::Failed);
    assert(!workerWithoutThread.ModelError().empty());
    assert(!workerWithoutThread.SubmitEvent(unavailableEvent, 1));
    workerWithoutThread.RequestModelClear();
    assert(workerWithoutThread.ModelStatus() == NeuralModelStatus::Empty);
  }

  auto worker = std::make_unique<NeuralInferenceWorker>();
  MidiTrainingEvent event;
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleRate = 1000.0;
  event.sessionId = 7;
  event.sampleTime = 125;
  event.channel = 0;
  event.data1 = 60;
  event.data2 = 100;
  assert(worker->SubmitEvent(event, 42));

  NeuralInferenceResult result;
  bool receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker->TryPopResult(result))
    {
      receivedResult = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }

  assert(receivedResult);
  assert(result.requestId == 42);
  assert(!result.inferenceCompleted);
  assert(!result.classified);
  assert(worker->ModelStatus() == NeuralModelStatus::Empty);

  NeuralSequenceModel sequenceModel;
  sequenceModel.targetNotes.push_back({
    125, 0, 0, 60, 100, TrainingHand::Left});
  std::vector<std::uint8_t> sequenceModelBytes;
  assert(SerializeNeuralSequenceModel(sequenceModel, sequenceModelBytes));
  assert(worker->RequestModelLoad(std::move(sequenceModelBytes)));
  for (int attempt = 0; attempt < 100 && worker->ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(worker->ModelStatus() == NeuralModelStatus::Ready);
  assert(worker->SubmitEvent(event, 43));

  receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker->TryPopResult(result))
    {
      receivedResult = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  assert(receivedResult);
  assert(result.requestId == 43);
  assert(result.inferenceCompleted);
  assert(result.classified);
  assert(result.hand == TrainingHand::Left);
#if INTELLISPLIT_NEURAL_PROGRESS_LOG_ENABLED
  for (int attempt = 0; attempt < 100 &&
       !worker->ProgressLogReady() && !worker->ProgressLogFailed(); ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(worker->ProgressLogReady());
  assert(!worker->ProgressLogPath().empty());
  assert(worker->ProgressLogError().empty());
#endif

  event.data1 = 61;
  assert(worker->SubmitEvent(event, 44));

  receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker->TryPopResult(result))
    {
      receivedResult = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  assert(receivedResult);
  assert(result.requestId == 44);
  assert(!result.inferenceCompleted);
  assert(!result.classified);

  worker->SetResyncMilliseconds(1000.0);
  event.sampleTime += 3 * 48000;
  event.data1 = 60;
  assert(worker->SubmitEvent(event, 45));
  receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker->TryPopResult(result))
    {
      receivedResult = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  assert(receivedResult);
  assert(result.requestId == 45);
  assert(result.inferenceCompleted);
  assert(result.classified);
  assert(result.hand == TrainingHand::Left);

  auto restartWorker = std::make_unique<NeuralInferenceWorker>();
  NeuralSequenceModel restartModel;
  for (int index = 0; index < 32; ++index)
  {
    restartModel.targetNotes.push_back({
      static_cast<std::uint64_t>(index * 100), 0, 0,
      static_cast<std::uint8_t>(60 + index), 80,
      index >= 8 ? TrainingHand::Right : TrainingHand::Left});
  }
  std::vector<std::uint8_t> restartModelBytes;
  assert(SerializeNeuralSequenceModel(restartModel, restartModelBytes));
  assert(restartWorker->RequestModelLoad(std::move(restartModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       restartWorker->ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(restartWorker->ModelStatus() == NeuralModelStatus::Ready);

  MidiTrainingEvent restartEvent;
  restartEvent.type = MidiTrainingEventType::NoteOn;
  restartEvent.sampleRate = 1000.0;
  restartEvent.sessionId = 8;
  restartEvent.channel = 0;
  restartEvent.data2 = 80;
  std::uint64_t liveSampleTime = 0;
  for (int index = 0; index < 32; ++index)
  {
    restartEvent.sampleTime = liveSampleTime;
    restartEvent.data1 = static_cast<std::uint8_t>(60 + index);
    assert(restartWorker->SubmitEvent(restartEvent, static_cast<std::uint32_t>(index + 100)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (restartWorker->TryPopResult(result))
      {
        receivedResult = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    assert(receivedResult);
    assert(result.inferenceCompleted);
    assert(result.classified);
    liveSampleTime += static_cast<std::uint64_t>(70 + index * 2);
  }

  for (int index = 8; index < 16; ++index)
  {
    restartEvent.sampleTime = static_cast<std::uint64_t>(100000 + index * 120);
    restartEvent.data1 = static_cast<std::uint8_t>(60 + index);
    const std::uint32_t requestId = static_cast<std::uint32_t>(200 + index);
    assert(restartWorker->SubmitEvent(restartEvent, requestId));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (restartWorker->TryPopResult(result))
      {
        receivedResult = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    assert(receivedResult);
    if (index == 15)
    {
      assert(result.requestId == requestId);
      assert(result.inferenceCompleted);
      assert(result.classified);
      assert(result.hand == TrainingHand::Right);
    }
  }

  auto tempoWorker = std::make_unique<NeuralInferenceWorker>();
  NeuralSequenceModel tempoModel;
  std::uint64_t targetSampleTime = 0;
  const std::uint8_t repeatedPhrase[] = {60, 62, 64, 65};
  for (int index = 0; index < 24; ++index)
  {
    if (index > 0)
    {
      const std::uint64_t interval =
        index >= 9 && index <= 15
          ? static_cast<std::uint64_t>(index + 86)
          : 100u;
      targetSampleTime += interval;
    }
    const std::uint8_t pitch = index < 8
      ? static_cast<std::uint8_t>(40 + index)
      : repeatedPhrase[(index - 8) % 4];
    tempoModel.targetNotes.push_back({
      targetSampleTime, 0, 0, pitch, 80,
      index < 16 ? TrainingHand::Left : TrainingHand::Right});
  }
  std::vector<std::uint8_t> tempoModelBytes;
  assert(SerializeNeuralSequenceModel(tempoModel, tempoModelBytes));
  assert(tempoWorker->RequestModelLoad(std::move(tempoModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       tempoWorker->ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(tempoWorker->ModelStatus() == NeuralModelStatus::Ready);

  MidiTrainingEvent tempoEvent;
  tempoEvent.type = MidiTrainingEventType::NoteOn;
  tempoEvent.sampleRate = 1000.0;
  tempoEvent.sessionId = 9;
  tempoEvent.channel = 0;
  tempoEvent.data2 = 80;
  for (int index = 0; index < 16; ++index)
  {
    tempoEvent.sampleTime = static_cast<std::uint64_t>(index * 100);
    tempoEvent.data1 = index < 8
      ? static_cast<std::uint8_t>(40 + index)
      : repeatedPhrase[(index - 8) % 4];
    assert(tempoWorker->SubmitEvent(tempoEvent, static_cast<std::uint32_t>(300 + index)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (tempoWorker->TryPopResult(result))
      {
        receivedResult = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    assert(receivedResult);
    assert(result.inferenceCompleted);
    assert(result.classified);
    if (index >= 8)
      assert(result.hand == TrainingHand::Left);
  }

  auto globalSearchWorker = std::make_unique<NeuralInferenceWorker>();
  NeuralSequenceModel globalSearchModel;
  targetSampleTime = 0;
  const std::uint8_t globalPhrase[] = {60, 62, 64, 65, 67, 69, 71, 72};
  for (int index = 0; index < 56; ++index)
  {
    if (index > 0)
    {
      const std::uint64_t interval =
        index >= 9 && index <= 31 && index % 2 != 0 ? 102u : 100u;
      targetSampleTime += interval;
    }
    std::uint8_t pitch = 0;
    TrainingHand hand = TrainingHand::Left;
    if (index < 8)
      pitch = static_cast<std::uint8_t>(40 + index);
    else if (index < 32)
      pitch = globalPhrase[(index - 8) % 8];
    else if (index < 40)
      pitch = static_cast<std::uint8_t>(80 + index - 32);
    else
    {
      pitch = globalPhrase[(index - 40) % 8];
      hand = TrainingHand::Right;
    }
    globalSearchModel.targetNotes.push_back({
      targetSampleTime, 0, 0, pitch, 80, hand});
  }
  std::vector<std::uint8_t> globalSearchModelBytes;
  assert(SerializeNeuralSequenceModel(globalSearchModel, globalSearchModelBytes));
  assert(globalSearchWorker->RequestModelLoad(std::move(globalSearchModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       globalSearchWorker->ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(globalSearchWorker->ModelStatus() == NeuralModelStatus::Ready);

  for (int index = 0; index < 18; ++index)
  {
    tempoEvent.sampleTime = static_cast<std::uint64_t>(index * 100);
    tempoEvent.sessionId = 10;
    tempoEvent.data1 = index < 8
      ? static_cast<std::uint8_t>(40 + index)
      : globalPhrase[(index - 8) % 8];
    assert(globalSearchWorker->SubmitEvent(
      tempoEvent, static_cast<std::uint32_t>(400 + index)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (globalSearchWorker->TryPopResult(result))
      {
        receivedResult = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    assert(receivedResult);
    if (index == 17)
    {
      assert(result.inferenceCompleted);
      assert(result.classified);
      assert(result.hand == TrainingHand::Left);
    }
  }

  auto consensusWorker = std::make_unique<NeuralInferenceWorker>();
  NeuralSequenceModel consensusModel;
  const std::uint8_t repeatedSameHandPhrase[] = {60, 62, 64, 65};
  for (int repetition = 0; repetition < 2; ++repetition)
  {
    for (int index = 0; index < 4; ++index)
    {
      consensusModel.targetNotes.push_back({
        static_cast<std::uint64_t>((repetition * 4 + index) * 100), 0, 0,
        repeatedSameHandPhrase[index], 80, TrainingHand::Left});
    }
  }
  std::vector<std::uint8_t> consensusModelBytes;
  assert(SerializeNeuralSequenceModel(consensusModel, consensusModelBytes));
  assert(consensusWorker->RequestModelLoad(std::move(consensusModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       consensusWorker->ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(consensusWorker->ModelStatus() == NeuralModelStatus::Ready);

  MidiTrainingEvent consensusEvent;
  consensusEvent.type = MidiTrainingEventType::NoteOn;
  consensusEvent.sampleRate = 1000.0;
  consensusEvent.sessionId = 11;
  consensusEvent.channel = 0;
  consensusEvent.data2 = 80;
  for (int index = 0; index < 4; ++index)
  {
    consensusEvent.sampleTime = static_cast<std::uint64_t>(index * 100);
    consensusEvent.data1 = repeatedSameHandPhrase[index];
    assert(consensusWorker->SubmitEvent(
      consensusEvent, static_cast<std::uint32_t>(500 + index)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (consensusWorker->TryPopResult(result))
      {
        receivedResult = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    assert(receivedResult);
    assert(result.inferenceCompleted);
    assert(result.classified);
    assert(result.hand == TrainingHand::Left);
  }

  NeuralSequenceMatcher trajectoryMatcher;
  NeuralSequenceModel trajectoryModel;
  trajectoryModel.targetNotes = {
    {0, 0, 0, 48, 80, TrainingHand::Left},
    {100, 0, 0, 50, 80, TrainingHand::Left},
    {200, 0, 0, 80, 80, TrainingHand::Right},
    {300, 0, 0, 60, 80, TrainingHand::Left},
    {400, 0, 0, 70, 80, TrainingHand::Right}};
  std::vector<std::uint8_t> trajectoryModelBytes;
  assert(SerializeNeuralSequenceModel(trajectoryModel, trajectoryModelBytes));
  std::string trajectoryModelError;
  assert(trajectoryMatcher.LoadModel(
    trajectoryModelBytes.data(), trajectoryModelBytes.size(), trajectoryModelError));

  MidiTrainingEvent trajectoryEvent;
  trajectoryEvent.type = MidiTrainingEventType::NoteOn;
  trajectoryEvent.sampleRate = 1000.0;
  trajectoryEvent.channel = 0;
  trajectoryEvent.data2 = 80;
  TrainingHand trajectoryHand = TrainingHand::Right;
  float trajectorySplitPoint = 0.0f;
  bool hasTrajectory = false;
  trajectoryEvent.sampleTime = 0;
  trajectoryEvent.data1 = 48;
  assert(trajectoryMatcher.Match(
    trajectoryEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
  assert(hasTrajectory);
  assert(trajectorySplitPoint == 65.0f);
  assert(trajectoryMatcher.CandidateCursor() == 1);
  assert(trajectoryMatcher.TargetNoteCount() == 5);

  trajectoryEvent.sampleTime = 100;
  trajectoryEvent.data1 = 50;
  assert(trajectoryMatcher.Match(
    trajectoryEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
  assert(hasTrajectory);
  assert(trajectorySplitPoint == 70.0f);
  assert(trajectoryMatcher.CandidateCursor() == 2);

  trajectoryEvent.sampleTime = 200;
  trajectoryEvent.data1 = 99;
  assert(!trajectoryMatcher.Match(
    trajectoryEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
  assert(hasTrajectory);
  assert(trajectorySplitPoint == 65.0f);

  NeuralSequenceMatcher tiedOrderMatcher;
  NeuralSequenceModel tiedOrderModel;
  tiedOrderModel.targetNotes = {
    {0, 0, 0, 72, 80, TrainingHand::Right},
    {0, 0, 0, 55, 80, TrainingHand::Left},
    {0, 0, 0, 72, 80, TrainingHand::Left},
    {0, 0, 0, 55, 80, TrainingHand::Right},
    {100, 0, 0, 60, 80, TrainingHand::Right},
    {200, 0, 0, 48, 80, TrainingHand::Left}};
  std::vector<std::uint8_t> tiedOrderModelBytes;
  assert(SerializeNeuralSequenceModel(tiedOrderModel, tiedOrderModelBytes));
  std::string tiedOrderModelError;
  assert(tiedOrderMatcher.LoadModel(
    tiedOrderModelBytes.data(), tiedOrderModelBytes.size(), tiedOrderModelError));

  const std::uint8_t tiedPitches[] = {72, 55, 72, 55, 60, 48};
  const TrainingHand tiedHands[] = {
    TrainingHand::Right, TrainingHand::Left, TrainingHand::Left,
    TrainingHand::Right, TrainingHand::Right, TrainingHand::Left};
  MidiTrainingEvent tiedEvent = trajectoryEvent;
  for (std::size_t index = 0; index < sizeof(tiedPitches) / sizeof(tiedPitches[0]); ++index)
  {
    tiedEvent.sampleTime = index < 4
      ? 0 : static_cast<std::uint64_t>((index - 3) * 100);
    tiedEvent.data1 = tiedPitches[index];
    assert(tiedOrderMatcher.Match(
      tiedEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
    assert(trajectoryHand == tiedHands[index]);
  }

  NeuralSequenceMatcher sequentialMatcher;
  NeuralSequenceModel sequentialModel;
  const std::uint8_t repeatedSequence[] = {60, 62, 64, 65};
  for (std::size_t index = 0; index < 64; ++index)
  {
    sequentialModel.targetNotes.push_back({
      static_cast<std::uint64_t>(index * 100), 0, 0,
      repeatedSequence[index % 4], 80,
      index < 32 ? TrainingHand::Left : TrainingHand::Right});
  }
  std::vector<std::uint8_t> sequentialModelBytes;
  assert(SerializeNeuralSequenceModel(sequentialModel, sequentialModelBytes));
  std::string sequentialModelError;
  assert(sequentialMatcher.LoadModel(
    sequentialModelBytes.data(), sequentialModelBytes.size(), sequentialModelError));
  sequentialMatcher.SetGlobalSearchEnabled(false);

  MidiTrainingEvent sequentialEvent = trajectoryEvent;
  for (std::size_t index = 0; index < 64; ++index)
  {
    sequentialEvent.sampleTime = static_cast<std::uint64_t>(index * 100);
    sequentialEvent.data1 = repeatedSequence[index % 4];
    sequentialMatcher.ObserveEvent(sequentialEvent);
    assert(sequentialMatcher.Match(
      sequentialEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
    assert(sequentialMatcher.CandidateCursor() == index + 1);
    assert(sequentialMatcher.TargetCursor() == index + 1);
  }

  NeuralSequenceMatcher variableTempoMatcher;
  NeuralSequenceModel variableTempoModel;
  std::uint64_t variableTempoTargetTime = 0;
  constexpr std::size_t kVariableTempoNoteCount = 300;
  for (std::size_t index = 0; index < kVariableTempoNoteCount; ++index)
  {
    if (index > 0)
      variableTempoTargetTime += index % 2 == 0 ? 100u : 400u;
    variableTempoModel.targetNotes.push_back({
      variableTempoTargetTime, 0, 0,
      static_cast<std::uint8_t>(40 + index % 48), 80,
      index < 150 ? TrainingHand::Left : TrainingHand::Right});
  }
  std::vector<std::uint8_t> variableTempoModelBytes;
  assert(SerializeNeuralSequenceModel(variableTempoModel, variableTempoModelBytes));
  std::string variableTempoModelError;
  assert(variableTempoMatcher.LoadModel(
    variableTempoModelBytes.data(), variableTempoModelBytes.size(),
    variableTempoModelError));
  variableTempoMatcher.SetGlobalSearchEnabled(false);

  for (std::size_t index = 0; index < kVariableTempoNoteCount; ++index)
  {
    sequentialEvent.sampleTime = static_cast<std::uint64_t>(index * 100);
    sequentialEvent.data1 = static_cast<std::uint8_t>(40 + index % 48);
    variableTempoMatcher.ObserveEvent(sequentialEvent);
    assert(variableTempoMatcher.Match(
      sequentialEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
    assert(variableTempoMatcher.CandidateCursor() == index + 1);
    assert(variableTempoMatcher.TargetCursor() == index + 1);
  }

  sequentialEvent.sampleTime = 6400;
  sequentialEvent.data1 = 90;
  sequentialMatcher.ObserveEvent(sequentialEvent);
  assert(!sequentialMatcher.Match(
    sequentialEvent, trajectoryHand, trajectorySplitPoint, hasTrajectory));
  assert(sequentialMatcher.CandidateCursor() == 64);
  assert(sequentialMatcher.TargetCursor() == 64);

  NeuralSequenceModel elasticGlobalModel;
  const std::uint8_t elasticAnchorPhrase[] = {
    80, 119, 85, 114, 90, 110, 82, 105};
  for (std::size_t index = 0; index < 100; ++index)
  {
    const std::uint8_t pitch = index < 50
      ? static_cast<std::uint8_t>(40 + index % 30)
      : index < 58
        ? elasticAnchorPhrase[index - 50]
        : static_cast<std::uint8_t>(
            80 + (index * 17 + index / 5 * 3 + 7) % 40);
    elasticGlobalModel.targetNotes.push_back({
      static_cast<std::uint64_t>(index * 100), 0, 0, pitch, 80,
      index < 65 ? TrainingHand::Left : TrainingHand::Right});
  }
  std::vector<std::uint8_t> elasticGlobalModelBytes;
  assert(SerializeNeuralSequenceModel(
    elasticGlobalModel, elasticGlobalModelBytes));
  NeuralSequenceMatcher elasticGlobalMatcher;
  std::string elasticGlobalError;
  assert(elasticGlobalMatcher.LoadModel(
    elasticGlobalModelBytes.data(), elasticGlobalModelBytes.size(),
    elasticGlobalError));
  elasticGlobalMatcher.SetGlobalSearchEnabled(true);
  elasticGlobalMatcher.SetResyncMilliseconds(3600000.0);

  const auto matchElasticEvent = [&](
      std::uint8_t pitch, std::uint64_t sampleTime) {
    MidiTrainingEvent event;
    event.type = MidiTrainingEventType::NoteOn;
    event.sampleRate = 1000.0;
    event.sampleTime = sampleTime;
    event.channel = 0;
    event.data1 = pitch;
    event.data2 = 80;
    elasticGlobalMatcher.ObserveEvent(event);
    return elasticGlobalMatcher.Match(
      event, trajectoryHand, trajectorySplitPoint, hasTrajectory);
  };
  assert(!matchElasticEvent(20, 0));
  assert(!matchElasticEvent(21, 100));
  assert(!matchElasticEvent(22, 200));

  const auto liveTimeForTarget = [](std::size_t targetIndex) {
    return static_cast<std::uint64_t>(1000 + (targetIndex - 50) * 125);
  };
  std::size_t classifiedInRecoveryWindow = 0;
  for (std::size_t targetIndex = 50; targetIndex <= 57; ++targetIndex)
  {
    if (targetIndex == 52 || targetIndex == 55)
      continue;
    std::uint8_t pitch = elasticGlobalModel.targetNotes[targetIndex].pitch;
    if (targetIndex == 53)
      ++pitch;
    if (matchElasticEvent(pitch, liveTimeForTarget(targetIndex)))
      ++classifiedInRecoveryWindow;
    if (targetIndex == 51 || targetIndex == 54)
    {
      const std::uint64_t insertionTime =
        liveTimeForTarget(targetIndex) + 62;
      if (matchElasticEvent(
          static_cast<std::uint8_t>(20 + targetIndex % 10), insertionTime))
        ++classifiedInRecoveryWindow;
    }
  }
  assert(elasticGlobalMatcher.TargetCursor() >= 58);

  for (std::size_t targetIndex = 58; targetIndex <= 80; ++targetIndex)
  {
    const bool classified = matchElasticEvent(
      elasticGlobalModel.targetNotes[targetIndex].pitch,
      liveTimeForTarget(targetIndex));
    if (classified)
      ++classifiedInRecoveryWindow;
    if (targetIndex == 80)
    {
      assert(classified);
      assert(trajectoryHand == TrainingHand::Right);
    }
  }
  assert(classifiedInRecoveryWindow >= 20);
  assert(elasticGlobalMatcher.TargetCursor() >= 81);
}
