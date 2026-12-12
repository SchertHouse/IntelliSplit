#include "OnnxHandClassifier.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <delayimp.h>

#include <cstring>
#include <cwchar>
#endif

#ifdef _WIN32
namespace
{
struct OnnxRuntimeLoadResult
{
  HMODULE module = nullptr;
  DWORD error = ERROR_SUCCESS;
};

OnnxRuntimeLoadResult LoadBundledOnnxRuntime() noexcept
{
  HMODULE pluginModule = nullptr;
  if (!GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&LoadBundledOnnxRuntime),
        &pluginModule))
    return {nullptr, GetLastError()};

  std::array<wchar_t, 32768> runtimePath{};
  const DWORD pathLength = GetModuleFileNameW(
    pluginModule, runtimePath.data(), static_cast<DWORD>(runtimePath.size()));
  if (pathLength == 0 || pathLength >= runtimePath.size())
    return {nullptr, GetLastError()};

  wchar_t* separator = std::wcsrchr(runtimePath.data(), L'\\');
  wchar_t* forwardSlash = std::wcsrchr(runtimePath.data(), L'/');
  if (!separator || (forwardSlash && forwardSlash > separator))
    separator = forwardSlash;
  if (!separator)
    return {nullptr, ERROR_BAD_PATHNAME};

  separator[1] = L'\0';
  if (wcscat_s(runtimePath.data(), runtimePath.size(), L"onnxruntime.dll") != 0)
    return {nullptr, ERROR_INSUFFICIENT_BUFFER};

  HMODULE runtime = LoadLibraryExW(runtimePath.data(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (!runtime)
    return {nullptr, GetLastError()};

  std::array<wchar_t, 32768> loadedPath{};
  const DWORD loadedPathLength = GetModuleFileNameW(
    runtime, loadedPath.data(), static_cast<DWORD>(loadedPath.size()));
  if (loadedPathLength == 0 || loadedPathLength >= loadedPath.size() ||
      CompareStringOrdinal(runtimePath.data(), -1, loadedPath.data(), -1, TRUE) != CSTR_EQUAL)
  {
    FreeLibrary(runtime);
    return {nullptr, ERROR_DLL_INIT_FAILED};
  }

  return {runtime, ERROR_SUCCESS};
}

const OnnxRuntimeLoadResult& GetBundledOnnxRuntime() noexcept
{
  static const OnnxRuntimeLoadResult result = LoadBundledOnnxRuntime();
  return result;
}

FARPROC WINAPI OnnxRuntimeDelayLoadHook(unsigned notification, PDelayLoadInfo info)
{
  if (notification == dliNotePreLoadLibrary && info && info->szDll &&
      _stricmp(info->szDll, "onnxruntime.dll") == 0)
  {
    return reinterpret_cast<FARPROC>(GetBundledOnnxRuntime().module);
  }
  return nullptr;
}
}

extern "C" const PfnDliHook __pfnDliNotifyHook2 = OnnxRuntimeDelayLoadHook;
#endif

namespace intellisplit
{
OnnxHandClassifier::OnnxHandClassifier()
= default;

bool OnnxHandClassifier::LoadModel(const std::uint8_t* bytes, std::size_t size, std::string& error)
{
  if (!bytes || size == 0)
  {
    error = "The model file is empty.";
    return false;
  }

  if (IsNativeHandModel(bytes, size))
  {
    NativeHandModel nativeModel;
    if (!DeserializeNativeHandModel(bytes, size, nativeModel, error))
      return false;

    mSession.reset();
    mInputName.clear();
    mOutputName.clear();
    mConfidenceThreshold = nativeModel.confidenceThreshold;
    mNativeModel = std::move(nativeModel);
    mHasNativeModel = true;
    return true;
  }

  try
  {
#ifdef _WIN32
    const OnnxRuntimeLoadResult& runtime = GetBundledOnnxRuntime();
    if (!runtime.module)
    {
      error = "Could not load the bundled ONNX Runtime DLL (Windows error " +
        std::to_string(runtime.error) + ").";
      return false;
    }
#endif

    if (!mEnvironment)
    {
      mEnvironment = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "IntelliSplit");
      mSessionOptions = std::make_unique<Ort::SessionOptions>();
      mSessionOptions->SetIntraOpNumThreads(1);
      mSessionOptions->SetInterOpNumThreads(1);
      mSessionOptions->SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_BASIC);
    }

    auto session = std::make_unique<Ort::Session>(
      *mEnvironment, bytes, size, *mSessionOptions);
    if (session->GetInputCount() != 1 || session->GetOutputCount() != 1)
    {
      error = "The model must have exactly one input and one output.";
      return false;
    }

    Ort::AllocatorWithDefaultOptions allocator;
    auto inputName = session->GetInputNameAllocated(0, allocator);
    auto outputName = session->GetOutputNameAllocated(0, allocator);
    auto modelMetadata = session->GetModelMetadata();
    auto featureVersion = modelMetadata.LookupCustomMetadataMapAllocated("intellisplit.feature_version", allocator);
    auto labelOrder = modelMetadata.LookupCustomMetadataMapAllocated("intellisplit.label_order", allocator);
    auto confidenceThreshold =
      modelMetadata.LookupCustomMetadataMapAllocated("intellisplit.confidence_threshold", allocator);
    const auto inputType = session->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo();
    const auto outputType = session->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo();
    const auto inputShape = inputType.GetShape();
    const auto outputShape = outputType.GetShape();

    if (inputType.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
        inputShape.size() != 2 ||
        inputShape[1] != static_cast<std::int64_t>(kMidiFeatureCount))
    {
      error = "The model input shape does not match its declared feature version.";
      return false;
    }

