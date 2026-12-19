#include "SplitAlgorithm.h"
#include "SmoothedDynamicSplitAlgorithm.h"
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

  SmoothedDynamicSplitAlgorithm smoothedAlgorithm;
  smoothedAlgorithm.Reset(63.0f);
  smoothedAlgorithm.SetSplitPointImmediately(70.0f);
  assert(std::fabs(smoothedAlgorithm.SplitPoint() - 70.0f) < 0.001f);
  smoothedAlgorithm.Evolve(1.0f, parameters);
  assert(std::fabs(smoothedAlgorithm.SplitPoint() - 70.0f) < 0.001f);

  smoothedAlgorithm.Reset(63.0f);
  assert(smoothedAlgorithm.NoteOn(60, parameters, 0.0f) == HandAssignment::Left);
  assert(std::fabs(smoothedAlgorithm.SplitPoint() - 63.0f) < 0.001f);

  smoothedAlgorithm.Evolve(1.0f, parameters);
  assert(std::fabs(smoothedAlgorithm.SplitPoint() - 63.5f) < 0.001f);
  for (int i = 0; i < 10; ++i)
  {
    const float previousSplitPoint = smoothedAlgorithm.SplitPoint();
    smoothedAlgorithm.Evolve(1.0f, parameters);
    assert(smoothedAlgorithm.SplitPoint() >= previousSplitPoint);
    assert(smoothedAlgorithm.SplitPoint() - previousSplitPoint <= 0.5f);
  }
  assert(smoothedAlgorithm.SplitPoint() < 73.0f);
  assert(smoothedAlgorithm.HasHeldNotes());
  smoothedAlgorithm.NoteOff(60);
  smoothedAlgorithm.Evolve(1.0f, parameters);
  assert(smoothedAlgorithm.GetActivity()[60] == 0.0f);

  SmoothedDynamicSplitAlgorithm unrestrictedSmoothAlgorithm;
  unrestrictedSmoothAlgorithm.Reset(63.0f);
  unrestrictedSmoothAlgorithm.NoteOn(60, parameters, 0.0f);
  SplitParameters noResistanceParameters = parameters;
  noResistanceParameters.maximumSplitPointStep = kUnrestrictedSplitPointStep;
  unrestrictedSmoothAlgorithm.Evolve(1.0f, noResistanceParameters);
  assert(std::fabs(unrestrictedSmoothAlgorithm.SplitPoint() - 73.0f) < 0.001f);

  SmoothedDynamicSplitAlgorithm descendingAlgorithm;
  descendingAlgorithm.Reset(80.0f);
  descendingAlgorithm.NoteOn(90, parameters, 0.0f);
  descendingAlgorithm.Evolve(1.0f, parameters);
  assert(std::fabs(descendingAlgorithm.SplitPoint() - 79.5f) < 0.001f);

  SmoothedDynamicSplitAlgorithm boundedSmoothedAlgorithm;
  boundedSmoothedAlgorithm.Reset(64.0f);
  const SplitParameters reversedBoundsParameters{12, 0.1f, 70, 40};
  boundedSmoothedAlgorithm.NoteOn(64, reversedBoundsParameters, 0.0f);
  for (int i = 0; i < 20; ++i)
    boundedSmoothedAlgorithm.Evolve(1.0f, reversedBoundsParameters);
  assert(boundedSmoothedAlgorithm.SplitPoint() >= 40.0f && boundedSmoothedAlgorithm.SplitPoint() <= 70.0f);

  assert(Utils::ComputeSmoothingP(16.0f, 0.0f) == 1.0f);
}
