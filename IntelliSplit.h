#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "IBarGraphControl.h"
#include "MidiTrainingCapture.h"
#include "MidiTrainingDatasetWorker.h"
#include "NeuralInferenceWorker.h"
#include "SplitAlgorithm.h"
#include "SmoothedDynamicSplitAlgorithm.h"
#include "ThreadSafeVector.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace iplug
{
namespace igraphics
{
class IVButtonControl;
}
}

namespace intellisplit
{
constexpr int kNumKeys = static_cast<int>(kMidiNoteCount);
constexpr int kNumChannels = 16;
constexpr int kNumAlgorithms = 2;
constexpr int kNumAlgorithmModes = 3;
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
class NeuralFallbackLedControl;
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
	kAlgorithm = 13,
	kNeuralLatency = 14,
	kGlobalSearch = 15,
	kNumParams = 16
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

	struct ScheduledNeuralEvent
	{
		std::uint64_t dueSample = 0;
		std::uint32_t requestId = 0;
		std::uint8_t channel = 0;
		std::uint8_t note = 0;
		std::uint8_t velocity = 0;
		bool noteOn = false;
		bool hasResult = false;
		bool hasClassification = false;
		intellisplit::TrainingHand hand = intellisplit::TrainingHand::Right;
	};

	enum class NeuralIndicatorEvent : std::uint8_t
	{
		None,
		Timeout,
		Uncertain
	};

