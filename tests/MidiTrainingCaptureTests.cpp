#include "MidiTrainingCapture.h"

#include <cassert>

int main()
{
  using namespace intellisplit;

  SpscMidiEventQueue<4> queue;
  for (std::uint8_t note = 60; note < 64; ++note)
  {
    MidiTrainingEvent event;
    event.data1 = note;
    assert(queue.TryPush(event));
  }

  MidiTrainingEvent overflow;
  assert(!queue.TryPush(overflow));
  assert(queue.DroppedEvents() == 1);

  for (std::uint8_t note = 60; note < 64; ++note)
  {
    MidiTrainingEvent event;
    assert(queue.TryPop(event));
    assert(event.data1 == note);
  }
  assert(!queue.TryPop(overflow));

  MidiTrainingCapture capture;
  assert(capture.Begin(TrainingHand::Right));
  MidiTrainingEvent event;
  event.type = MidiTrainingEventType::NoteOn;
  event.sampleTime = 128;
  event.channel = 2;
  event.data1 = 64;
  event.data2 = 96;
  assert(capture.TryCapture(event));
  assert(!capture.Begin(TrainingHand::Left));
  assert(capture.Pause());
  TrainingHand hand = TrainingHand::Left;
  assert(capture.CurrentHand(hand) && hand == TrainingHand::Right);
  assert(!capture.IsCapturing() && capture.IsPaused());
  assert(!capture.TryCapture(event));
  event.type = MidiTrainingEventType::NoteOff;
  assert(capture.TryCapture(event));
  assert(capture.Resume());
  assert(capture.IsCapturing() && !capture.IsPaused());
  event.type = MidiTrainingEventType::NoteOn;
  assert(capture.TryCapture(event));
  capture.Stop();
  assert(!capture.TryCapture(event));

  MidiTrainingEvent captured;
  assert(capture.TryPop(captured));
  assert(captured.sessionId == 1);
  assert(captured.hand == TrainingHand::Right);
  assert(captured.sampleTime == 128);
  assert(captured.channel == 2 && captured.data1 == 64 && captured.data2 == 96);
  assert(capture.TryPop(captured));
  assert(captured.type == MidiTrainingEventType::NoteOff);
  assert(capture.TryPop(captured));
  assert(captured.sessionId == 1 && captured.hand == TrainingHand::Right);
  assert(!capture.TryPop(captured));

  assert(capture.Begin(TrainingHand::Left));
  assert(capture.TryCapture(event));
  capture.Stop();
  assert(capture.TryPop(captured));
  assert(captured.sessionId == 2 && captured.hand == TrainingHand::Left);

  assert(capture.Begin(TrainingHand::Full));
  assert(capture.TryCapture(event));
  capture.Stop();
  assert(capture.TryPop(captured));
  assert(captured.sessionId == 3 && captured.hand == TrainingHand::Full);
}
