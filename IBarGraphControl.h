#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "IControl.h"

template <std::size_t N_BAR>
struct IBarGraphSnapshot
{
  std::array<float, N_BAR> levels{};
  std::array<float, N_BAR> leftHandLevels{};
  std::array<float, N_BAR> rightHandLevels{};
  std::array<float, N_BAR> bothHandLevels{};
  float markerPosition = 0.0f;
  bool neuralMode = false;
  bool neuralInterpolating = false;
};

template <std::size_t N_BAR>
class IBarGraphControl : public iplug::igraphics::IControl
{
public:
  static constexpr int kSnapshotMessageTag = 1;
  using Snapshot = IBarGraphSnapshot<N_BAR>;

  explicit IBarGraphControl(const iplug::igraphics::IRECT& bounds)
    : iplug::igraphics::IControl(bounds)
  {
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    using namespace iplug::igraphics;

    constexpr int numBars = static_cast<int>(N_BAR);
    if(numBars == 0)
      return;

    const IColor background(255, 29, 35, 40);
    const IColor grid(255, 53, 62, 68);
    const IColor barColor(255, 201, 111, 42);
    const IColor leftHandColor(255, 56, 190, 220);
    const IColor rightHandColor(255, 235, 105, 154);
    const IColor bothHandsColor(255, 80, 230, 120);
    const IColor markerOutline(255, 13, 19, 23);
    const IColor markerColor = mNeuralMode && mNeuralInterpolating
      ? IColor(255, 255, 55, 55)
      : IColor(255, 54, 226, 218);
    const float barWidth = mRECT.W() / static_cast<float>(numBars);
    const float markerHeight = 18.f;
    const float barTop = mRECT.T + (mNeuralMode ? 12.f : 0.f);
    const float barBottom = mRECT.B - markerHeight;
    const float maxHeight = std::max(0.f, barBottom - barTop);

    g.FillRect(background, mRECT);

    for (int octave = 0; octave <= numBars; octave += 12)
    {
      const float x = mRECT.L + octave * barWidth;
      g.DrawLine(grid, x, barTop, x, barBottom, nullptr, 0.5f);
    }

    for (int level = 1; level <= 3; ++level)
    {
      const float y = barBottom - maxHeight * level / 4.f;
      g.DrawLine(grid, mRECT.L, y, mRECT.R, y, nullptr, 0.5f);
    }

    for (int i = 0; i < numBars; ++i)
    {
      const float x = mRECT.L + i * barWidth;
      const float availableWidth = std::max(0.f, barWidth - 0.65f);
      if (mNeuralMode)
      {
        const float leftValue = std::clamp(mLeftHandLevels[i], 0.0f, 1.0f);
        const float rightValue = std::clamp(mRightHandLevels[i], 0.0f, 1.0f);
        const float bothValue = std::clamp(mBothHandLevels[i], 0.0f, 1.0f);
        const float leftHeight = leftValue * maxHeight;
        const float rightHeight = rightValue * maxHeight;
        if (bothValue > 0.f)
        {
          const float bothHeight = std::max({leftHeight, rightHeight, bothValue * maxHeight});
          g.FillRect(bothHandsColor,
            IRECT(x, barBottom - bothHeight, x + availableWidth, barBottom));
        }
        else if (leftHeight > 0.f)
        {
          g.FillRect(leftHandColor,
            IRECT(x, barBottom - leftHeight, x + availableWidth, barBottom));
        }
        else if (rightHeight > 0.f)
        {
          g.FillRect(rightHandColor,
            IRECT(x, barBottom - rightHeight, x + availableWidth, barBottom));
        }
      }
      else
      {
        const float value = std::clamp(mLevels[i], 0.0f, 1.0f);
        const float barHeight = value * maxHeight;
        const float leftValue = std::clamp(mLeftHandLevels[i], 0.0f, 1.0f);
        const float rightValue = std::clamp(mRightHandLevels[i], 0.0f, 1.0f);
        const float bothValue = std::clamp(mBothHandLevels[i], 0.0f, 1.0f);
        if (bothValue > 0.f)
        {
          g.FillRect(bothHandsColor,
            IRECT(x, barBottom - barHeight, x + availableWidth, barBottom));
        }
        else if (leftValue > 0.f)
        {
          g.FillRect(leftHandColor,
            IRECT(x, barBottom - barHeight, x + availableWidth, barBottom));
        }
        else if (rightValue > 0.f)
        {
          g.FillRect(rightHandColor,
            IRECT(x, barBottom - barHeight, x + availableWidth, barBottom));
        }
        else if (barHeight > 0.f)
          g.FillRect(barColor, IRECT(x, barBottom - barHeight, x + availableWidth, barBottom));
      }
    }

    g.DrawText(IText(8.f, leftHandColor, nullptr, EAlign::Near, EVAlign::Middle),
      "LEFT", IRECT(mRECT.R - 88.f, mRECT.T, mRECT.R - 53.f, mRECT.T + 11.f));
    g.DrawText(IText(8.f, rightHandColor, nullptr, EAlign::Near, EVAlign::Middle),
      "RIGHT", IRECT(mRECT.R - 47.f, mRECT.T, mRECT.R - 10.f, mRECT.T + 11.f));
    g.DrawText(IText(8.f, bothHandsColor, nullptr, EAlign::Near, EVAlign::Middle),
      "BOTH", IRECT(mRECT.R - 128.f, mRECT.T, mRECT.R - 94.f, mRECT.T + 11.f));

    const float clampedPos = std::clamp(mMarkerPos, 0.0f, static_cast<float>(numBars - 1));
    const float markerX = mRECT.L + clampedPos * barWidth + barWidth / 2.f;
    const float markerY = mRECT.B - markerHeight / 2.f;
    const float markerRadius = 7.f;

    g.DrawLine(markerOutline, markerX, barTop, markerX, barBottom, nullptr, 4.f);
    for (float y = barTop; y < barBottom; y += 6.f)
    {
      const float segmentEnd = std::min(y + 3.f, barBottom);
      g.DrawLine(markerColor, markerX, y, markerX, segmentEnd, nullptr, 2.f);
    }

    const auto drawMarkerTriangle = [&](float radius, const IColor& color) {
      const float halfBase = radius / 2.f;
      const float height = std::sqrt(radius * radius - halfBase * halfBase);
      g.FillTriangle(color,
        markerX, markerY - height,
        markerX - halfBase, markerY + height / 2.f,
        markerX + halfBase, markerY + height / 2.f);
    };

    drawMarkerTriangle(markerRadius + 1.5f, markerOutline);
    drawMarkerTriangle(markerRadius, markerColor);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    if (msgTag != kSnapshotMessageTag || dataSize != static_cast<int>(sizeof(Snapshot)) || !pData)
      return;

    Snapshot snapshot;
    std::memcpy(&snapshot, pData, sizeof(snapshot));
    SetSnapshot(snapshot);
  }

