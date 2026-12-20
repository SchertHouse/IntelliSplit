#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "IBarGraphControl.h"
#include "MidiTrainingCapture.h"
#include "MidiTrainingDatasetWorker.h"
#include "NeuralInferenceWorker.h"
#include "NeuralSplitCursor.h"
#include "SplitAlgorithm.h"
#include "SmoothedDynamicSplitAlgorithm.h"
#include "MidiRoutingLedger.h"

#include <array>
#include <atomic>
#include <cstddef>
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
class NeuralStatusLedControl;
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
	kCursorResistance = 16,
	kNumParams = 17
};

enum EControlTags
{
	kNumCtrlTags
};

enum EWebMessageTags
{
	kWebStartTrainingCapture = 100,
	kWebToggleTrainingCapturePause,
	kWebStopTrainingCapture,
	kWebStartTraining,
	kWebClearTrainingData,
	kWebExportTrainingCsv,
	kWebImportTrainingCsv,
	kWebExportTrainingCsvResult,
	kWebSavePresetRequest,
	kWebSavePresetResult,
	kWebLoadPresetRequest,
	kWebMidiOutputMessage,
	kWebStatusMessage
};

class IntelliSplit final : public iplug::Plugin
{
public:
	explicit IntelliSplit(const iplug::InstanceInfo& info);

#if IPLUG_DSP // http://bit.ly/2S64BDd
	bool SerializeState(iplug::IByteChunk& chunk) const override;
	int UnserializeState(const iplug::IByteChunk& chunk, int startPos) override;
	void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
	void ProcessMidiMsg(const iplug::IMidiMsg& msg) override;
	void OnParamChange(int paramIdx, iplug::EParamSource source, int sampleOffset = -1) override;
#if defined(WAM_API)
	bool SendMidiMsg(const iplug::IMidiMsg& msg) override;
#endif
#endif
#if defined(IPLUG_EDITOR) && IPLUG_EDITOR
	void OnParamChangeUI(int paramIdx, iplug::EParamSource source) override;
#endif
#if defined(WEB_API)
	void OnParentWindowResize(int width, int height) override;
#endif

#if IPLUG_DSP || (defined(IPLUG_EDITOR) && IPLUG_EDITOR)
private:
	bool OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData) override;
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
		bool hasTrajectory = false;
		float trajectorySplitPoint = 0.0f;
		intellisplit::TrainingHand hand = intellisplit::TrainingHand::Right;
	};

	using RoutingAssignment = intellisplit::MidiRoutingAssignment;
	struct NeuralRequestLookupEntry
	{
		std::uint32_t requestId = 0;
		std::size_t scheduleIndex = 0;
	};

	enum class NeuralIndicatorEvent : std::uint8_t
	{
		None,
		Timeout,
		Uncertain
	};

	static constexpr std::size_t kNeuralScheduleCapacity = 2048;
	static constexpr std::size_t kNeuralRequestLookupCapacity = 8192;
	static constexpr std::size_t kDynamicAlgorithmIndex = 0;
	static constexpr std::size_t kSmoothDynamicAlgorithmIndex = 1;
	static constexpr int kNeuralAlgorithmIndex = intellisplit::kNumAlgorithms;
	static constexpr std::uint32_t kReleaseLeftHand = 1u;
	static constexpr std::uint32_t kReleaseRightHand = 2u;
	static constexpr std::size_t kHeldNoteMaskWords =
		(static_cast<std::size_t>(intellisplit::kNumKeys) + 31) / 32;
	static_assert(std::atomic<float>::is_always_lock_free, "UI activity publication must be lock-free");
	static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
		"UI snapshot sequencing and held-note masks must be lock-free");
	static_assert(std::atomic<int>::is_always_lock_free, "Output channel tracking must be lock-free");
	static_assert(std::atomic<bool>::is_always_lock_free, "UI commands must be lock-free");
	static_assert((kNeuralRequestLookupCapacity & (kNeuralRequestLookupCapacity - 1)) == 0,
		"Neural request lookup capacity must be a power of two");
	static_assert(kSmoothDynamicAlgorithmIndex + 1 == intellisplit::kNumAlgorithms,
		"Smooth Dynamic index must match the configured algorithms");

	std::array<std::unique_ptr<intellisplit::ISplitAlgorithm>, intellisplit::kNumAlgorithms> mSplitAlgorithms;
	intellisplit::ISplitAlgorithm* mSplitAlgorithm = nullptr;
	std::atomic<float> mSmoothingCoefficient{1.f};
	intellisplit::MidiTrainingCapture mTrainingCapture;
	intellisplit::MidiTrainingDatasetWorker mTrainingDatasetWorker;
	intellisplit::NeuralInferenceWorker mNeuralInferenceWorker;
	std::vector<std::uint8_t> mNeuralModelBytes;
	std::atomic<int> mPendingAlgorithmIndex{-1};
	std::atomic<bool> mPresetLoadPending{false};
	std::atomic<bool> mTrainingRoutingResetPending{false};
	std::uint16_t mLastNoteOutputChannelMask = 0;
	std::atomic<std::uint32_t> mPendingHandNoteReleases{0};
	std::atomic<std::uint32_t> mNeuralScheduleOverflows{0};
	std::atomic<std::uint32_t> mRoutingAssignmentOverflows{0};
	std::atomic<NeuralIndicatorEvent> mPendingNeuralIndicator{NeuralIndicatorEvent::None};
	IBarGraphControl<intellisplit::kNumKeys>* mBarGraphControl = nullptr;
	iplug::igraphics::IControl* mTrainingStatusControl = nullptr;
	iplug::igraphics::IVButtonControl* mPauseCaptureButton = nullptr;
	iplug::igraphics::IControl* mMinimumNoteControl = nullptr;
	iplug::igraphics::IControl* mDecayTimeControl = nullptr;
	iplug::igraphics::IControl* mNeuralLatencyControl = nullptr;
	iplug::igraphics::IControl* mHandReachControl = nullptr;
	iplug::igraphics::IControl* mCursorResistanceControl = nullptr;
	iplug::igraphics::IControl* mResetControl = nullptr;
	iplug::igraphics::IControl* mMaximumNoteControl = nullptr;
	iplug::igraphics::IControl* mGlobalSearchControl = nullptr;
	intellisplit::NeuralStatusLedControl* mNeuralStatusLedControl = nullptr;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotActivity;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotNeuralLeftActivity;
	std::array<std::atomic<float>, intellisplit::kNumKeys> mUISnapshotNeuralRightActivity;
	std::array<std::atomic<std::uint32_t>, kHeldNoteMaskWords> mUISnapshotLeftHeldNoteMasks;
	std::array<std::atomic<std::uint32_t>, kHeldNoteMaskWords> mUISnapshotRightHeldNoteMasks;
	std::array<std::atomic<std::uint32_t>, kHeldNoteMaskWords> mUISnapshotBothHeldNoteMasks;
	std::atomic<float> mUISnapshotSplitPoint{static_cast<float>(intellisplit::kDefaultSplit)};
	std::atomic<std::uint32_t> mUISnapshotSequence{0};
	std::atomic<bool> mUISnapshotNeuralMode{false};
	std::atomic<bool> mUISnapshotNeuralInterpolating{false};
	std::array<float, intellisplit::kNumKeys> mNeuralLeftActivity{};
	std::array<float, intellisplit::kNumKeys> mNeuralRightActivity{};
	std::array<bool, intellisplit::kNumKeys> mNeuralLeftHeldNotes{};
	std::array<bool, intellisplit::kNumKeys> mNeuralRightHeldNotes{};
	intellisplit::NeuralSplitCursor mNeuralSplitCursor;
	bool mNeuralInterpolationActive = false;
	std::atomic<bool> mCancelResetRequested{false};
	std::uint32_t mLastUISnapshotSequence = 0;
	std::array<ScheduledNeuralEvent, kNeuralScheduleCapacity> mNeuralSchedule{};
	std::array<NeuralRequestLookupEntry, kNeuralRequestLookupCapacity> mNeuralRequestLookup{};
	std::size_t mNeuralScheduleHead = 0;
	std::size_t mNeuralScheduleCount = 0;
	std::uint32_t mNextNeuralRequestId = 1;
	std::uint32_t mNeuralSessionGeneration = 0;
	intellisplit::NeuralModelStatus mLastNeuralModelStatus = intellisplit::NeuralModelStatus::Empty;
	bool mNeuralMode = false;
	bool mNeedsUISnapshot = false;
	std::string mLastWebTrainingStatus;
	std::string mPendingCsvExportPath;
	std::string mPendingPresetSavePath;
