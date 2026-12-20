#include "IntelliSplit.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <new>
#include <string>
#include <utility>
#include <vector>

using namespace iplug;

namespace
{
constexpr std::uint32_t kPluginStateVersion = 1;
constexpr std::uint32_t kMaxPluginStateModelBytes = 64u * 1024u * 1024u;
constexpr char kPluginStateMagic[] = {'I', 'S', 'P', 'S'};
}

#if IPLUG_DSP
bool IntelliSplit::SerializeState(IByteChunk& chunk) const
{
	if (mNeuralModelBytes.size() > kMaxPluginStateModelBytes)
		return false;

	const std::uint32_t modelSize = static_cast<std::uint32_t>(mNeuralModelBytes.size());
	if (chunk.PutBytes(kPluginStateMagic, sizeof(kPluginStateMagic)) <= 0 ||
		chunk.Put(&kPluginStateVersion) <= 0 ||
		chunk.Put(&modelSize) <= 0)
		return false;
	if (modelSize > 0 &&
		chunk.PutBytes(mNeuralModelBytes.data(), static_cast<int>(modelSize)) <= 0)
		return false;

	return SerializeParams(chunk);
}

int IntelliSplit::UnserializeState(const IByteChunk& chunk, int startPos)
{
	char magic[sizeof(kPluginStateMagic)]{};
	std::uint32_t version = 0;
	std::uint32_t modelSize = 0;
	int position = chunk.GetBytes(magic, sizeof(magic), startPos);
	if (position < 0 || std::memcmp(magic, kPluginStateMagic, sizeof(magic)) != 0)
		return -1;
	position = chunk.Get(&version, position);
	if (position < 0 || version != kPluginStateVersion)
		return -1;
	position = chunk.Get(&modelSize, position);
	if (position < 0 || modelSize > kMaxPluginStateModelBytes ||
		chunk.Size() - position < static_cast<int>(modelSize) + kNumParams * static_cast<int>(sizeof(double)))
		return -1;

	std::vector<std::uint8_t> modelBytes;
	std::vector<std::uint8_t> workerModelBytes;
	try
	{
		modelBytes.resize(modelSize);
		if (modelSize > 0)
		{
			position = chunk.GetBytes(modelBytes.data(), static_cast<int>(modelSize), position);
			if (position < 0)
				return -1;

			intellisplit::NeuralSequenceModel sequenceModel;
			std::string modelError;
			if (!intellisplit::DeserializeNeuralSequenceModel(
				modelBytes.data(), modelBytes.size(), sequenceModel, modelError))
				return -1;
			workerModelBytes = modelBytes;
		}
	}
	catch (const std::bad_alloc&)
	{
		return -1;
	}

	const int paramsEnd = UnserializeParams(chunk, position);
	if (paramsEnd < 0)
		return -1;

	mNeuralModelBytes = std::move(modelBytes);
	if (workerModelBytes.empty())
		mNeuralInferenceWorker.RequestModelClear();
	else
		mNeuralInferenceWorker.RequestModelLoad(std::move(workerModelBytes));
	return paramsEnd;
}
#endif

bool IntelliSplit::SavePresetFile(const char* path)
{
	if (!path || !path[0])
		return false;

#if defined(WEB_API)
	mPendingPresetSavePath = path;
	SendArbitraryMsgFromUI(kWebSavePresetRequest);
	return true;
#else
	std::ofstream preset(std::filesystem::u8path(path), std::ios::out | std::ios::binary | std::ios::trunc);
	if (!preset)
		return false;

	preset << "INTELLISPLIT_PRESET 4\n" << std::setprecision(17);
	for (int paramIdx = 1; paramIdx < kNumParams; ++paramIdx)
	{
		if (paramIdx == kBarGraphControl)
			continue;
		preset << paramIdx << ' ' << GetParam(paramIdx)->Value() << '\n';
	}

	preset << "MODEL_BYTES " << mNeuralModelBytes.size() << '\n';
	if (!mNeuralModelBytes.empty())
		preset.write(reinterpret_cast<const char*>(mNeuralModelBytes.data()),
			static_cast<std::streamsize>(mNeuralModelBytes.size()));
	preset.flush();
	return preset.good();
#endif
}