  void SetSnapshot(const Snapshot& snapshot)
  {
    const float markerPosition = std::clamp(snapshot.markerPosition, 0.0f, static_cast<float>(N_BAR - 1));
    if (mLevels == snapshot.levels &&
      mLeftHandLevels == snapshot.leftHandLevels &&
      mRightHandLevels == snapshot.rightHandLevels &&
      mBothHandLevels == snapshot.bothHandLevels &&
      mMarkerPos == markerPosition &&
      mNeuralMode == snapshot.neuralMode &&
      mNeuralInterpolating == snapshot.neuralInterpolating)
      return;

    mLevels = snapshot.levels;
    mLeftHandLevels = snapshot.leftHandLevels;
    mRightHandLevels = snapshot.rightHandLevels;
    mBothHandLevels = snapshot.bothHandLevels;
    mMarkerPos = markerPosition;
    mNeuralMode = snapshot.neuralMode;
    mNeuralInterpolating = snapshot.neuralInterpolating;
    SetDirty(false);
  }

  void SetMarkerPos(float pos)
  {
    float clampedPos = std::clamp(pos, 0.0f, static_cast<float>(N_BAR - 1));
    if (clampedPos != mMarkerPos)
    {
      mMarkerPos = clampedPos;
      SetDirty(false);
    }
  }

  float GetMarkerPos() const { return mMarkerPos; }

private:
  std::array<float, N_BAR> mLevels{};
  std::array<float, N_BAR> mLeftHandLevels{};
  std::array<float, N_BAR> mRightHandLevels{};
  std::array<float, N_BAR> mBothHandLevels{};
  float mMarkerPos = 0.0f;
  bool mNeuralMode = false;
  bool mNeuralInterpolating = false;
};