#if defined(WAM_API)
	static constexpr std::uint32_t kWebMidiQueueCapacity = 1024;
	std::array<iplug::IMidiMsg, kWebMidiQueueCapacity> mWebMidiOutputQueue{};
	std::atomic<std::uint32_t> mWebMidiOutputWrite{0};
	std::atomic<std::uint32_t> mWebMidiOutputRead{0};
	std::atomic<bool> mWebMidiOutputPanicPending{false};
	void FlushWebMidiOutput() noexcept;
#endif

#if IPLUG_DSP
	void OnUIOpen() override;
	void OnUIClose() override;
	void OnIdle() override;
	void OnRestoreState() override;
#endif
	void PublishUISnapshot();
	bool ReadUISnapshot(UISnapshot& snapshot, std::uint32_t& sequence) const;
	void DecayNeuralVisualization(float p) noexcept;
	void RecordNeuralVisualizationNoteOn(int note, bool leftHand) noexcept;
	void RecordNeuralVisualizationNoteOff(int note, bool leftHand) noexcept;
	void ResetNeuralVisualization() noexcept;
	void UpdateNeuralSplitCursor(int note, intellisplit::TrainingHand hand) noexcept;
	intellisplit::TrainingHand AssignNeuralInterpolatedNote(
		int note, bool hasTrajectory = false, float trajectorySplitPoint = 0.0f) noexcept;
	void ApplyPendingUICommands();
	void UpdateSmoothingCoefficient() noexcept;
	intellisplit::SplitParameters GetSplitParameters() const;
	void ProcessMidiMsgImmediate(const iplug::IMidiMsg& msg, bool hasNeuralDecision = false,
		intellisplit::TrainingHand neuralHand = intellisplit::TrainingHand::Right);
	void DrainNeuralResults();
	void DispatchDueNeuralEvents(std::int64_t blockEnd, int nFrames);
	void SignalNeuralTimeout() noexcept;
	void SignalNeuralIndicator(NeuralIndicatorEvent indicator) noexcept;
	void QueueHandNoteRelease(bool leftHand) noexcept;
	void ReleaseTrackedOutputNotes() noexcept;
	void ReleaseTrackedOutputNotesForHand(bool leftHand);
	bool ScheduleNeuralNote(int msgType, int note, int velocity, int channel,
		std::uint64_t sampleTime, std::uint32_t requestId);
	void UpdateNeuralControls();
	void LayoutTopRowControls();
	void StartTrainingCapture(intellisplit::TrainingHand hand);
	void ToggleTrainingCapturePause();
	void StopTrainingCapture();
	void StartNativeTraining();
	void ExportTrainingDataset(const char* path);
	void ImportTrainingDataset(const char* path);
	void RefreshTrainingStatus();
	void UpdateChannelModeButtons();
	void ShowUIMessage(const char* message, const char* title);
	bool SavePresetFile(const char* path);
	bool LoadPresetFile(const char* path);

	iplug::igraphics::IVButtonControl* mLeftModeButton = nullptr;
	iplug::igraphics::IVButtonControl* mMixModeButton = nullptr;
	iplug::igraphics::IVButtonControl* mRightModeButton = nullptr;
	intellisplit::MidiRoutingLedger mMidiRouting;
	std::int64_t mResetDeadlineSample = 0;
	std::int64_t mCurrentSample = 0;
	std::int64_t mNextEvolveSample = 0;
	bool mNeuralResetPending = false;

	int TransposeNoteByOctaves(int note, int octaves) const;
#endif
};
