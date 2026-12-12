#pragma once

#include "MidiFeatureExtractor.h"
#include "NativeHandModel.h"

#include <cstddef>
#include <cstdint>
#include <array>
#include <memory>
#include <string>

#include <onnxruntime_cxx_api.h>

namespace intellisplit
{
class OnnxHandClassifier
{
public:
  OnnxHandClassifier();

  bool LoadModel(const std::uint8_t* bytes, std::size_t size, std::string& error);
  void Clear() noexcept;
  bool IsReady() const noexcept;
  float ConfidenceThreshold() const noexcept;
  bool ClassifyProbabilities(
    const MidiFeatureVector& features,
    std::array<float, 2>& probabilities,
    std::string& error);
  bool Classify(
    const MidiFeatureVector& features,
    float confidenceThreshold,
    TrainingHand& hand,
    float& confidence,
    std::string& error);

private:
  std::unique_ptr<Ort::Env> mEnvironment;
  std::unique_ptr<Ort::SessionOptions> mSessionOptions;
  std::unique_ptr<Ort::Session> mSession;
  std::string mInputName;
  std::string mOutputName;
  NativeHandModel mNativeModel;
  float mConfidenceThreshold = 0.65f;
  bool mHasNativeModel = false;
};
}
