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
}
