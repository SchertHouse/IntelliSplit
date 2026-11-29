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
  float markerPosition = 0.0f;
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
    const IColor markerOutline(255, 13, 19, 23);
    const IColor markerColor(255, 54, 226, 218);
    const float barWidth = mRECT.W() / static_cast<float>(numBars);
    const float markerHeight = 18.f;
    const float maxHeight = mRECT.H() - markerHeight;

    g.FillRect(background, mRECT);

    for (int octave = 0; octave <= numBars; octave += 12)
    {
      const float x = mRECT.L + octave * barWidth;
      g.DrawLine(grid, x, mRECT.T, x, mRECT.B - markerHeight, nullptr, 0.5f);
    }

    for (int level = 1; level <= 3; ++level)
    {
      const float y = mRECT.B - markerHeight - maxHeight * level / 4.f;
      g.DrawLine(grid, mRECT.L, y, mRECT.R, y, nullptr, 0.5f);
    }

    for (int i = 0; i < numBars; ++i)
    {
      const float value = std::clamp(mLevels[i], 0.0f, 1.0f);
      const float barHeight = value * maxHeight;
      const float x = mRECT.L + i * barWidth;
      const float y = mRECT.B - markerHeight - barHeight;

      if (barHeight > 0.f)
      {
        const IRECT barRect(x, y, x + std::max(0.f, barWidth - 0.65f), mRECT.B - markerHeight);
        g.FillRect(barColor, barRect);
      }
    }

    const float clampedPos = std::clamp(mMarkerPos, 0.0f, static_cast<float>(numBars - 1));
    const float markerX = mRECT.L + clampedPos * barWidth + barWidth / 2.f;
    const float markerY = mRECT.B - markerHeight / 2.f;
    const float markerRadius = 7.f;

    g.DrawLine(markerOutline, markerX, mRECT.T, markerX, mRECT.B - markerHeight, nullptr, 4.f);
    g.DrawLine(markerColor, markerX, mRECT.T, markerX, mRECT.B - markerHeight, nullptr, 2.f);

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
    if (mLevels == snapshot.levels && mMarkerPos == markerPosition)
      return;

    mLevels = snapshot.levels;
    mMarkerPos = markerPosition;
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
  float mMarkerPos = 0.0f;
};