bool IntelliSplit::LoadPresetFile(const char* path)
{
	if (!path || !path[0])
		return false;

#if defined(WEB_API)
	std::ifstream preset(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
	if (!preset)
		return false;
	const std::streamoff size = preset.tellg();
	if (size <= 0 ||
		static_cast<std::uint64_t>(size) > kMaxPluginStateModelBytes + 1024u)
		return false;

	std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
	preset.seekg(0, std::ios::beg);
	preset.read(reinterpret_cast<char*>(bytes.data()), size);
	if (!preset || preset.gcount() != size)
		return false;

	SendArbitraryMsgFromUI(
		kWebLoadPresetRequest, kNoTag, static_cast<int>(bytes.size()), bytes.data());
	return true;
#else
	std::ifstream preset(std::filesystem::u8path(path), std::ios::binary);
	if (!preset)
		return false;

	std::string signature;
	int version = 0;
	if (!(preset >> signature >> version) || signature != "INTELLISPLIT_PRESET" ||
		version != 4)
		return false;

	std::array<double, kNumParams> values{};
	for (int paramIdx = 1; paramIdx <= kCursorResistance; ++paramIdx)
	{
		if (paramIdx == kBarGraphControl)
			continue;

		int storedParamIdx = -1;
		double value = 0.0;
		if (!(preset >> storedParamIdx >> value) || storedParamIdx != paramIdx || !std::isfinite(value) ||
			GetParam(paramIdx)->Constrain(value) != value)
			return false;

		values[static_cast<std::size_t>(paramIdx)] = value;
	}

	std::vector<std::uint8_t> modelBytes;
	std::string modelMarker;
	std::uint64_t modelSize = 0;
	if (!(preset >> modelMarker >> modelSize) || modelMarker != "MODEL_BYTES" ||
		modelSize > kMaxPluginStateModelBytes)
		return false;

	char newline = 0;
	if (!preset.get(newline) || newline != '\n')
		return false;

	try
	{
		modelBytes.resize(static_cast<std::size_t>(modelSize));
	}
	catch (const std::bad_alloc&)
	{
		return false;
	}
	if (modelSize > 0)
	{
		preset.read(reinterpret_cast<char*>(modelBytes.data()),
			static_cast<std::streamsize>(modelBytes.size()));
		if (!preset || static_cast<std::uint64_t>(preset.gcount()) != modelSize)
			return false;

		try
		{
			intellisplit::NeuralSequenceModel sequenceModel;
			std::string modelError;
			if (!intellisplit::DeserializeNeuralSequenceModel(
				modelBytes.data(), modelBytes.size(), sequenceModel, modelError))
				return false;
		}
		catch (const std::bad_alloc&)
		{
			return false;
		}
	}

	char trailingByte = 0;
	if (preset.get(trailingByte) || !preset.eof())
		return false;

	std::vector<std::uint8_t> workerModelBytes;
	try
	{
		workerModelBytes = modelBytes;
	}
	catch (const std::bad_alloc&)
	{
		return false;
	}

	mNeuralModelBytes = std::move(modelBytes);
	if (workerModelBytes.empty())
		mNeuralInferenceWorker.RequestModelClear();
	else
		mNeuralInferenceWorker.RequestModelLoad(std::move(workerModelBytes));

	for (int paramIdx = 1; paramIdx < kNumParams; ++paramIdx)
	{
		if (paramIdx == kBarGraphControl)
			continue;
		SendParameterValueFromUI(paramIdx, GetParam(paramIdx)->ToNormalized(values[static_cast<std::size_t>(paramIdx)]));
	}

	OnRestoreState();
	return true;
#endif
}
