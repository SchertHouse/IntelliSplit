#pragma once

#include "MidiFeatureExtractor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace intellisplit
{
constexpr std::size_t kNativeHandHiddenUnits = 16;
constexpr std::uint32_t kNativeHandModelVersion = 2;
constexpr std::uint32_t kNativeHandFeatureVersion = 2;
constexpr float kNativeHandConfidenceThreshold = 0.65f;
constexpr char kNativeHandModelMagic[8] = {'I', 'S', 'P', 'L', 'I', 'T', 'N', '2'};
constexpr char kNativeHandLabelOrder[10] = {'R', 'I', 'G', 'H', 'T', ',', 'L', 'E', 'F', 'T'};

struct NativeHandModel
{
  std::array<float, kNativeHandHiddenUnits * kMidiFeatureCount> inputWeights{};
  std::array<float, kNativeHandHiddenUnits> hiddenBiases{};
  std::array<float, 2 * kNativeHandHiddenUnits> outputWeights{};
  std::array<float, 2> outputBiases{};
  float confidenceThreshold = kNativeHandConfidenceThreshold;
  std::uint32_t featureVersion = kNativeHandFeatureVersion;
};

inline bool IsNativeHandModel(const std::uint8_t* bytes, std::size_t size) noexcept
{
  return bytes && size >= sizeof(kNativeHandModelMagic) &&
    std::memcmp(bytes, kNativeHandModelMagic, sizeof(kNativeHandModelMagic)) == 0;
}

inline bool SerializeNativeHandModel(const NativeHandModel& model, std::vector<std::uint8_t>& bytes)
{
  if (model.featureVersion != kNativeHandFeatureVersion)
    return false;

  bytes.clear();
  bytes.reserve(
    sizeof(kNativeHandModelMagic) + 5 * sizeof(std::uint32_t) + sizeof(float) +
    sizeof(kNativeHandLabelOrder) + sizeof(model.inputWeights) + sizeof(model.hiddenBiases) +
    sizeof(model.outputWeights) + sizeof(model.outputBiases));

  const auto append = [&bytes](const void* data, std::size_t size) {
    const auto* begin = static_cast<const std::uint8_t*>(data);
    bytes.insert(bytes.end(), begin, begin + size);
  };
  const std::uint32_t formatVersion = kNativeHandModelVersion;
  const std::uint32_t featureVersion = kNativeHandFeatureVersion;
  const std::uint32_t featureCount = static_cast<std::uint32_t>(kMidiFeatureCount);
  const std::uint32_t hiddenUnits = static_cast<std::uint32_t>(kNativeHandHiddenUnits);
  const std::uint32_t labelCount = 2;

  append(kNativeHandModelMagic, sizeof(kNativeHandModelMagic));
  append(&formatVersion, sizeof(formatVersion));
  append(&featureVersion, sizeof(featureVersion));
  append(&featureCount, sizeof(featureCount));
  append(&hiddenUnits, sizeof(hiddenUnits));
  append(&labelCount, sizeof(labelCount));
  append(kNativeHandLabelOrder, sizeof(kNativeHandLabelOrder));
  append(&model.confidenceThreshold, sizeof(model.confidenceThreshold));
  append(model.inputWeights.data(), sizeof(model.inputWeights));
  append(model.hiddenBiases.data(), sizeof(model.hiddenBiases));
  append(model.outputWeights.data(), sizeof(model.outputWeights));
  append(model.outputBiases.data(), sizeof(model.outputBiases));
  return true;
}

inline bool DeserializeNativeHandModel(
  const std::uint8_t* bytes,
  std::size_t size,
  NativeHandModel& model,
  std::string& error)
{
  if (!IsNativeHandModel(bytes, size))
  {
    error = "The file is not an IntelliSplit native model.";
    return false;
  }

  constexpr std::size_t headerSize =
    sizeof(kNativeHandModelMagic) + 5 * sizeof(std::uint32_t) +
    sizeof(kNativeHandLabelOrder) + sizeof(float);
  if (size < headerSize)
  {
    error = "The native model has an invalid size.";
    return false;
  }

  std::size_t offset = sizeof(kNativeHandModelMagic);
  std::uint32_t formatVersion = 0;
  std::uint32_t featureVersion = 0;
  std::uint32_t featureCount = 0;
  std::uint32_t hiddenUnits = 0;
  std::uint32_t labelCount = 0;
  char labelOrder[sizeof(kNativeHandLabelOrder)]{};
  const auto read = [bytes, &offset](void* destination, std::size_t readSize) {
    std::memcpy(destination, bytes + offset, readSize);
    offset += readSize;
  };
  read(&formatVersion, sizeof(formatVersion));
  read(&featureVersion, sizeof(featureVersion));
  read(&featureCount, sizeof(featureCount));
  read(&hiddenUnits, sizeof(hiddenUnits));
  read(&labelCount, sizeof(labelCount));
  read(labelOrder, sizeof(labelOrder));

  const bool currentModel =
    formatVersion == kNativeHandModelVersion &&
    featureVersion == kNativeHandFeatureVersion &&
    featureCount == kMidiFeatureCount;
  if (!currentModel || hiddenUnits != kNativeHandHiddenUnits ||
      labelCount != 2 || std::memcmp(labelOrder, kNativeHandLabelOrder, sizeof(labelOrder)) != 0)
  {
    error = "The native model feature or label contract is incompatible.";
    return false;
  }

  const std::size_t expectedSize = headerSize + sizeof(model.inputWeights) +
    sizeof(model.hiddenBiases) + sizeof(model.outputWeights) + sizeof(model.outputBiases);
  if (size != expectedSize)
  {
    error = "The native model has an invalid size.";
    return false;
  }

  read(&model.confidenceThreshold, sizeof(model.confidenceThreshold));
  read(model.inputWeights.data(), sizeof(model.inputWeights));
  read(model.hiddenBiases.data(), sizeof(model.hiddenBiases));
  read(model.outputWeights.data(), sizeof(model.outputWeights));
  read(model.outputBiases.data(), sizeof(model.outputBiases));
  model.featureVersion = featureVersion;

  if (!std::isfinite(model.confidenceThreshold) ||
      model.confidenceThreshold < 0.5f || model.confidenceThreshold > 1.0f)
  {
    error = "The native model confidence threshold is invalid.";
    return false;
  }

  const auto allFinite = [](const auto& values) {
    for (float value : values)
    {
      if (!std::isfinite(value))
        return false;
    }
    return true;
  };
  if (!allFinite(model.inputWeights) || !allFinite(model.hiddenBiases) ||
      !allFinite(model.outputWeights) || !allFinite(model.outputBiases))
  {
    error = "The native model contains non-finite weights.";
    return false;
  }

  error.clear();
  return true;
}
}
