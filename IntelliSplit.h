#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "IBarGraphControl.h"
#include "SplitAlgorithm.h"
#include "ThreadSafeVector.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace intellisplit
{
constexpr int kNumKeys = static_cast<int>(kMidiNoteCount);
constexpr int kNumChannels = 16;
constexpr int kHandRange = 12;
constexpr int kUpdateIntervalMs = 1000 / PLUG_FPS;
constexpr int kDefaultSplit = (kNumKeys - 1) / 2;
constexpr float kChannelModeMix = 0.5f;
constexpr float kChannelModeLeft = 0.0f;
constexpr float kChannelModeRight = 1.0f;
constexpr int kDefaultMinimumNote = 24;
constexpr int kDefaultMaximumNote = 108;
constexpr int kInitialLeftChannel = 1;
constexpr int kInitialRightChannel = 2;
constexpr int kNumPresets = 1;
}

enum EParams
{
	kParamPSmooth = 1,
	kButtonGroup = 2,
	kOutputChannelSx = 3,
	kOutputChannelDx = 4,
	kBarGraphControl = 5,
	kSplit = 6,
	kTimeReset= 7,
	kOutputTrasSx = 8,
	kOutputTrasDx = 9,
	kOutputMin = 10,
	kOutputMax = 11,
	kParamRange = 12,
	kNumParams
};

enum EControlTags
{
	kNumCtrlTags
};

class IntelliSplit final : public iplug::Plugin
{
public:
	explicit IntelliSplit(const iplug::InstanceInfo& info);

#if IPLUG_DSP // http://bit.ly/2S64BDd
	void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
	void ProcessMidiMsg(const iplug::IMidiMsg& msg) override;
	void OnParamChange(int paramIdx, iplug::EParamSource source, int sampleOffset = -1) override;

private:
	using UISnapshot = IBarGraphSnapshot<intellisplit::kNumKeys>;

	static_assert(std::atomic<float>::is_always_lock_free, "UI activity publication must be lock-free");
	static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "UI snapshot sequencing must be lock-free");
	static_assert(std::atomic<bool>::is_always_lock_free, "UI commands must be lock-free");

	std::unique_ptr<intellisplit::ISplitAlgorithm> mSplitAlgorithm;
	IBarGraphControl<intellisplit::kNumKeys>* mBarGraphControl = nullptr;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotActivity;
	std::atomic<float> mUISnapshotSplitPoint{static_cast<float>(intellisplit::kDefaultSplit)};
	std::atomic<std::uint32_t> mUISnapshotSequence{0};
	std::atomic<bool> mCancelResetRequested{false};
	std::uint32_t mLastUISnapshotSequence = 0;
	bool mNeedsUISnapshot = false;

	void OnUIOpen() override;
	void OnUIClose() override;
	void OnIdle() override;
	void PublishUISnapshot();
	bool ReadUISnapshot(UISnapshot& snapshot, std::uint32_t& sequence) const;
	void ApplyPendingUICommands();

	std::uint8_t mChannelNoteByInputChannel[intellisplit::kNumChannels]{};
	ThreadSafeVector<std::uint8_t> mLeftNotes;
	ThreadSafeVector<std::uint8_t> mRightNotes;
	std::int64_t mResetDeadlineSample = 0;
	std::int64_t mCurrentSample = 0;
	std::int64_t mNextEvolveSample = 0;
	int mOldLeftChannel = intellisplit::kInitialLeftChannel;
	int mOldRightChannel = intellisplit::kInitialRightChannel;
	std::atomic<bool> mAllNotesOffFromUI{false};

	int TransposeNoteByOctaves(int note, int octaves) const;
	void SendAllNotesOffFromUI(int channel);
#endif
};