	static constexpr std::size_t kNeuralScheduleCapacity = 2048;
	static_assert(std::atomic<float>::is_always_lock_free, "UI activity publication must be lock-free");
	static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "UI snapshot sequencing must be lock-free");
	static_assert(std::atomic<bool>::is_always_lock_free, "UI commands must be lock-free");

	std::array<std::unique_ptr<intellisplit::ISplitAlgorithm>, intellisplit::kNumAlgorithms> mSplitAlgorithms;
	intellisplit::ISplitAlgorithm* mSplitAlgorithm = nullptr;
	intellisplit::MidiTrainingCapture mTrainingCapture;
	intellisplit::MidiTrainingDatasetWorker mTrainingDatasetWorker;
	intellisplit::NeuralInferenceWorker mNeuralInferenceWorker;
	std::vector<std::uint8_t> mNeuralModelBytes;
	std::atomic<int> mPendingAlgorithmIndex{-1};
	std::atomic<bool> mPresetLoadPending{false};
	std::atomic<bool> mTrainingRoutingResetPending{false};
	std::atomic<std::uint32_t> mNeuralScheduleOverflows{0};
	std::atomic<NeuralIndicatorEvent> mPendingNeuralIndicator{NeuralIndicatorEvent::None};
	IBarGraphControl<intellisplit::kNumKeys>* mBarGraphControl = nullptr;
	iplug::igraphics::IControl* mTrainingStatusControl = nullptr;
	iplug::igraphics::IVButtonControl* mPauseCaptureButton = nullptr;
	iplug::igraphics::IControl* mDecayTimeControl = nullptr;
	iplug::igraphics::IControl* mNeuralLatencyControl = nullptr;
	iplug::igraphics::IControl* mGlobalSearchControl = nullptr;
	intellisplit::NeuralFallbackLedControl* mNeuralFallbackLedControl = nullptr;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotActivity;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotNeuralLeftActivity;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotNeuralRightActivity;
	std::atomic<float> mUISnapshotSplitPoint{static_cast<float>(intellisplit::kDefaultSplit)};
	std::atomic<std::uint32_t> mUISnapshotSequence{0};
	std::atomic<bool> mUISnapshotNeuralMode{false};
	std::array<float, intellisplit::kNumKeys> mNeuralLeftActivity{};
	std::array<float, intellisplit::kNumKeys> mNeuralRightActivity{};
	std::array<bool, intellisplit::kNumKeys> mNeuralLeftHeldNotes{};
	std::array<bool, intellisplit::kNumKeys> mNeuralRightHeldNotes{};
	std::atomic<bool> mCancelResetRequested{false};
	std::uint32_t mLastUISnapshotSequence = 0;
	std::array<ScheduledNeuralEvent, kNeuralScheduleCapacity> mNeuralSchedule{};
	std::size_t mNeuralScheduleHead = 0;
	std::size_t mNeuralScheduleCount = 0;
	std::uint32_t mNextNeuralRequestId = 1;
	std::uint32_t mNeuralSessionGeneration = 0;
	intellisplit::NeuralModelStatus mLastNeuralModelStatus = intellisplit::NeuralModelStatus::Empty;
	bool mNeuralMode = false;
	bool mNeedsUISnapshot = false;

	void OnUIOpen() override;
	void OnUIClose() override;
	void OnIdle() override;
	void OnRestoreState() override;
	void PublishUISnapshot();
	bool ReadUISnapshot(UISnapshot& snapshot, std::uint32_t& sequence) const;
	void DecayNeuralVisualization(float p) noexcept;
	void RecordNeuralVisualizationNoteOn(int note, bool leftHand) noexcept;
	void RecordNeuralVisualizationNoteOff(int note, bool leftHand) noexcept;
	void ResetNeuralVisualization() noexcept;
	void ApplyPendingUICommands();
	void ProcessMidiMsgImmediate(const iplug::IMidiMsg& msg, bool hasNeuralDecision = false,
		intellisplit::TrainingHand neuralHand = intellisplit::TrainingHand::Right,
		bool updateFallbackState = false);
	void DrainNeuralResults();
	void DispatchDueNeuralEvents(std::int64_t blockEnd, int nFrames);
	void SignalNeuralFallbackTimeout() noexcept;
	void SignalNeuralIndicator(NeuralIndicatorEvent indicator) noexcept;
	void RecordRoutingAssignment(int channel, intellisplit::MidiNote note,
		intellisplit::HandAssignment assignment) noexcept;
	bool PopRoutingAssignment(int channel, intellisplit::MidiNote note,
		intellisplit::HandAssignment& assignment) noexcept;
	bool ScheduleNeuralNote(int msgType, int note, int velocity, int channel,
		std::uint64_t sampleTime, std::uint32_t requestId);
	void UpdateNeuralControls();
	void StartTrainingCapture(intellisplit::TrainingHand hand);
	void ToggleTrainingCapturePause();
	void StopTrainingCapture();
	void StartNativeTraining();
	void ExportTrainingDataset(const char* path);
	void ImportTrainingDataset(const char* path);
	void RefreshTrainingStatus();
	void UpdateChannelModeButtons();
	bool SavePresetFile(const char* path) const;
	bool LoadPresetFile(const char* path);

	iplug::igraphics::IVButtonControl* mLeftModeButton = nullptr;
	iplug::igraphics::IVButtonControl* mMixModeButton = nullptr;
	iplug::igraphics::IVButtonControl* mRightModeButton = nullptr;
	std::uint8_t mChannelNoteByInputChannel[intellisplit::kNumChannels]{};
	static constexpr std::size_t kMaxRoutingAssignmentsPerNote = 64;
	std::array<
		std::array<std::array<intellisplit::HandAssignment, kMaxRoutingAssignmentsPerNote>,
			intellisplit::kNumKeys>,
		intellisplit::kNumChannels> mRoutingAssignments{};
	std::array<
		std::array<std::uint32_t, intellisplit::kNumKeys>,
		intellisplit::kNumChannels> mRoutingAssignmentCounts{};
	std::array<
		std::array<std::uint32_t, intellisplit::kNumKeys>,
		intellisplit::kNumChannels> mRoutingAssignmentHeads{};
	ThreadSafeVector<std::uint8_t> mLeftNotes;
	ThreadSafeVector<std::uint8_t> mRightNotes;
	ThreadSafeVector<std::uint8_t> mBothNotes;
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
