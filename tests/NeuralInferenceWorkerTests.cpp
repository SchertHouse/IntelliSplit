#include "NeuralInferenceWorker.h"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

int main()
{
  using namespace intellisplit;

  NeuralInferenceWorker worker;
  MidiTrainingEvent event;
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleRate = 1000.0;
  event.sessionId = 7;
  event.sampleTime = 125;
  event.channel = 0;
  event.data1 = 60;
  event.data2 = 100;
  assert(worker.SubmitEvent(event, 42));

  NeuralInferenceResult result;
  bool receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker.TryPopResult(result))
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
  assert(worker.ModelStatus() == NeuralModelStatus::Empty);

  NeuralSequenceModel sequenceModel;
  sequenceModel.targetNotes.push_back({
    125, 0, 0, 60, 100, TrainingHand::Left});
  std::vector<std::uint8_t> sequenceModelBytes;
  assert(SerializeNeuralSequenceModel(sequenceModel, sequenceModelBytes));
  assert(worker.RequestModelLoad(std::move(sequenceModelBytes)));
  for (int attempt = 0; attempt < 100 && worker.ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(worker.ModelStatus() == NeuralModelStatus::Ready);
  assert(worker.SubmitEvent(event, 43));

  receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker.TryPopResult(result))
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

  event.data1 = 61;
  assert(worker.SubmitEvent(event, 44));

  receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker.TryPopResult(result))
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

  worker.SetResyncMilliseconds(1000.0);
  event.sampleTime += 3 * 48000;
  event.data1 = 60;
  assert(worker.SubmitEvent(event, 45));
  receivedResult = false;
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker.TryPopResult(result))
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

  NeuralInferenceWorker restartWorker;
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
  assert(restartWorker.RequestModelLoad(std::move(restartModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       restartWorker.ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(restartWorker.ModelStatus() == NeuralModelStatus::Ready);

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
    assert(restartWorker.SubmitEvent(restartEvent, static_cast<std::uint32_t>(index + 100)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (restartWorker.TryPopResult(result))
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
    assert(restartWorker.SubmitEvent(restartEvent, requestId));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (restartWorker.TryPopResult(result))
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

  NeuralInferenceWorker tempoWorker;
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
  assert(tempoWorker.RequestModelLoad(std::move(tempoModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       tempoWorker.ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(tempoWorker.ModelStatus() == NeuralModelStatus::Ready);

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
    assert(tempoWorker.SubmitEvent(tempoEvent, static_cast<std::uint32_t>(300 + index)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (tempoWorker.TryPopResult(result))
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

  NeuralInferenceWorker globalSearchWorker;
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
  assert(globalSearchWorker.RequestModelLoad(std::move(globalSearchModelBytes)));
  for (int attempt = 0; attempt < 100 &&
       globalSearchWorker.ModelStatus() != NeuralModelStatus::Ready; ++attempt)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(globalSearchWorker.ModelStatus() == NeuralModelStatus::Ready);

  for (int index = 0; index < 18; ++index)
  {
    tempoEvent.sampleTime = static_cast<std::uint64_t>(index * 100);
    tempoEvent.sessionId = 10;
    tempoEvent.data1 = index < 8
      ? static_cast<std::uint8_t>(40 + index)
      : globalPhrase[(index - 8) % 8];
    assert(globalSearchWorker.SubmitEvent(
      tempoEvent, static_cast<std::uint32_t>(400 + index)));
    receivedResult = false;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
      if (globalSearchWorker.TryPopResult(result))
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
}
