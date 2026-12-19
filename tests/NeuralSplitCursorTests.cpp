#include "NeuralSplitCursor.h"

#include <cassert>

int main()
{
  using namespace intellisplit;

  NeuralSplitCursor cursor;
  SplitParameters parameters;
  cursor.Reset(63.0f);

  parameters.maximumSplitPointStep = kMinimumSplitPointStep;
  cursor.ObserveClassifiedNote(48, TrainingHand::Left, parameters);
  assert(cursor.SplitPoint() == 48.5f);
  cursor.ObserveClassifiedNote(72, TrainingHand::Right, parameters);
  assert(cursor.SplitPoint() == 60.0f);
  assert(cursor.AssignInterpolatedNote(59, parameters) == TrainingHand::Left);
  assert(cursor.AssignInterpolatedNote(60, parameters) == TrainingHand::Right);

  cursor.Reset(63.0f);
  parameters.maximumSplitPointStep = kMinimumSplitPointStep;
  cursor.AssignInterpolatedNote(62, parameters, 55.0f);
  assert(cursor.SplitPoint() == 62.95f);
  cursor.AssignInterpolatedNote(62, parameters, 54.0f);
  assert(cursor.SplitPoint() > 62.89f && cursor.SplitPoint() < 62.91f);
  assert(cursor.AssignInterpolatedNote(62, parameters) == TrainingHand::Left);
  assert(cursor.AssignInterpolatedNote(63, parameters) == TrainingHand::Right);

  cursor.Reset(63.0f);
  parameters.maximumSplitPointStep = kMaximumSplitPointStep;
  cursor.AssignInterpolatedNote(61, parameters, 55.0f);
  assert(cursor.SplitPoint() == 62.5f);
  cursor.AssignInterpolatedNote(61, parameters, 54.0f);
  assert(cursor.SplitPoint() == 62.0f);

  cursor.Reset(63.0f);
  parameters.maximumSplitPointStep = kUnrestrictedSplitPointStep;
  cursor.AssignInterpolatedNote(61, parameters, 55.0f);
  assert(cursor.SplitPoint() == 55.0f);

  cursor.Reset(63.0f);
  parameters.minimumNote = 50;
  parameters.maximumNote = 70;
  parameters.maximumSplitPointStep = kMaximumSplitPointStep;
  cursor.ObserveClassifiedNote(20, TrainingHand::Left, parameters);
  assert(cursor.SplitPoint() == 50.0f);
}
