#include "SplitAlgorithm.h"
#include "Utils.h"

#include <cassert>
#include <cmath>

int main()
{
  using namespace intellisplit;

  const SplitParameters parameters{12, 0.1f, 24, 108};
  DynamicSplitAlgorithm leftAlgorithm;
  leftAlgorithm.Reset(63.0f);

  const auto leftAssignment = leftAlgorithm.NoteOn(60, parameters, 0.0f);
  assert(leftAssignment == HandAssignment::Left);
  assert(std::fabs(leftAlgorithm.SplitPoint() - 73.0f) < 0.001f);
  assert(leftAlgorithm.GetActivity()[60] == 1.0f);
  assert(leftAlgorithm.HasHeldNotes());

  leftAlgorithm.NoteOff(60);
  assert(!leftAlgorithm.HasHeldNotes());
  leftAlgorithm.Evolve(1.0f, parameters);
  assert(leftAlgorithm.GetActivity()[60] == 0.0f);
  leftAlgorithm.Evolve(1.0f, parameters);
  assert(leftAlgorithm.GetActivity()[60] == 0.0f);

  DynamicSplitAlgorithm rightAlgorithm;
  rightAlgorithm.Reset(63.0f);
  const auto rightAssignment = rightAlgorithm.NoteOn(67, parameters, 0.0f);
  assert(rightAssignment == HandAssignment::Right);
  assert(std::fabs(rightAlgorithm.SplitPoint() - 55.0f) < 0.001f);

  DynamicSplitAlgorithm boundedAlgorithm;
  boundedAlgorithm.Reset(63.0f);
  const SplitParameters noRangeParameters{0, 0.1f, 24, 108};
  const auto boundedAssignment = boundedAlgorithm.NoteOn(120, noRangeParameters, 0.0f);
  assert(boundedAssignment == HandAssignment::Right);
  assert(std::fabs(boundedAlgorithm.SplitPoint() - 108.0f) < 0.001f);

  DynamicSplitAlgorithm overlapAlgorithm;
  overlapAlgorithm.Reset(63.0f);
  assert(overlapAlgorithm.NoteOn(50, parameters, 0.0f) == HandAssignment::Left);
  assert(overlapAlgorithm.NoteOn(64, parameters, 0.0f) == HandAssignment::Right);
  assert(overlapAlgorithm.NoteOn(57, parameters, 0.0f) == HandAssignment::Both);
  assert(std::fabs(overlapAlgorithm.SplitPoint() - 58.0f) < 0.001f);

  SplitParameters lowThresholdParameters{12, 0.1f, 24, 108};
  SplitParameters highThresholdParameters{12, 2.0f, 24, 108};
  DynamicSplitAlgorithm lowThresholdAlgorithm;
  DynamicSplitAlgorithm highThresholdAlgorithm;
  lowThresholdAlgorithm.GetActivity()[40] = 0.5f;
  highThresholdAlgorithm.GetActivity()[40] = 0.5f;
  lowThresholdAlgorithm.Reset(63.0f);
  highThresholdAlgorithm.Reset(63.0f);
  lowThresholdAlgorithm.NoteOn(60, lowThresholdParameters, 0.0f);
  highThresholdAlgorithm.NoteOn(60, highThresholdParameters, 0.0f);
  assert(std::fabs(lowThresholdAlgorithm.SplitPoint() - highThresholdAlgorithm.SplitPoint()) > 1.0f);

  const SplitParameters cleanupParameters{0, 0.6f, 24, 108};
  DynamicSplitAlgorithm cleanupAlgorithm;
  cleanupAlgorithm.Reset(63.0f);
  cleanupAlgorithm.NoteOn(60, cleanupParameters, 0.0f);
  cleanupAlgorithm.NoteOff(60);
  cleanupAlgorithm.Evolve(0.5f, cleanupParameters);
  cleanupAlgorithm.NoteOn(50, cleanupParameters, 0.0f);
  assert(cleanupAlgorithm.SplitPoint() < 60.0f);

  assert(Utils::ComputeSmoothingP(16.0f, 0.0f) == 1.0f);
}