    if (outputType.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
        outputShape.size() != 2 || outputShape[1] != 2)
    {
      error = "The model output must be float [batch, 2] ordered RIGHT, LEFT.";
      return false;
    }

    if (!featureVersion ||
        std::string(featureVersion.get()) != std::to_string(kNativeHandFeatureVersion) ||
        !labelOrder || std::string(labelOrder.get()) != "RIGHT,LEFT")
    {
      error = "The model metadata must declare a supported feature version and label order RIGHT,LEFT.";
      return false;
    }

    float modelConfidenceThreshold = 0.65f;
    if (confidenceThreshold)
    {
      char* parseEnd = nullptr;
      modelConfidenceThreshold = std::strtof(confidenceThreshold.get(), &parseEnd);
      if (parseEnd == confidenceThreshold.get() || *parseEnd != '\0' ||
          !std::isfinite(modelConfidenceThreshold) ||
          modelConfidenceThreshold < 0.5f || modelConfidenceThreshold > 1.0f)
      {
        error = "The model confidence threshold must be a finite value in [0.5, 1].";
        return false;
      }
    }

    mInputName = inputName.get();
    mOutputName = outputName.get();
    mNativeModel = NativeHandModel{};
    mHasNativeModel = false;
    mConfidenceThreshold = modelConfidenceThreshold;
    mSession = std::move(session);
    error.clear();
    return true;
  }
  catch (const Ort::Exception& exception)
  {
    error = exception.what();
    return false;
  }
}

void OnnxHandClassifier::Clear() noexcept
{
  mSession.reset();
  mInputName.clear();
  mOutputName.clear();
  mNativeModel = NativeHandModel{};
  mConfidenceThreshold = 0.65f;
  mHasNativeModel = false;
}

bool OnnxHandClassifier::IsReady() const noexcept
{
  return static_cast<bool>(mSession) || mHasNativeModel;
}

float OnnxHandClassifier::ConfidenceThreshold() const noexcept
{
  return mConfidenceThreshold;
}

bool OnnxHandClassifier::Classify(
  const MidiFeatureVector& features,
  float confidenceThreshold,
  TrainingHand& hand,
  float& confidence,
  std::string& error)
{
  if ((!mSession && !mHasNativeModel) || !std::isfinite(confidenceThreshold) ||
      confidenceThreshold < 0.5f || confidenceThreshold > 1.0f)
    return false;

  std::array<float, 2> probabilities{};
  if (!ClassifyProbabilities(features, probabilities, error))
    return false;
  confidence = std::max(probabilities[0], probabilities[1]);
  if (confidence < confidenceThreshold)
  {
    error.clear();
    return false;
  }
  hand = probabilities[1] > probabilities[0] ? TrainingHand::Left : TrainingHand::Right;
  error.clear();
  return true;
}

bool OnnxHandClassifier::ClassifyProbabilities(
  const MidiFeatureVector& features,
  std::array<float, 2>& probabilities,
  std::string& error)
{
  if (!mSession && !mHasNativeModel)
  {
    error = "No classifier model is loaded.";
    return false;
  }

  if (mHasNativeModel)
  {
    std::array<float, kNativeHandHiddenUnits> hidden{};
    for (std::size_t unit = 0; unit < kNativeHandHiddenUnits; ++unit)
    {
      float activation = mNativeModel.hiddenBiases[unit];
      const std::size_t weightOffset = unit * kMidiFeatureCount;
      for (std::size_t feature = 0; feature < kMidiFeatureCount; ++feature)
        activation += mNativeModel.inputWeights[weightOffset + feature] * features[feature];
      hidden[unit] = std::max(0.0f, activation);
    }

    std::array<float, 2> logits = mNativeModel.outputBiases;
    for (std::size_t label = 0; label < logits.size(); ++label)
    {
      const std::size_t weightOffset = label * kNativeHandHiddenUnits;
      for (std::size_t unit = 0; unit < hidden.size(); ++unit)
        logits[label] += mNativeModel.outputWeights[weightOffset + unit] * hidden[unit];
    }

    const float maxLogit = std::max(logits[0], logits[1]);
    const float right = std::exp(logits[0] - maxLogit);
    const float left = std::exp(logits[1] - maxLogit);
    const float total = right + left;
    if (!std::isfinite(total) || total <= std::numeric_limits<float>::min())
    {
      error = "The model returned invalid logits.";
      return false;
    }

    probabilities = {right / total, left / total};
    error.clear();
    return true;
  }

  const std::size_t inputCount = kMidiFeatureCount;
  const std::array<std::int64_t, 2> shape{
    1, static_cast<std::int64_t>(inputCount)};
  try
  {
    MidiFeatureVector inputFeatures = features;
    Ort::MemoryInfo memoryInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value input = Ort::Value::CreateTensor<float>(
      memoryInfo,
      inputFeatures.data(),
      inputCount,
      shape.data(),
      shape.size());
    const char* inputNames[] = {mInputName.c_str()};
    const char* outputNames[] = {mOutputName.c_str()};
    auto outputs = mSession->Run(Ort::RunOptions{nullptr}, inputNames, &input, 1, outputNames, 1);
    if (outputs.size() != 1 || !outputs[0].IsTensor())
    {
      error = "The model did not return one tensor output.";
      return false;
    }

    const float* logits = outputs[0].GetTensorData<float>();
    const float maxLogit = std::max(logits[0], logits[1]);
    const float right = std::exp(logits[0] - maxLogit);
    const float left = std::exp(logits[1] - maxLogit);
    const float total = right + left;
    if (!std::isfinite(total) || total <= std::numeric_limits<float>::min())
    {
      error = "The model returned invalid logits.";
      return false;
    }

    probabilities = {right / total, left / total};
    error.clear();
    return true;
  }
  catch (const Ort::Exception& exception)
  {
    error = exception.what();
    return false;
  }
}
}
