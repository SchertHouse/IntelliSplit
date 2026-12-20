#include "MidiTrainingDatasetWorker.h"

#include <cassert>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace
{
bool WaitForExamples(const intellisplit::MidiTrainingDatasetWorker& worker, std::size_t expected)
{
  for (int attempt = 0; attempt < 100; ++attempt)
  {
    if (worker.ExampleCount() >= expected)
      return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}

bool WaitForTrainingResult(
  intellisplit::MidiTrainingDatasetWorker& worker,
  std::vector<std::uint8_t>& modelBytes,
  intellisplit::DatasetTrainingMetrics& metrics,
  bool& succeeded,
  std::string& error)
{
  for (int attempt = 0; attempt < 500; ++attempt)
  {
    if (worker.TakeTrainingResult(modelBytes, metrics, succeeded, error))
      return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}

bool WaitForTrainingToFinish(const intellisplit::MidiTrainingDatasetWorker& worker)
{
  for (int attempt = 0; attempt < 500; ++attempt)
  {
    const auto state = worker.TrainingState();
    if (state == intellisplit::DatasetTrainingState::Ready ||
        state == intellisplit::DatasetTrainingState::Failed)
      return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}
}

int main()
{
  using namespace intellisplit;

  {
    MidiTrainingCapture captureWithoutWorker;
    MidiTrainingDatasetWorker workerWithoutThread(captureWithoutWorker, false);
    std::string unavailableError;
    assert(!workerWithoutThread.WorkerAvailable());
    assert(!workerWithoutThread.RequestTraining(unavailableError));
    assert(!unavailableError.empty());
    assert(workerWithoutThread.ClearExamples());
  }

  MidiTrainingCapture capture;
  MidiTrainingDatasetWorker worker(capture);
  assert(capture.Begin(TrainingHand::Right));

  MidiTrainingEvent event;
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleRate = 1000.0;
  event.sampleTime = 0;
  event.channel = 0;
  event.data1 = 60;
  event.data2 = 100;
  assert(capture.TryCapture(event));
  assert(capture.Pause());
  event.type = MidiTrainingEventType::NoteOff;
  event.sampleTime = 100;
  assert(capture.TryCapture(event));
  assert(capture.Resume());
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleTime = 200;
  event.data1 = 64;
  assert(capture.TryCapture(event));
  capture.Stop();

  assert(capture.Begin(TrainingHand::Left));
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleTime = 300;
  event.data1 = 72;
  assert(capture.TryCapture(event));
  event.sampleTime = 400;
  event.data1 = 76;
  assert(capture.TryCapture(event));
  capture.Stop();

  assert(capture.Begin(TrainingHand::Full));
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleTime = 0;
  event.data1 = 60;
  assert(capture.TryCapture(event));
  event.sampleTime = 100;
  event.data1 = 64;
  assert(capture.TryCapture(event));
  event.sampleTime = 200;
  event.data1 = 67;
  assert(capture.TryCapture(event));
  event.sampleTime = 300;
  event.data1 = 72;
  assert(capture.TryCapture(event));
  capture.Stop();

  assert(WaitForExamples(worker, 4));
  const auto uniqueSuffix = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path csvPath = std::filesystem::temp_directory_path() /
    ("IntelliSplitTrainingDatasetWorkerTests-" + std::to_string(uniqueSuffix) + ".csv");
  assert(!std::filesystem::exists(csvPath));
  const std::string path = csvPath.u8string();
  std::string error;
  assert(worker.ExportCsv(path.c_str(), error));
  assert(error.empty());

  std::ifstream input(csvPath);
  std::string header;
  std::string firstRow;
  std::string secondRow;
  std::string thirdRow;
  std::string fourthRow;
  std::string fifthRow;
  std::string sixthRow;
  std::string seventhRow;
  std::string eighthRow;
  assert(std::getline(input, header));
  assert(std::getline(input, firstRow));
  assert(std::getline(input, secondRow));
  assert(std::getline(input, thirdRow));
  assert(std::getline(input, fourthRow));
  assert(std::getline(input, fifthRow));
  assert(std::getline(input, sixthRow));
  assert(std::getline(input, seventhRow));
  assert(std::getline(input, eighthRow));
  const std::string expectedHeader =
    "sequence,sample_time,channel,note,velocity,duration";
  assert(header == expectedHeader);
  assert(firstRow.find("RIGHT,") == 0);
  assert(secondRow.find("RIGHT,") == 0);
  assert(thirdRow.find("LEFT,") == 0);
  assert(fourthRow.find("LEFT,") == 0);
  assert(fifthRow.find("FULL,") == 0);
  assert(sixthRow.find("FULL,") == 0);
  assert(seventhRow.find("FULL,") == 0);
  assert(eighthRow.find("FULL,") == 0);
  assert(!std::getline(input, fourthRow));
  input.close();

  assert(worker.ImportCsv(path.c_str(), error));
  assert(error.empty());
  assert(worker.ExampleCount() == 8);

  assert(worker.RequestTraining(error));
  std::vector<std::uint8_t> importedModelBytes;
  DatasetTrainingMetrics importedMetrics;
  bool importedSucceeded = false;
  assert(WaitForTrainingResult(
    worker, importedModelBytes, importedMetrics, importedSucceeded, error));
  assert(importedSucceeded);
  assert(error.empty());
  assert(importedMetrics.validationExamples == 4);

  assert(capture.Begin(TrainingHand::Right));
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleTime = 500;
  event.data1 = 67;
  assert(capture.TryCapture(event));
  assert(worker.ClearExamples());
  assert(worker.ExampleCount() == 0);
  assert(std::filesystem::exists(csvPath));

  error.clear();
  assert(!worker.ExportCsv(path.c_str(), error));
  assert(error == "Capture RIGHT, LEFT and FULL before exporting the sequence CSV.");

  assert(capture.Begin(TrainingHand::Right));
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleTime = 600;
  event.data1 = 69;
  assert(capture.TryCapture(event));
  capture.Stop();
  assert(WaitForExamples(worker, 1));

  assert(worker.RequestTraining(error));
  std::vector<std::uint8_t> modelBytes;
  DatasetTrainingMetrics metrics;
  bool succeeded = true;
  assert(WaitForTrainingResult(worker, modelBytes, metrics, succeeded, error));
  assert(!succeeded);
  assert(error == "Capture RIGHT, LEFT and FULL before building the sequence model.");

  assert(worker.ClearExamples());
  for (TrainingHand hand : {TrainingHand::Right, TrainingHand::Left})
  {
    assert(capture.Begin(hand));
    event.type = MidiTrainingEventType::NoteOn;
    for (int note = 0; note < 12; ++note)
    {
      event.sampleTime = static_cast<std::uint64_t>(
        hand == TrainingHand::Right ? note * 200 : note * 200 + 100);
      event.data1 = static_cast<std::uint8_t>(60 + note % 12);
      event.data2 = 80;
      assert(capture.TryCapture(event));
    }
    capture.Stop();
  }
  assert(capture.Begin(TrainingHand::Full));
  event.type = MidiTrainingEventType::NoteOn;
  for (int note = 0; note < 24; ++note)
  {
    event.sampleTime = static_cast<std::uint64_t>(note * 100);
    event.data1 = static_cast<std::uint8_t>(60 + (note / 2) % 12);
    event.data2 = 80;
    assert(capture.TryCapture(event));
  }
  capture.Stop();
  assert(WaitForExamples(worker, 24));
  assert(worker.RequestTraining(error));
  assert(WaitForTrainingResult(worker, modelBytes, metrics, succeeded, error));
  assert(succeeded);
  assert(error.empty());
  assert(metrics.trainingExamples > 0);
  assert(metrics.validationExamples > 0);
  assert(metrics.accuracy >= 0.9f);
  assert(metrics.coverage > 0.5f);
  assert(metrics.coveredAccuracy >= 0.9f);
  NeuralSequenceModel trainedModel;
  assert(DeserializeNeuralSequenceModel(
    modelBytes.data(), modelBytes.size(), trainedModel, error));
  assert(error.empty());
  assert(trainedModel.targetNotes.size() == 24);
  for (std::size_t index = 0; index < trainedModel.targetNotes.size(); ++index)
  {
    const TrainingHand expected = index % 2 == 0
      ? TrainingHand::Right : TrainingHand::Left;
    assert(trainedModel.targetNotes[index].hand == expected);
  }

  std::vector<std::uint8_t> unsupportedModelBytes = modelBytes;
  unsupportedModelBytes[4] = 0;
  NeuralSequenceModel unsupportedModel;
  assert(!DeserializeNeuralSequenceModel(
    unsupportedModelBytes.data(), unsupportedModelBytes.size(), unsupportedModel, error));
  assert(!error.empty());

  assert(worker.RequestTraining(error));
  assert(WaitForTrainingToFinish(worker));
  assert(worker.ClearExamples());
  assert(worker.TrainingState() == DatasetTrainingState::Idle);
  std::vector<std::uint8_t> discardedModelBytes;
  DatasetTrainingMetrics discardedMetrics;
  bool discardedSucceeded = false;
  std::string discardedError;
  assert(!worker.TakeTrainingResult(
    discardedModelBytes, discardedMetrics, discardedSucceeded, discardedError));
  assert(worker.ExampleCount() == 0);

  const std::filesystem::path tiedOrderCsvPath = std::filesystem::temp_directory_path() /
    ("IntelliSplitTrainingDatasetWorkerTiedOrder-" +
      std::to_string(uniqueSuffix) + ".csv");
  {
    std::ofstream tiedOrderCsv(tiedOrderCsvPath);
    assert(tiedOrderCsv);
    tiedOrderCsv
      << "sequence,sample_time,channel,note,velocity,duration\n"
      << "RIGHT,0,0,72,80,0\n"
      << "RIGHT,100,0,60,80,0\n"
      << "LEFT,0,0,55,80,0\n"
      << "LEFT,100,0,50,80,0\n"
      << "FULL,0,0,72,80,0\n"
      << "FULL,0,0,55,80,0\n"
      << "FULL,100,0,60,80,0\n"
      << "FULL,100,0,50,80,0\n";
  }
  error.clear();
  assert(worker.ImportCsv(tiedOrderCsvPath.u8string().c_str(), error));
  assert(error.empty());
  assert(worker.RequestTraining(error));
  std::vector<std::uint8_t> tiedOrderModelBytes;
  DatasetTrainingMetrics tiedOrderMetrics;
  bool tiedOrderSucceeded = false;
  assert(WaitForTrainingResult(
    worker, tiedOrderModelBytes, tiedOrderMetrics, tiedOrderSucceeded, error));
  assert(tiedOrderSucceeded);
  NeuralSequenceModel tiedOrderModel;
  assert(DeserializeNeuralSequenceModel(
    tiedOrderModelBytes.data(), tiedOrderModelBytes.size(), tiedOrderModel, error));
  assert(tiedOrderModel.targetNotes.size() == 4);
  assert(tiedOrderModel.targetNotes[0].pitch == 72);
  assert(tiedOrderModel.targetNotes[1].pitch == 55);
  assert(tiedOrderModel.targetNotes[2].pitch == 60);
  assert(tiedOrderModel.targetNotes[3].pitch == 50);

  std::filesystem::remove(csvPath);
  std::filesystem::remove(tiedOrderCsvPath);
}
