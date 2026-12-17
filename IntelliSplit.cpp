#include "IntelliSplit.h"
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "ILEDControl.h"
#include "Utils.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <new>
#include <string>

using namespace iplug;
using namespace iplug::igraphics;

namespace
{
constexpr int kMaxOctaveShift = intellisplit::kNumKeys / 12;
constexpr std::uint32_t kPluginStateVersion = 1;
constexpr std::uint32_t kMaxPluginStateModelBytes = 64u * 1024u * 1024u;
constexpr char kPluginStateMagic[] = {'I', 'S', 'P', 'S'};

int NormalizedMidiStatus(const IMidiMsg& msg)
{
	const int status = msg.StatusMsg();
	return status == IMidiMsg::kNoteOn && msg.Velocity() == 0
		? IMidiMsg::kNoteOff
		: status;
}

std::uint16_t MidiOutputChannelsMask(const intellisplit::MidiRoutingAssignment& assignment)
{
	std::uint16_t mask = 0;
	if (assignment.left.active)
		mask |= static_cast<std::uint16_t>(1u << assignment.left.channel);
	if (assignment.right.active)
		mask |= static_cast<std::uint16_t>(1u << assignment.right.channel);
	return mask;
}

class IntelliSplitFaceplateControl final : public IControl
{
public:
	explicit IntelliSplitFaceplateControl(const IRECT& bounds)
		: IControl(bounds)
	{
	}

	void Draw(IGraphics& g) override
	{
		const IColor background(255, 24, 29, 34);
		const IColor header(255, 31, 38, 44);
		const IColor surface(255, 39, 46, 52);
		const IColor graphSurface(255, 29, 35, 40);
		const IColor border(255, 76, 86, 93);
		const IColor divider(255, 63, 72, 79);
		const IColor accent(255, 230, 143, 55);
		const IColor title(255, 232, 236, 238);
		const IColor muted(255, 142, 153, 160);

		g.FillRect(background, mRECT);
		g.FillRoundRect(background, IRECT(mRECT.L + 4.f, mRECT.T + 3.f, mRECT.R - 4.f, mRECT.B - 4.f), 5.f);
		g.DrawRoundRect(border, IRECT(mRECT.L + 4.f, mRECT.T + 3.f, mRECT.R - 4.f, mRECT.B - 4.f), 5.f);
		g.FillRect(header, IRECT(mRECT.L + 5.f, mRECT.T + 4.f, mRECT.R - 5.f, mRECT.T + 39.f));

		g.FillRoundRect(surface, IRECT(mRECT.L + 10.f, mRECT.T + 42.f, mRECT.R - 10.f, mRECT.T + 109.f), 3.f);
		g.FillRoundRect(surface, IRECT(mRECT.L + 10.f, mRECT.T + 113.f, mRECT.R - 10.f, mRECT.T + 166.f), 3.f);
		g.FillRoundRect(surface, IRECT(mRECT.L + 10.f, mRECT.T + 170.f, mRECT.R - 10.f, mRECT.T + 223.f), 3.f);
		g.FillRoundRect(surface, IRECT(mRECT.L + 10.f, mRECT.T + 227.f, mRECT.R - 10.f, mRECT.T + 263.f), 3.f);
		g.FillRoundRect(surface, IRECT(mRECT.L + 10.f, mRECT.T + 267.f, mRECT.R - 10.f, mRECT.T + 335.f), 3.f);
		g.FillRoundRect(graphSurface, IRECT(mRECT.L + 10.f, mRECT.T + 339.f, mRECT.R - 10.f, mRECT.B - 7.f), 3.f);

		g.DrawLine(divider, mRECT.L + 10.f, mRECT.T + 111.f, mRECT.R - 10.f, mRECT.T + 111.f);
		g.DrawLine(divider, mRECT.L + 10.f, mRECT.T + 168.f, mRECT.R - 10.f, mRECT.T + 168.f);
		g.DrawLine(divider, mRECT.L + 10.f, mRECT.T + 225.f, mRECT.R - 10.f, mRECT.T + 225.f);
		g.DrawLine(divider, mRECT.L + 10.f, mRECT.T + 265.f, mRECT.R - 10.f, mRECT.T + 265.f);

		g.DrawText(IText(17.f, title, nullptr, EAlign::Near, EVAlign::Middle),
			"INTELLISPLIT", IRECT(mRECT.L + 15.f, mRECT.T + 2.f, mRECT.L + 205.f, mRECT.T + 23.f));
		g.DrawText(IText(11.f, muted, nullptr, EAlign::Near, EVAlign::Middle),
			"MIDI PERFORMANCE PROCESSOR", IRECT(mRECT.L + 16.f, mRECT.T + 23.f, mRECT.L + 250.f, mRECT.T + 38.f));
		g.DrawText(IText(10.f, muted, nullptr, EAlign::Near, EVAlign::Middle),
			"SPLIT ALGORITHM", IRECT(mRECT.L + 16.f, mRECT.T + 227.f, mRECT.L + 160.f, mRECT.T + 240.f));
		g.DrawText(IText(11.f, accent, nullptr, EAlign::Near, EVAlign::Middle),
			"NOTE ACTIVITY", IRECT(mRECT.L + 16.f, mRECT.T + 339.f, mRECT.L + 125.f, mRECT.T + 356.f));
		g.DrawText(IText(11.f, muted, nullptr, EAlign::Far, EVAlign::Middle),
			"128 KEYS", IRECT(mRECT.R - 110.f, mRECT.T + 339.f, mRECT.R - 16.f, mRECT.T + 356.f));
	}

	bool IsHit(float, float) const override { return false; }
};

class MomentaryButtonControl final : public IVButtonControl
{
public:
	using IVButtonControl::IVButtonControl;

	void OnMouseDown(float x, float y, const IMouseMod&) override
	{
		mPressed = IsHit(x, y);
		SetValue(mPressed ? 1.0 : 0.0);
		SetDirty(false);
	}

	void OnMouseUp(float x, float y, const IMouseMod&) override
	{
		const bool invokeAction = mPressed && IsHit(x, y);
		mPressed = false;
		SetValue(0.0);
		SetDirty(false);

		if (invokeAction && GetActionFunction())
			GetActionFunction()(this);
	}

private:
	bool mPressed = false;
};

class GlobalSearchToggleControl final : public IVToggleControl
{
public:
	using IVToggleControl::IVToggleControl;

	void Draw(IGraphics& g) override
	{
		const float boxSize = 14.f;
		const IRECT boxRect = IRECT(
			mRECT.R - 2.f - boxSize, mRECT.MH() - boxSize * 0.5f,
			mRECT.R - 2.f, mRECT.MH() + boxSize * 0.5f);
		const IColor frame(255, 145, 154, 160);
		const IColor fill(255, 156, 71, 20);
		g.FillRoundRect(GetValue() > 0.5 ? fill : IColor(255, 39, 46, 52),
			boxRect, 2.f);
		g.DrawRoundRect(frame, boxRect, 2.f, nullptr, 1.f);
		if (GetValue() > 0.5)
		{
			g.DrawLine(IColor(255, 255, 250, 240),
				boxRect.L + 3.f, boxRect.MH(), boxRect.MW() - 1.f, boxRect.B - 3.f,
				nullptr, 1.5f);
			g.DrawLine(IColor(255, 255, 250, 240),
				boxRect.MW() - 1.f, boxRect.B - 3.f, boxRect.R - 3.f, boxRect.T + 3.f,
				nullptr, 1.5f);
		}
		g.DrawText(IText(10.f, IColor(255, 163, 173, 179), nullptr,
			EAlign::Far, EVAlign::Middle), "GLOBAL",
			IRECT(mRECT.L + 2.f, mRECT.T, boxRect.L - 2.f, mRECT.B));
	}
};

class TrainingStatusControl final : public IControl
{
public:
	TrainingStatusControl(const IRECT& bounds, const intellisplit::MidiTrainingCapture& capture,
		const intellisplit::MidiTrainingDatasetWorker& worker,
		const intellisplit::NeuralInferenceWorker& neuralWorker,
		const std::atomic<std::uint32_t>& scheduleOverflows,
		const std::atomic<std::uint32_t>& routingOverflows)
		: IControl(bounds)
		, mCapture(capture)
		, mWorker(worker)
		, mNeuralWorker(neuralWorker)
		, mScheduleOverflows(scheduleOverflows)
		, mRoutingOverflows(routingOverflows)
	{
	}

	void Draw(IGraphics& g) override
	{
		const IColor color(255, 163, 173, 179);
		intellisplit::TrainingHand hand = intellisplit::TrainingHand::Right;
		char status[40] = "IDLE";
		if (mWorker.HasFailed())
			std::snprintf(status, sizeof(status), "MEMORY ERROR");
		else if (mWorker.TrainingState() == intellisplit::DatasetTrainingState::Queued)
			std::snprintf(status, sizeof(status), "TRAIN QUEUED");
		else if (mWorker.TrainingState() == intellisplit::DatasetTrainingState::Training)
			std::snprintf(status, sizeof(status), "TRAIN %u%%", mWorker.TrainingProgress());
		else if (mWorker.TrainingState() == intellisplit::DatasetTrainingState::Failed)
			std::snprintf(status, sizeof(status), "TRAIN ERROR");
		else if (mCapture.IsPaused())
			std::snprintf(status, sizeof(status), "PAUSED");
		else if (mCapture.CurrentHand(hand) && mCapture.IsCapturing())
			std::snprintf(status, sizeof(status), "%s",
				hand == intellisplit::TrainingHand::Right ? "RIGHT" :
				hand == intellisplit::TrainingHand::Left ? "LEFT" : "FULL");
		else if (mWorker.TrainingState() == intellisplit::DatasetTrainingState::Ready)
			std::snprintf(status, sizeof(status), "MODEL READY");

		char text[128];
		const char* modelStatus = "ML OFF";
		switch (mNeuralWorker.ModelStatus())
		{
		case intellisplit::NeuralModelStatus::Loading:
			modelStatus = "ML LOAD";
			break;
		case intellisplit::NeuralModelStatus::Ready:
			modelStatus = "ML READY";
			break;
		case intellisplit::NeuralModelStatus::Failed:
			modelStatus = "ML ERROR";
			break;
		default:
			break;
		}
		if (mNeuralWorker.ProgressLogFailed())
			modelStatus = "LOG ERROR";
		else if (mNeuralWorker.ProgressLogReady() &&
			mNeuralWorker.ModelStatus() == intellisplit::NeuralModelStatus::Ready)
			modelStatus = "ML READY + LOG";
		const std::uint64_t dropped = static_cast<std::uint64_t>(mCapture.DroppedEvents()) +
			mWorker.DroppedExamples() + mNeuralWorker.DroppedEvents() +
			mNeuralWorker.DroppedResults() + mNeuralWorker.DroppedProgressLogRecords() +
			mScheduleOverflows.load(std::memory_order_relaxed) +
			mRoutingOverflows.load(std::memory_order_relaxed);
		std::snprintf(text, sizeof(text), "%s | %zu | warn %llu | %s",
			status, mWorker.ExampleCount(), static_cast<unsigned long long>(dropped), modelStatus);
		const IRECT textRect = IRECT(
			mRECT.L + 2.f, mRECT.MH() - 6.f, mRECT.R, mRECT.MH() + 6.f);
		g.DrawText(IText(10.f, color, nullptr, EAlign::Near, EVAlign::Middle),
			text, textRect);
	}

	bool IsHit(float, float) const override { return false; }

private:
	const intellisplit::MidiTrainingCapture& mCapture;
	const intellisplit::MidiTrainingDatasetWorker& mWorker;
	const intellisplit::NeuralInferenceWorker& mNeuralWorker;
	const std::atomic<std::uint32_t>& mScheduleOverflows;
	const std::atomic<std::uint32_t>& mRoutingOverflows;
};
}

namespace intellisplit
{
class NeuralStatusLedControl final : public ILEDControl
{
public:
	explicit NeuralStatusLedControl(const IRECT& bounds)
		: ILEDControl(bounds, 0.f)
	{
	}

	void Pulse(bool timedOut)
	{
		mTimedOut = timedOut;
		ILEDControl::TriggerWithDecay(1500);
	}

	void Draw(IGraphics& g) override
	{
		const float intensity = std::clamp(static_cast<float>(GetValue()), 0.f, 1.f);
		const IRECT lens = mRECT.GetPadded(2.f);
		g.FillEllipse(IColor(255, 52, 22, 18), mRECT);
		if (intensity > 0.f)
		{
			const int alpha = static_cast<int>(intensity * 255.f);
			const IColor color = mTimedOut
				? IColor(alpha, 255, 24, 20)
				: IColor(alpha, 255, 190, 0);
			g.FillEllipse(color, lens);
		}
		g.DrawEllipse(IColor(255, 12, 14, 16), lens, nullptr, 1.f);
	}

	bool IsHit(float, float) const override { return false; }

private:
	bool mTimedOut = true;
};
}

IntelliSplit::IntelliSplit(const InstanceInfo& info)
	: Plugin(info, MakeConfig(kNumParams, intellisplit::kNumPresets))
	, mSplitAlgorithms{std::make_unique<intellisplit::DynamicSplitAlgorithm>(),
		std::make_unique<intellisplit::SmoothedDynamicSplitAlgorithm>()}
	, mSplitAlgorithm(mSplitAlgorithms[kDynamicAlgorithmIndex].get())
	, mTrainingDatasetWorker(mTrainingCapture)
	, mNeuralInferenceWorker()
{
	for (std::size_t i = 0; i < intellisplit::kNumKeys; ++i)
	{
		mUISnapshotActivity[i].store(0.0f, std::memory_order_relaxed);
		mUISnapshotNeuralLeftActivity[i].store(0.0f, std::memory_order_relaxed);
		mUISnapshotNeuralRightActivity[i].store(0.0f, std::memory_order_relaxed);
	}
	for (std::size_t i = 0; i < kHeldNoteMaskWords; ++i)
	{
		mUISnapshotLeftHeldNoteMasks[i].store(0, std::memory_order_relaxed);
		mUISnapshotRightHeldNoteMasks[i].store(0, std::memory_order_relaxed);
		mUISnapshotBothHeldNoteMasks[i].store(0, std::memory_order_relaxed);
	}

	GetParam(kParamPSmooth)->InitDouble("Decay Time", 500., 0., 10000., 1., "ms");
	UpdateSmoothingCoefficient();
	GetParam(kTimeReset)->InitDouble("Reset", 3000., 0., 10000., 1., "ms");

	GetParam(kOutputChannelSx)->InitInt("Out Channel 1", intellisplit::kInitialLeftChannel, 1, intellisplit::kNumChannels);
	GetParam(kOutputChannelDx)->InitInt("Out Channel 2", intellisplit::kInitialRightChannel, 1, intellisplit::kNumChannels);

	GetParam(kOutputTrasSx)->InitInt("Octave 1", 0, -kMaxOctaveShift, kMaxOctaveShift);
	GetParam(kOutputTrasDx)->InitInt("Octave 2", 0, -kMaxOctaveShift, kMaxOctaveShift);

	GetParam(kOutputMin)->InitInt("Min", intellisplit::kDefaultMinimumNote, 0, intellisplit::kNumKeys - 1);
	GetParam(kOutputMax)->InitInt("Max", intellisplit::kDefaultMaximumNote, 0, intellisplit::kNumKeys - 1);

	GetParam(kSplit)->InitInt("Split Note Number", intellisplit::kDefaultSplit, 0, intellisplit::kNumKeys - 1);

	GetParam(kButtonGroup)->InitInt("Channel Mode", 0, -1, 1);

	GetParam(kParamRange)->InitDouble("Hand Reach (ST)", intellisplit::kHandRange, 0., 24., 1., "");
	GetParam(kAlgorithm)->InitEnum("Split Algorithm", 0, {"Dynamic", "Smooth Dynamic", "Neural"});
	GetParam(kNeuralLatency)->InitDouble("Neural Latency", 12., 0., 100., 1., "ms");
	GetParam(kGlobalSearch)->InitBool("Global Search", true);
	GetParam(kCursorResistance)->InitDouble("Cursor Resistance", 0., 0., 100., 1., "%");
	mNeuralInferenceWorker.SetGlobalSearchEnabled(true);
	mSplitAlgorithm->Reset(static_cast<float>(GetParam(kSplit)->Value()));

#if IPLUG_DSP
	SetTailSize(4410000);
#endif

#if IPLUG_EDITOR // http://bit.ly/2S64BDd
	mMakeGraphicsFunc = [&]() {
		return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
		};

	mLayoutFunc = [&](IGraphics* pGraphics) {

		pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN);
		pGraphics->AttachPanelBackground(IColor(255, 24, 29, 34));

		const IRECT bounds = pGraphics->GetBounds();
		pGraphics->AttachControl(new IntelliSplitFaceplateControl(bounds));

		const IColor panelColor(255, 39, 46, 52);
		const IColor offColor(255, 93, 104, 111);
		const IColor activeColor(255, 230, 143, 55);
		const IColor frameColor(255, 99, 110, 117);
		const IColor highlightColor(255, 255, 188, 94);
		const IColor shadowColor(60, 0, 0, 0);
		const IColor secondaryColor(255, 64, 164, 151);
		const IColor tertiaryColor(255, 195, 205, 209);
		const IColor pointerColor(255, 232, 224, 199);
		const IColor knobTrackColor(255, 255, 175, 70);
		const IText labelText(12.f, IColor(255, 163, 173, 179), nullptr, EAlign::Center, EVAlign::Middle);
		const IText valueText(13.f, IColor(255, 232, 236, 238), nullptr, EAlign::Center, EVAlign::Middle);
		const IText numberValueText(16.f, IColor(255, 242, 245, 246), nullptr, EAlign::Center, EVAlign::Middle);
		const IText buttonValueText(16.f, IColor(255, 255, 250, 240), nullptr, EAlign::Center, EVAlign::Middle);
		const IVStyle hardwareStyle = DEFAULT_STYLE
			.WithColor(kBG, panelColor)
			.WithColor(kFG, offColor)
			.WithColor(kPR, activeColor)
			.WithColor(kFR, frameColor)
			.WithColor(kHL, highlightColor)
			.WithColor(kSH, shadowColor)
			.WithColor(kX1, activeColor)
			.WithColor(kX2, secondaryColor)
			.WithColor(kX3, tertiaryColor)
			.WithLabelText(labelText)
			.WithValueText(valueText)
			.WithRoundness(0.16f)
			.WithFrameThickness(1.f)
			.WithDrawShadows(false);
		const IVStyle knobStyle = hardwareStyle
			.WithColor(kFR, pointerColor)
			.WithColor(kX1, knobTrackColor);
		const IVStyle numberBoxStyle = hardwareStyle.WithValueText(numberValueText);
		const IVStyle buttonStyle = hardwareStyle
			.WithColor(kPR, IColor(255, 156, 71, 20))
			.WithValueText(buttonValueText);
		const IVStyle compactButtonStyle = buttonStyle.WithValueText(
			IText(10.f, IColor(255, 255, 250, 240), nullptr, EAlign::Center, EVAlign::Middle));

		const float margin = 12.f;
		const float innerWidth = bounds.W() - 2.f * margin;
		const float topRowY = bounds.T + 44.f;
		const float knobHeight = 62.f;
		const float numberHeight = 50.f;

		float controlX = bounds.L + margin;
		const float topControlGap = 4.f;
		const float minMaxWidth = 44.f;
		const IRECT minRect = IRECT::MakeXYWH(controlX, topRowY + 6.f, minMaxWidth, numberHeight);
		controlX = minRect.R + topControlGap;
		const IRECT decayRect = IRECT::MakeXYWH(controlX, topRowY, 64.f, knobHeight);
		controlX = decayRect.R + topControlGap;
		const IRECT cursorResistanceRect = IRECT::MakeXYWH(controlX, topRowY, 64.f, knobHeight);
		controlX = cursorResistanceRect.R + topControlGap;
		const IRECT neuralLatencyRect = IRECT::MakeXYWH(controlX, topRowY, 64.f, knobHeight);
		controlX = neuralLatencyRect.R + topControlGap;
		const IRECT rangeRect = IRECT::MakeXYWH(controlX, topRowY, 68.f, knobHeight);
		controlX = rangeRect.R + topControlGap;
		const IRECT resetRect = IRECT::MakeXYWH(controlX, topRowY, 50.f, knobHeight);
		controlX = resetRect.R + topControlGap;
		const IRECT maxRect = IRECT::MakeXYWH(controlX, topRowY + 6.f, 50.f, numberHeight);
		const IRECT neuralStatusLedRect = IRECT::MakeXYWH(
			neuralLatencyRect.R - 14.f, neuralLatencyRect.B - 14.f, 12.f, 12.f);

		pGraphics->AttachControl(new IVNumberBoxControl(minRect, kOutputMin, nullptr, "MIN", numberBoxStyle, true, intellisplit::kDefaultMinimumNote, 0, intellisplit::kNumKeys - 1, "%0.0f", false));
		auto decayTimeKnob = new IVKnobControl(decayRect, kParamPSmooth, "DECAY TIME", knobStyle);
		decayTimeKnob->SetPointerThickness(3.5f);
		mDecayTimeControl = decayTimeKnob;
		pGraphics->AttachControl(decayTimeKnob);
		auto cursorResistanceKnob = new IVKnobControl(
			cursorResistanceRect, kCursorResistance, "RESIST.", knobStyle);
		cursorResistanceKnob->SetPointerThickness(3.5f);
		mCursorResistanceControl = cursorResistanceKnob;
		pGraphics->AttachControl(cursorResistanceKnob);
		cursorResistanceKnob->Hide(true);
		auto neuralLatencyKnob = new IVKnobControl(neuralLatencyRect, kNeuralLatency, "LATENCY", knobStyle);
		neuralLatencyKnob->SetPointerThickness(3.5f);
		mNeuralLatencyControl = neuralLatencyKnob;
		pGraphics->AttachControl(neuralLatencyKnob);
		neuralLatencyKnob->Hide(true);
		auto neuralStatusLed = new intellisplit::NeuralStatusLedControl(neuralStatusLedRect);
		mNeuralStatusLedControl = neuralStatusLed;
		pGraphics->AttachControl(neuralStatusLed);
		neuralStatusLed->Hide(true);
		auto handReachKnob = new IVKnobControl(rangeRect, kParamRange, "HAND REACH", knobStyle);
		handReachKnob->SetPointerThickness(3.5f);
		pGraphics->AttachControl(handReachKnob);
		auto resetKnob = new IVKnobControl(resetRect, kTimeReset, "RESET", knobStyle);
		resetKnob->SetPointerThickness(3.5f);
		pGraphics->AttachControl(resetKnob);
		pGraphics->AttachControl(new IVNumberBoxControl(maxRect, kOutputMax, nullptr, "MAX", numberBoxStyle, true, intellisplit::kDefaultMaximumNote, 0, intellisplit::kNumKeys - 1, "%0.0f", false));

		const float channelY = bounds.T + 116.f;
		const float channelGap = 8.f;
		const float splitPositionWidth = 152.f;
		const float channelWidth = (innerWidth - splitPositionWidth - 2.f * channelGap) / 2.f;
		IRECT ch1Rect = IRECT::MakeXYWH(bounds.L + margin, channelY, channelWidth, 47.f);
		IRECT splRect = IRECT::MakeXYWH(ch1Rect.R + channelGap, channelY, splitPositionWidth, 47.f);
		IRECT ch2Rect = IRECT::MakeXYWH(splRect.R + channelGap, channelY, channelWidth, 47.f);

		auto numberBoxHandler = [this](IControl* pCaller)
			{
				int paramIdx = pCaller->GetParamIdx();
				DBGMSG("Handler chiamato da paramIdx=%d\n", paramIdx);

				if (paramIdx == kSplit)
				{
					if (mBarGraphControl)
						mBarGraphControl->SetMarkerPos(static_cast<float>(GetParam(kSplit)->Value()));
				}
			};
		pGraphics->AttachControl(new IVNumberBoxControl(ch1Rect, kOutputChannelSx, numberBoxHandler, "LEFT HAND CH", numberBoxStyle, true, 1, 1, intellisplit::kNumChannels, "%0.0f", false));
		pGraphics->AttachControl(new IVNumberBoxControl(splRect, kSplit, numberBoxHandler, "INITIAL SPLIT POSITION", numberBoxStyle, true, intellisplit::kDefaultSplit, 0, intellisplit::kNumKeys - 1, "%0.0f", false));
		pGraphics->AttachControl(new IVNumberBoxControl(ch2Rect, kOutputChannelDx, numberBoxHandler, "RIGHT HAND CH", numberBoxStyle, true, 2, 1, intellisplit::kNumChannels, "%0.0f", false));

		const float transY = bounds.T + 174.f;
		const float transWidth = 78.f;
		const float modeGap = 8.f;
		const float modeWidth = innerWidth - 2.f * transWidth - 2.f * modeGap;
		IRECT Tr1Rect = IRECT::MakeXYWH(bounds.L + margin, transY, transWidth, 43.f);
		IRECT modeRect = IRECT::MakeXYWH(Tr1Rect.R + modeGap, transY, modeWidth, 43.f);
		IRECT Tr2Rect = IRECT::MakeXYWH(modeRect.R + modeGap, transY, transWidth, 43.f);

		pGraphics->AttachControl(new IVNumberBoxControl(Tr1Rect, kOutputTrasSx, numberBoxHandler, "OCTAVE 1", numberBoxStyle, true, 0, -kMaxOctaveShift, kMaxOctaveShift, "%0.0f", false));
		pGraphics->AttachControl(new IVNumberBoxControl(Tr2Rect, kOutputTrasDx, numberBoxHandler, "OCTAVE 2", numberBoxStyle, true, 0, -kMaxOctaveShift, kMaxOctaveShift, "%0.0f", false));

		const float buttonGap = 6.f;
		const float buttonWidth = (modeWidth - 2.f * buttonGap) / 3.f;
		const float buttonY = transY + 4.f;
		const float buttonHeight = 35.f;
		IRECT sxButtonRect = IRECT::MakeXYWH(modeRect.L, buttonY, buttonWidth, buttonHeight);
		IRECT autoButtonRect = IRECT::MakeXYWH(sxButtonRect.R + buttonGap, buttonY, buttonWidth, buttonHeight);
		IRECT dxButtonRect = IRECT::MakeXYWH(autoButtonRect.R + buttonGap, buttonY, buttonWidth, buttonHeight);

		auto dxButton = new IVButtonControl(dxButtonRect, nullptr, "DX", buttonStyle);
		auto autoButton = new IVButtonControl(autoButtonRect, nullptr, "MIX", buttonStyle);
		auto sxButton = new IVButtonControl(sxButtonRect, nullptr, "SX", buttonStyle);
		mLeftModeButton = sxButton;
		mMixModeButton = autoButton;
		mRightModeButton = dxButton;

		autoButton->SetActionFunction([this, sxButton, dxButton](IControl* pCaller) {
			GetParam(kButtonGroup)->SetNormalized(intellisplit::kChannelModeMix);
			pCaller->SetValue(1);
			sxButton->SetValue(0);
			dxButton->SetValue(0);
			sxButton->SetDirty(false);
			dxButton->SetDirty(false);
			});
		dxButton->SetActionFunction([this, autoButton, sxButton](IControl* pCaller) {
			GetParam(kButtonGroup)->SetNormalized(intellisplit::kChannelModeRight);
			pCaller->SetValue(1);
			autoButton->SetValue(0);
			sxButton->SetValue(0);
			autoButton->SetDirty(false);
			sxButton->SetDirty(false);
			});
		sxButton->SetActionFunction([this, autoButton, dxButton](IControl* pCaller) {
			GetParam(kButtonGroup)->SetNormalized(intellisplit::kChannelModeLeft);
			pCaller->SetValue(1);
			autoButton->SetValue(0);
			dxButton->SetValue(0);
			autoButton->SetDirty(false);
			dxButton->SetDirty(false);
			});

		if (GetParam(kButtonGroup)->GetNormalized() == intellisplit::kChannelModeMix) {
			autoButton->GetActionFunction()(autoButton);
		}
		else if (GetParam(kButtonGroup)->GetNormalized() == intellisplit::kChannelModeLeft) {
			sxButton->GetActionFunction()(sxButton);
		}
		else {
			dxButton->GetActionFunction()(dxButton);
		}

		pGraphics->AttachControl(sxButton);
		pGraphics->AttachControl(autoButton);
		pGraphics->AttachControl(dxButton);

		const float presetRowY = bounds.T + 232.f;
		const float presetRowHeight = 28.f;
		const float presetGap = 8.f;
		const float algorithmWidth = 164.f;
		const float presetButtonWidth = (innerWidth - algorithmWidth - 2.f * presetGap) / 2.f;
		const IRECT algorithmRect = IRECT::MakeXYWH(bounds.L + margin, presetRowY + 7.f, algorithmWidth, presetRowHeight - 6.f);
		const IRECT saveRect = IRECT::MakeXYWH(algorithmRect.R + presetGap, presetRowY, presetButtonWidth, presetRowHeight);
		const IRECT loadRect = IRECT::MakeXYWH(saveRect.R + presetGap, presetRowY, presetButtonWidth, presetRowHeight);
		pGraphics->AttachControl(new IVMenuButtonControl(algorithmRect, kAlgorithm, "", buttonStyle));

		auto savePresetButton = new MomentaryButtonControl(saveRect, EmptyClickActionFunc, "SAVE", buttonStyle);
		savePresetButton->SetActionFunction([this](IControl* pCaller) {
			WDL_String fileName("IntelliSplit.isplitpreset");
			WDL_String path;
			pCaller->GetUI()->PromptForFile(fileName, path, EFileAction::Save, "isplitpreset",
				[this](const WDL_String& selectedFile, const WDL_String&) {
					if (!selectedFile.GetLength())
						return;

					const bool saved = SavePresetFile(selectedFile.Get());
					if (GetUI())
						GetUI()->ShowMessageBox(saved ? "Preset saved." : "Could not save preset. Check the file path and permissions.",
							"IntelliSplit Preset", kMB_OK);
				});
		});
		pGraphics->AttachControl(savePresetButton);

		auto loadPresetButton = new MomentaryButtonControl(loadRect, EmptyClickActionFunc, "LOAD", buttonStyle);
		loadPresetButton->SetActionFunction([this](IControl* pCaller) {
			WDL_String fileName;
			WDL_String path;
			pCaller->GetUI()->PromptForFile(fileName, path, EFileAction::Open, "isplitpreset",
				[this](const WDL_String& selectedFile, const WDL_String&) {
					if (!selectedFile.GetLength())
						return;

					const bool loaded = LoadPresetFile(selectedFile.Get());
					if (GetUI())
						GetUI()->ShowMessageBox(loaded ? "Preset loaded." : "Invalid or unreadable preset. No parameters were changed.",
							"IntelliSplit Preset", kMB_OK);
				});
		});
		pGraphics->AttachControl(loadPresetButton);

		const float trainingY = bounds.T + 269.f;
		const float trainingButtonGap = 5.f;
		const float trainingButtonWidth = (innerWidth - 4.f * trainingButtonGap) / 5.f;
		const float trainingButtonHeight = 19.f;
		const IRECT leftCaptureRect = IRECT::MakeXYWH(bounds.L + margin, trainingY,
			trainingButtonWidth, trainingButtonHeight);
		const IRECT rightCaptureRect = IRECT::MakeXYWH(leftCaptureRect.R + trainingButtonGap, trainingY,
			trainingButtonWidth, trainingButtonHeight);
		const IRECT fullCaptureRect = IRECT::MakeXYWH(rightCaptureRect.R + trainingButtonGap, trainingY,
			trainingButtonWidth, trainingButtonHeight);
		const IRECT pauseCaptureRect = IRECT::MakeXYWH(fullCaptureRect.R + trainingButtonGap, trainingY,
			trainingButtonWidth, trainingButtonHeight);
		const IRECT stopCaptureRect = IRECT::MakeXYWH(pauseCaptureRect.R + trainingButtonGap, trainingY,
			trainingButtonWidth, trainingButtonHeight);
		const float graphY = bounds.T + 357.f;

		auto leftCaptureButton = new MomentaryButtonControl(leftCaptureRect, EmptyClickActionFunc, "LEFT", buttonStyle);
		leftCaptureButton->SetActionFunction([this](IControl*) {
			StartTrainingCapture(intellisplit::TrainingHand::Left);
		});
		pGraphics->AttachControl(leftCaptureButton);

		auto rightCaptureButton = new MomentaryButtonControl(rightCaptureRect, EmptyClickActionFunc, "RIGHT", buttonStyle);
		rightCaptureButton->SetActionFunction([this](IControl*) {
			StartTrainingCapture(intellisplit::TrainingHand::Right);
		});
		pGraphics->AttachControl(rightCaptureButton);

		auto fullCaptureButton = new MomentaryButtonControl(fullCaptureRect, EmptyClickActionFunc, "FULL", buttonStyle);
		fullCaptureButton->SetActionFunction([this](IControl*) {
			StartTrainingCapture(intellisplit::TrainingHand::Full);
		});
		pGraphics->AttachControl(fullCaptureButton);

		auto pauseCaptureButton = new MomentaryButtonControl(pauseCaptureRect, EmptyClickActionFunc, "PAUSE / RESUME", buttonStyle);
		mPauseCaptureButton = pauseCaptureButton;
		pauseCaptureButton->SetActionFunction([this](IControl*) {
			ToggleTrainingCapturePause();
		});
		pGraphics->AttachControl(pauseCaptureButton);

		auto stopCaptureButton = new MomentaryButtonControl(stopCaptureRect, EmptyClickActionFunc, "STOP", buttonStyle);
		stopCaptureButton->SetActionFunction([this](IControl*) {
			StopTrainingCapture();
		});
		pGraphics->AttachControl(stopCaptureButton);

		const IRECT exportDatasetRect = IRECT::MakeXYWH(bounds.L + margin,
			trainingY + trainingButtonHeight, trainingButtonWidth, trainingButtonHeight);
		auto exportDatasetButton = new MomentaryButtonControl(exportDatasetRect, EmptyClickActionFunc, "EXPORT CSV", buttonStyle);
		exportDatasetButton->SetActionFunction([this](IControl* pCaller) {
			WDL_String fileName("IntelliSplitTraining.csv");
			WDL_String path;
			pCaller->GetUI()->PromptForFile(fileName, path, EFileAction::Save, "csv",
				[this](const WDL_String& selectedFile, const WDL_String&) {
					if (selectedFile.GetLength())
						ExportTrainingDataset(selectedFile.Get());
				});
		});
		pGraphics->AttachControl(exportDatasetButton);

		const IRECT loadCsvRect = IRECT::MakeXYWH(exportDatasetRect.R + trainingButtonGap,
			exportDatasetRect.T, trainingButtonWidth, trainingButtonHeight);
		auto loadCsvButton = new MomentaryButtonControl(loadCsvRect, EmptyClickActionFunc, "LOAD CSV", buttonStyle);
		loadCsvButton->SetActionFunction([this](IControl* pCaller) {
			WDL_String fileName;
			WDL_String path;
			pCaller->GetUI()->PromptForFile(fileName, path, EFileAction::Open, "csv",
				[this](const WDL_String& selectedFile, const WDL_String&) {
					if (selectedFile.GetLength())
						ImportTrainingDataset(selectedFile.Get());
				});
		});
		pGraphics->AttachControl(loadCsvButton);

		const IRECT clearDatasetRect = IRECT::MakeXYWH(loadCsvRect.R + trainingButtonGap,
			exportDatasetRect.T, trainingButtonWidth, trainingButtonHeight);
		auto clearDatasetButton = new MomentaryButtonControl(clearDatasetRect, EmptyClickActionFunc, "CLEAR", buttonStyle);
		clearDatasetButton->SetActionFunction([this](IControl* pCaller) {
			pCaller->GetUI()->ShowMessageBox(
				"Clear all captured training examples and the loaded model? Exported CSV files will not be affected.",
				"IntelliSplit Training", kMB_YESNO, [this](EMsgBoxResult result) {
					if (result != kYES)
						return;

					StopTrainingCapture();
					if (!mTrainingDatasetWorker.ClearExamples())
					{
						if (GetUI())
							GetUI()->ShowMessageBox("Could not clear the training examples.",
								"IntelliSplit Training", kMB_OK);
						return;
					}

					std::vector<std::uint8_t>().swap(mNeuralModelBytes);
					mNeuralInferenceWorker.RequestModelClear();
					mPresetLoadPending.store(true, std::memory_order_release);
					RefreshTrainingStatus();
					if (GetUI())
						GetUI()->ShowMessageBox("Training examples and loaded model cleared.",
							"IntelliSplit Training", kMB_OK);
				});
		});
		pGraphics->AttachControl(clearDatasetButton);

		const IRECT trainModelRect = IRECT::MakeXYWH(clearDatasetRect.R + trainingButtonGap,
			exportDatasetRect.T, trainingButtonWidth, trainingButtonHeight);
		auto trainModelButton = new MomentaryButtonControl(trainModelRect, EmptyClickActionFunc, "TRAIN", buttonStyle);
		trainModelButton->SetActionFunction([this](IControl*) {
			StartNativeTraining();
		});
		pGraphics->AttachControl(trainModelButton);

		const IRECT trainingStatusRect = IRECT::MakeXYWH(bounds.L + margin,
			exportDatasetRect.B - 2.f, innerWidth, 30.f);
		mTrainingStatusControl = new TrainingStatusControl(trainingStatusRect, mTrainingCapture,
			mTrainingDatasetWorker, mNeuralInferenceWorker, mNeuralScheduleOverflows,
			mRoutingAssignmentOverflows);
		pGraphics->AttachControl(mTrainingStatusControl);

		const IRECT globalSearchRect = IRECT::MakeXYWH(
			trainingStatusRect.R - stopCaptureRect.W(), trainingStatusRect.T,
			stopCaptureRect.W(), trainingStatusRect.H());
		const IVStyle globalSearchStyle = compactButtonStyle
			.WithDrawFrame(false)
			.WithRoundness(0.16f);
		auto globalSearchToggle = new GlobalSearchToggleControl(
			globalSearchRect, kGlobalSearch, "", globalSearchStyle, "OFF", "ON");
		mGlobalSearchControl = globalSearchToggle;
		pGraphics->AttachControl(globalSearchToggle);
		globalSearchToggle->Hide(GetParam(kAlgorithm)->Int() != kNeuralAlgorithmIndex);

		mBarGraphControl = new IBarGraphControl<intellisplit::kNumKeys>(
			IRECT::MakeXYWH(bounds.L + margin, graphY, innerWidth, bounds.B - graphY - 10.f));
		pGraphics->AttachControl(mBarGraphControl, kBarGraphControl);

		UISnapshot initialSnapshot;
		std::uint32_t snapshotSequence = 0;
		if (!ReadUISnapshot(initialSnapshot, snapshotSequence) || snapshotSequence == 0)
		{
			initialSnapshot.markerPosition = static_cast<float>(GetParam(kSplit)->Value());
			initialSnapshot.neuralMode = GetParam(kAlgorithm)->Int() == kNeuralAlgorithmIndex;
		}
		mBarGraphControl->SetSnapshot(initialSnapshot);

		pGraphics->ForAllControlsFunc([this](IControl* pControl) {
			int idx = pControl->GetParamIdx();
			if (idx >= 0)
			{
				pControl->SetValueFromDelegate(GetParam(idx)->GetNormalized());
			}
			});

		};
#endif
}

#if IPLUG_DSP
void IntelliSplit::ProcessBlock(sample**, sample**, int nFrames)
{
	ApplyPendingUICommands();

	const std::int64_t blockEnd = mCurrentSample + nFrames;
	DispatchDueNeuralEvents(blockEnd, nFrames);
	bool publishUISnapshot = false;

	if (mCurrentSample >= mNextEvolveSample)
	{
		if (!mNeuralMode)
		{
			const float pSmooth = mSmoothingCoefficient.load(std::memory_order_relaxed);
			const intellisplit::SplitParameters splitParameters = GetSplitParameters();
			mSplitAlgorithm->Evolve(pSmooth, splitParameters);
		}
		if (mNeuralMode)
		{
			const float neuralVisualDecay = Utils::ComputeSmoothingP(
				static_cast<float>(intellisplit::kUpdateIntervalMs), 10000.f);
			DecayNeuralVisualization(neuralVisualDecay);
		}
		mNextEvolveSample = mCurrentSample + static_cast<std::int64_t>(GetSampleRate() / PLUG_FPS);
		publishUISnapshot = true;
	}

	mCurrentSample = blockEnd;

	const bool resetCanBeApplied = mNeuralMode
		? mNeuralResetPending
		: !mSplitAlgorithm->IsJustReset();
	const bool hasHeldNotes = mNeuralMode
		? mMidiRouting.HasHeldNotes()
		: mSplitAlgorithm->HasHeldNotes();
	if (resetCanBeApplied && !hasHeldNotes && mResetDeadlineSample <= blockEnd) {
		const float splitPoint = static_cast<float>(GetParam(kSplit)->Value());
		mSplitAlgorithm->Reset(splitPoint);
		mNeuralSplitCursor.Reset(splitPoint);
		mNeuralInterpolationActive = false;
		if (mNeuralMode)
			mNeuralResetPending = false;
		publishUISnapshot = true;
	}

	if (publishUISnapshot)
		PublishUISnapshot();
}

void IntelliSplit::ProcessMidiMsg(const IMidiMsg& msg)
{
	ApplyPendingUICommands();

	const int msgType = NormalizedMidiStatus(msg);
	const int note = msg.NoteNumber();
	const int channel = msg.Channel();
	const int velocity = msg.Velocity();
	intellisplit::MidiTrainingEvent trainingEvent;
	trainingEvent.sampleTime = static_cast<std::uint64_t>(
		mCurrentSample + std::max<std::int64_t>(0, msg.mOffset));
	trainingEvent.sampleRate = GetSampleRate();
	trainingEvent.channel = static_cast<std::uint8_t>(channel);
	trainingEvent.data1 = static_cast<std::uint8_t>(note);
	trainingEvent.data2 = static_cast<std::uint8_t>(velocity);
	bool hasTrainingEvent = false;
	if (msgType == IMidiMsg::kNoteOn)
	{
		trainingEvent.type = intellisplit::MidiTrainingEventType::NoteOn;
		hasTrainingEvent = true;
	}
	else if (msgType == IMidiMsg::kNoteOff)
	{
		trainingEvent.type = intellisplit::MidiTrainingEventType::NoteOff;
		trainingEvent.data2 = 0;
		hasTrainingEvent = true;
	}
	else if (msgType == IMidiMsg::kControlChange &&
		static_cast<int>(msg.ControlChangeIdx()) == 64)
	{
		trainingEvent.type = intellisplit::MidiTrainingEventType::Sustain;
		trainingEvent.data1 = 64;
		trainingEvent.data2 = static_cast<std::uint8_t>(msg.ControlChange(msg.ControlChangeIdx()));
		hasTrainingEvent = true;
	}

	intellisplit::TrainingHand trainingHand;
	if (mTrainingCapture.CurrentHand(trainingHand))
	{
		if (hasTrainingEvent)
			mTrainingCapture.TryCapture(trainingEvent);
		if (trainingHand == intellisplit::TrainingHand::Full)
			ProcessMidiMsgImmediate(msg);
		else
			ProcessMidiMsgImmediate(msg, true, trainingHand);
		return;
	}

	if (mNeuralMode)
	{
		std::uint32_t requestId = 0;
		if (msgType == IMidiMsg::kNoteOn)
		{
			requestId = mNextNeuralRequestId++;
			if (requestId == 0)
				requestId = mNextNeuralRequestId++;
		}

		bool scheduled = false;
		if (msgType == IMidiMsg::kNoteOn || msgType == IMidiMsg::kNoteOff)
		{
			scheduled = ScheduleNeuralNote(
				msgType, note, velocity, channel, trainingEvent.sampleTime, requestId);
		}

		if (hasTrainingEvent)
		{
			trainingEvent.sessionId = mNeuralSessionGeneration;
			mNeuralInferenceWorker.SetResyncMilliseconds(GetParam(kTimeReset)->Value());
			mNeuralInferenceWorker.SubmitEvent(trainingEvent, requestId);
		}
		if (scheduled)
			return;

		if (msgType == IMidiMsg::kNoteOn)
		{
			const auto hand = AssignNeuralInterpolatedNote(note);
			ProcessMidiMsgImmediate(msg, true, hand);
			return;
		}
		if (msgType == IMidiMsg::kNoteOff)
		{
			ProcessMidiMsgImmediate(msg, true);
			return;
		}
	}

	ProcessMidiMsgImmediate(msg);
}

void IntelliSplit::ProcessMidiMsgImmediate(
	const IMidiMsg& msg,
	bool hasNeuralDecision,
	intellisplit::TrainingHand neuralHand)
{
	const int msgType = NormalizedMidiStatus(msg);
	const int note = msg.NoteNumber();
	const auto midiNote = static_cast<intellisplit::MidiNote>(note);

	const int channel = msg.Channel();
	const int velocity = msg.Velocity();
	const int outCh1 = GetParam(kOutputChannelSx)->Int() - 1;
	const int outCh2 = GetParam(kOutputChannelDx)->Int() - 1;

	IMidiMsg outMsg;

	switch (msgType)
	{
	case IMidiMsg::kNoteOn:
	{
		const float pSmooth = mSmoothingCoefficient.load(std::memory_order_relaxed);
		const intellisplit::SplitParameters splitParameters = GetSplitParameters();
		const auto assignment = hasNeuralDecision
			? (neuralHand == intellisplit::TrainingHand::Left
				? intellisplit::HandAssignment::Left
				: intellisplit::HandAssignment::Right)
			: mSplitAlgorithm->NoteOn(midiNote, splitParameters, pSmooth);
		const int splitType = GetParam(kButtonGroup)->Int();
		const bool useChannelMode = !hasNeuralDecision;

		if (assignment == intellisplit::HandAssignment::Both)
		{
			IMidiMsg outMsgR, outMsgL;
			RoutingAssignment routedNotes;
			bool sentRight = false;
			bool sentLeft = false;

			if (useChannelMode && splitType >= 0) {
				const int transposedNote = TransposeNoteByOctaves(note, GetParam(kOutputTrasDx)->Int());
				if (transposedNote >= 0) {
					outMsgR.MakeNoteOnMsg(transposedNote, velocity, msg.mOffset, outCh2);
					routedNotes.right = {
						static_cast<std::uint8_t>(outCh2),
						static_cast<std::uint8_t>(transposedNote),
						true};
					sentRight = true;
				}
			}

			if (useChannelMode && splitType <= 0) {
				const int transposedNote = TransposeNoteByOctaves(note, GetParam(kOutputTrasSx)->Int());
				if (transposedNote >= 0) {
					outMsgL.MakeNoteOnMsg(transposedNote, velocity, msg.mOffset, outCh1);
					routedNotes.left = {
						static_cast<std::uint8_t>(outCh1),
						static_cast<std::uint8_t>(transposedNote),
						true};
					sentLeft = true;
				}
			}
			if (sentRight || sentLeft)
			{
				if (mMidiRouting.Record(channel, midiNote, routedNotes))
				{
					mLastNoteOutputChannelMask = MidiOutputChannelsMask(routedNotes);
					if (sentRight)
					{
						RecordNeuralVisualizationNoteOn(note, false);
						SendMidiMsg(outMsgR);
					}
					if (sentLeft)
					{
						RecordNeuralVisualizationNoteOn(note, true);
						SendMidiMsg(outMsgL);
					}
				}
				else
					mRoutingAssignmentOverflows.fetch_add(1, std::memory_order_relaxed);
			}
		}
		else {
			const bool leftHand = assignment == intellisplit::HandAssignment::Left;
			const int octaveShift = leftHand ? GetParam(kOutputTrasSx)->Int() : GetParam(kOutputTrasDx)->Int();
			const int transposedNote = TransposeNoteByOctaves(note, octaveShift);
			if (transposedNote >= 0) {
				const int outCh = leftHand ? outCh1 : outCh2;
				RoutingAssignment routedNotes;
				outMsg.MakeNoteOnMsg(transposedNote, velocity, msg.mOffset, outCh);
				if (leftHand)
				{
					routedNotes.left = {
						static_cast<std::uint8_t>(outCh),
						static_cast<std::uint8_t>(transposedNote),
						true};
				}
				else
				{
					routedNotes.right = {
						static_cast<std::uint8_t>(outCh),
						static_cast<std::uint8_t>(transposedNote),
						true};
				}
				if (mMidiRouting.Record(channel, midiNote, routedNotes))
				{
					mLastNoteOutputChannelMask = MidiOutputChannelsMask(routedNotes);
					if (leftHand)
						RecordNeuralVisualizationNoteOn(note, true);
					else
						RecordNeuralVisualizationNoteOn(note, false);
					SendMidiMsg(outMsg);
				}
				else
					mRoutingAssignmentOverflows.fetch_add(1, std::memory_order_relaxed);
			}
		}
		if (!hasNeuralDecision || mNeuralMode)
			PublishUISnapshot();
		break;
	}
	case IMidiMsg::kNoteOff:
	{
		RoutingAssignment routingAssignment;
		const bool hasRoutingAssignment = mMidiRouting.Pop(channel, midiNote, routingAssignment);
		const bool routeLeft = hasRoutingAssignment && routingAssignment.left.active;
		const bool routeRight = hasRoutingAssignment && routingAssignment.right.active;

		if (routeLeft)
		{
			RecordNeuralVisualizationNoteOff(note, true);
			outMsg.MakeNoteOffMsg(
				routingAssignment.left.note, msg.mOffset, routingAssignment.left.channel);
			SendMidiMsg(outMsg);
		}

		if (routeRight)
		{
			RecordNeuralVisualizationNoteOff(note, false);
			outMsg.MakeNoteOffMsg(
				routingAssignment.right.note, msg.mOffset, routingAssignment.right.channel);
			SendMidiMsg(outMsg);
		}

		intellisplit::TrainingHand trainingHand;
		const bool isFullCapture =
			mTrainingCapture.CurrentHand(trainingHand) &&
			trainingHand == intellisplit::TrainingHand::Full;
		if (!mNeuralMode || isFullCapture)
			mSplitAlgorithm->NoteOff(midiNote);

		mResetDeadlineSample = mCurrentSample + static_cast<std::int64_t>((GetParam(kTimeReset)->Value() / 1000.0) * GetSampleRate());
		if (mNeuralMode)
			mNeuralResetPending = true;
		break;
	}

	case IMidiMsg::kPolyAftertouch:
	{
		const int pressure = msg.PolyAfterTouch();
		const bool leftHand = mMidiRouting.IsLeftHeld(midiNote);

		if (leftHand && mMidiRouting.IsRightHeld(midiNote))
		{
			outMsg.MakePolyATMsg(note, pressure, msg.mOffset, outCh1);
			SendMidiMsg(outMsg);
			outMsg.MakePolyATMsg(note, pressure, msg.mOffset, outCh2);
			SendMidiMsg(outMsg);
		}
		else
		{
			outMsg.MakePolyATMsg(note, pressure, msg.mOffset, leftHand ? outCh1 : outCh2);
			SendMidiMsg(outMsg);
		}
		break;
	}

	case IMidiMsg::kControlChange:
	{
		IMidiMsg::EControlChangeMsg cc = msg.ControlChangeIdx();
		const double val = msg.ControlChange(cc);

		intellisplit::TrainingHand trainingHand;
		if (static_cast<int>(cc) == 64 && mTrainingCapture.CurrentHand(trainingHand))
		{
			const int trainingChannel = trainingHand == intellisplit::TrainingHand::Left ? outCh1 : outCh2;
			outMsg.MakeControlChangeMsg(cc, val, trainingChannel, msg.mOffset);
			SendMidiMsg(outMsg);
			break;
		}

		outMsg.MakeControlChangeMsg(cc, val, outCh1, msg.mOffset);
		IMidiMsg outMsg2;
		outMsg2.MakeControlChangeMsg(cc, val, outCh2, msg.mOffset);
		SendMidiMsg(outMsg);
		SendMidiMsg(outMsg2);
		break;
	}

	case IMidiMsg::kPitchWheel:
	{
		const double bendVal = msg.PitchWheel();
		std::uint16_t outputChannels = mLastNoteOutputChannelMask;
		if (bendVal == 0.0)
		{
			outputChannels |= static_cast<std::uint16_t>(
				(1u << outCh1) | (1u << outCh2));
		}
		if (outputChannels == 0)
		{
			outputChannels = static_cast<std::uint16_t>(
				(1u << outCh1) | (1u << outCh2));
		}
		for (int outputChannel = 0; outputChannel < intellisplit::kNumChannels; ++outputChannel)
		{
			if ((outputChannels & static_cast<std::uint16_t>(1u << outputChannel)) == 0)
				continue;
			outMsg.MakePitchWheelMsg(bendVal, outputChannel, msg.mOffset);
			SendMidiMsg(outMsg);
		}
		break;
	}

	case IMidiMsg::kChannelAftertouch:
	{
		outMsg.MakeChannelATMsg(msg.ChannelAfterTouch(), msg.mOffset, outCh1);
		IMidiMsg outMsg2;
		outMsg2.MakeChannelATMsg(msg.ChannelAfterTouch(), msg.mOffset, outCh2);
		SendMidiMsg(outMsg);
		SendMidiMsg(outMsg2);
		break;
	}

	case IMidiMsg::kProgramChange:
	{
		outMsg.MakeProgramChange(msg.Program(), outCh1, msg.mOffset);
		IMidiMsg outMsg2;
		outMsg2.MakeProgramChange(msg.Program(), outCh2, msg.mOffset);
		SendMidiMsg(outMsg);
		SendMidiMsg(outMsg2);
		break;
	}

	default:
		break;
	}
}

bool IntelliSplit::ScheduleNeuralNote(
	int msgType,
	int note,
	int velocity,
	int channel,
	std::uint64_t sampleTime,
	std::uint32_t requestId)
{
	const double sampleRate = GetSampleRate();
	const double latencyMilliseconds = GetParam(kNeuralLatency)->Value();
	const std::uint64_t latencySamples = sampleRate > 0.0
		? static_cast<std::uint64_t>(latencyMilliseconds * sampleRate / 1000.0)
		: 0;

	const auto flushPending = [this]()
	{
		while (mNeuralScheduleCount > 0)
		{
			const ScheduledNeuralEvent pending = mNeuralSchedule[mNeuralScheduleHead];
			mNeuralScheduleHead = (mNeuralScheduleHead + 1) % kNeuralScheduleCapacity;
			--mNeuralScheduleCount;

			if (pending.noteOn)
			{
				if (!pending.hasResult)
					SignalNeuralTimeout();
				else if (!pending.hasClassification)
					SignalNeuralIndicator(NeuralIndicatorEvent::Uncertain);
			}

			intellisplit::TrainingHand hand = pending.hand;
			if (pending.noteOn)
			{
				if (pending.hasClassification)
				{
					mNeuralInterpolationActive = false;
					UpdateNeuralSplitCursor(pending.note, hand);
				}
				else
				{
					hand = AssignNeuralInterpolatedNote(
						pending.note, pending.hasTrajectory, pending.trajectorySplitPoint);
				}
			}

			IMidiMsg pendingMsg;
			if (pending.noteOn)
				pendingMsg.MakeNoteOnMsg(pending.note, pending.velocity, 0, pending.channel);
			else
				pendingMsg.MakeNoteOffMsg(pending.note, 0, pending.channel);
			ProcessMidiMsgImmediate(pendingMsg, pending.noteOn, hand);
		}
	};

	if (latencySamples == 0)
	{
		flushPending();
		return false;
	}

	if (mNeuralScheduleCount == kNeuralScheduleCapacity)
	{
		mNeuralScheduleOverflows.fetch_add(1, std::memory_order_relaxed);
		DrainNeuralResults();
		flushPending();
	}

	const std::size_t tail = (mNeuralScheduleHead + mNeuralScheduleCount) % kNeuralScheduleCapacity;
	ScheduledNeuralEvent& scheduled = mNeuralSchedule[tail];
	scheduled.dueSample = sampleTime + latencySamples;
	if (mNeuralScheduleCount > 0)
	{
		const std::size_t previousTail =
			(mNeuralScheduleHead + mNeuralScheduleCount - 1) % kNeuralScheduleCapacity;
		scheduled.dueSample = std::max(scheduled.dueSample, mNeuralSchedule[previousTail].dueSample);
	}
	scheduled.requestId = requestId;
	scheduled.channel = static_cast<std::uint8_t>(channel);
	scheduled.note = static_cast<std::uint8_t>(note);
	scheduled.velocity = static_cast<std::uint8_t>(velocity);
	scheduled.noteOn = msgType == IMidiMsg::kNoteOn;
	scheduled.hasResult = false;
	scheduled.hasClassification = false;
	scheduled.hand = intellisplit::TrainingHand::Right;
	if (scheduled.noteOn && requestId != 0)
	{
		NeuralRequestLookupEntry& lookup =
			mNeuralRequestLookup[requestId & (kNeuralRequestLookupCapacity - 1)];
		lookup.requestId = requestId;
		lookup.scheduleIndex = tail;
	}
	++mNeuralScheduleCount;
	return true;
}

void IntelliSplit::DrainNeuralResults()
{
	intellisplit::NeuralInferenceResult result;
	while (mNeuralInferenceWorker.TryPopResult(result))
	{
		// The ID index avoids scanning the pending schedule; validate it against slot reuse.
		const NeuralRequestLookupEntry& lookup =
			mNeuralRequestLookup[result.requestId & (kNeuralRequestLookupCapacity - 1)];
		if (lookup.requestId != result.requestId)
			continue;

		ScheduledNeuralEvent& scheduled = mNeuralSchedule[lookup.scheduleIndex];
		if (!scheduled.noteOn || scheduled.requestId != result.requestId)
			continue;

		scheduled.hasResult = true;
		scheduled.hasClassification = result.classified;
		scheduled.hasTrajectory = result.hasTrajectory;
		scheduled.trajectorySplitPoint = result.trajectorySplitPoint;
		scheduled.hand = result.hand;
	}
}

void IntelliSplit::DispatchDueNeuralEvents(std::int64_t blockEnd, int nFrames)
{
	DrainNeuralResults();
	while (mNeuralScheduleCount > 0)
	{
		const ScheduledNeuralEvent scheduled = mNeuralSchedule[mNeuralScheduleHead];
		if (scheduled.dueSample >= static_cast<std::uint64_t>(std::max<std::int64_t>(0, blockEnd)))
			return;

		mNeuralScheduleHead = (mNeuralScheduleHead + 1) % kNeuralScheduleCapacity;
		--mNeuralScheduleCount;

		if (scheduled.noteOn)
		{
			if (!scheduled.hasResult)
				SignalNeuralTimeout();
			else if (!scheduled.hasClassification)
				SignalNeuralIndicator(NeuralIndicatorEvent::Uncertain);
		}

		intellisplit::TrainingHand hand = scheduled.hand;
		if (scheduled.noteOn)
		{
			if (scheduled.hasClassification)
			{
				mNeuralInterpolationActive = false;
				UpdateNeuralSplitCursor(scheduled.note, hand);
			}
			else
			{
				hand = AssignNeuralInterpolatedNote(
					scheduled.note, scheduled.hasTrajectory, scheduled.trajectorySplitPoint);
			}
		}

		const std::int64_t dueSample = static_cast<std::int64_t>(scheduled.dueSample);
		const int offset = static_cast<int>(std::clamp<std::int64_t>(
			dueSample - mCurrentSample, 0, std::max(0, nFrames - 1)));
		IMidiMsg msg;
		if (scheduled.noteOn)
			msg.MakeNoteOnMsg(scheduled.note, scheduled.velocity, offset, scheduled.channel);
		else
			msg.MakeNoteOffMsg(scheduled.note, offset, scheduled.channel);
		ProcessMidiMsgImmediate(msg, scheduled.noteOn, hand);
	}
}

void IntelliSplit::SignalNeuralTimeout() noexcept
{
	SignalNeuralIndicator(NeuralIndicatorEvent::Timeout);
}

void IntelliSplit::SignalNeuralIndicator(NeuralIndicatorEvent indicator) noexcept
{
	NeuralIndicatorEvent current = mPendingNeuralIndicator.load(std::memory_order_acquire);
	while (current != NeuralIndicatorEvent::Timeout && current != indicator)
	{
		if (mPendingNeuralIndicator.compare_exchange_weak(
			current, indicator, std::memory_order_acq_rel, std::memory_order_acquire))
			return;
	}
}

void IntelliSplit::QueueHandNoteRelease(bool leftHand) noexcept
{
	const std::uint32_t releaseFlag = leftHand ? kReleaseLeftHand : kReleaseRightHand;
	mPendingHandNoteReleases.fetch_or(releaseFlag, std::memory_order_release);
}

void IntelliSplit::ReleaseTrackedOutputNotesForHand(bool leftHand)
{
	mMidiRouting.ReleaseHand(leftHand,
		[this, leftHand](intellisplit::MidiNote inputNote,
			const intellisplit::MidiOutputRoute& route) {
			IMidiMsg noteOff;
			noteOff.MakeNoteOffMsg(route.note, 0, route.channel);
			SendMidiMsg(noteOff);
			RecordNeuralVisualizationNoteOff(inputNote, leftHand);
		});
}

void IntelliSplit::ReleaseTrackedOutputNotes() noexcept
{
	mMidiRouting.ForEachPendingAssignment([this](const RoutingAssignment& assignment) {
		IMidiMsg noteOff;
		if (assignment.left.active)
		{
			noteOff.MakeNoteOffMsg(assignment.left.note, 0, assignment.left.channel);
			SendMidiMsg(noteOff);
		}
		if (assignment.right.active)
		{
			noteOff.MakeNoteOffMsg(assignment.right.note, 0, assignment.right.channel);
			SendMidiMsg(noteOff);
		}
	});
}

void IntelliSplit::OnParamChange(int paramIdx, EParamSource source, int sampleOffset)
{
	if (paramIdx == kSplit)
		mCancelResetRequested.store(true, std::memory_order_release);
	else if (paramIdx == kOutputChannelSx || paramIdx == kOutputTrasSx)
		QueueHandNoteRelease(true);
	else if (paramIdx == kOutputChannelDx || paramIdx == kOutputTrasDx)
		QueueHandNoteRelease(false);
	else if (paramIdx == kAlgorithm)
		mPendingAlgorithmIndex.store(GetParam(kAlgorithm)->Int(), std::memory_order_release);
	else if (paramIdx == kParamPSmooth)
		UpdateSmoothingCoefficient();
	else if (paramIdx == kTimeReset)
		mNeuralInferenceWorker.SetResyncMilliseconds(GetParam(kTimeReset)->Value());
	else if (paramIdx == kGlobalSearch)
		mNeuralInferenceWorker.SetGlobalSearchEnabled(GetParam(kGlobalSearch)->Bool());

	Plugin::OnParamChange(paramIdx, source, sampleOffset);
}

void IntelliSplit::PublishUISnapshot()
{
	// Odd sequence values mark a write in progress so the UI can discard partial snapshots.
	mUISnapshotSequence.fetch_add(1, std::memory_order_acq_rel);

	const bool neuralMode = mNeuralMode;
	std::array<std::uint32_t, kHeldNoteMaskWords> leftHeldMasks{};
	std::array<std::uint32_t, kHeldNoteMaskWords> rightHeldMasks{};
	std::array<std::uint32_t, kHeldNoteMaskWords> bothHeldMasks{};
	const auto& activity = mSplitAlgorithm->GetActivity();
	for (std::size_t i = 0; i < activity.size(); ++i)
	{
		mUISnapshotActivity[i].store(activity[i], std::memory_order_relaxed);
		if (neuralMode)
		{
			mUISnapshotNeuralLeftActivity[i].store(mNeuralLeftActivity[i], std::memory_order_relaxed);
			mUISnapshotNeuralRightActivity[i].store(mNeuralRightActivity[i], std::memory_order_relaxed);
		}
		else
		{
			const std::size_t word = i / 32;
			const std::uint32_t bit = std::uint32_t{1} << (i % 32);
			const auto note = static_cast<intellisplit::MidiNote>(i);
			if (mMidiRouting.IsLeftHeld(note))
				leftHeldMasks[word] |= bit;
			if (mMidiRouting.IsRightHeld(note))
				rightHeldMasks[word] |= bit;
			if (mMidiRouting.IsBothHeld(note))
				bothHeldMasks[word] |= bit;
		}
	}
	if (!neuralMode)
	{
		for (std::size_t i = 0; i < kHeldNoteMaskWords; ++i)
		{
			mUISnapshotLeftHeldNoteMasks[i].store(leftHeldMasks[i], std::memory_order_relaxed);
			mUISnapshotRightHeldNoteMasks[i].store(rightHeldMasks[i], std::memory_order_relaxed);
			mUISnapshotBothHeldNoteMasks[i].store(bothHeldMasks[i], std::memory_order_relaxed);
		}
	}

	mUISnapshotSplitPoint.store(
		neuralMode ? mNeuralSplitCursor.SplitPoint() : mSplitAlgorithm->SplitPoint(),
		std::memory_order_relaxed);
	mUISnapshotNeuralMode.store(neuralMode, std::memory_order_relaxed);
	mUISnapshotNeuralInterpolating.store(mNeuralInterpolationActive, std::memory_order_relaxed);
	mUISnapshotSequence.fetch_add(1, std::memory_order_release);
}

bool IntelliSplit::ReadUISnapshot(UISnapshot& snapshot, std::uint32_t& sequence) const
{
	const std::uint32_t before = mUISnapshotSequence.load(std::memory_order_acquire);
	if (before & 1u)
		return false;

	const bool neuralMode = mUISnapshotNeuralMode.load(std::memory_order_relaxed);
	std::array<std::uint32_t, kHeldNoteMaskWords> leftHeldMasks{};
	std::array<std::uint32_t, kHeldNoteMaskWords> rightHeldMasks{};
	std::array<std::uint32_t, kHeldNoteMaskWords> bothHeldMasks{};
	if (!neuralMode)
	{
		for (std::size_t i = 0; i < kHeldNoteMaskWords; ++i)
		{
			leftHeldMasks[i] = mUISnapshotLeftHeldNoteMasks[i].load(std::memory_order_relaxed);
			rightHeldMasks[i] = mUISnapshotRightHeldNoteMasks[i].load(std::memory_order_relaxed);
			bothHeldMasks[i] = mUISnapshotBothHeldNoteMasks[i].load(std::memory_order_relaxed);
		}
	}

	for (std::size_t i = 0; i < snapshot.levels.size(); ++i)
	{
		snapshot.levels[i] = mUISnapshotActivity[i].load(std::memory_order_relaxed);
		snapshot.bothHandLevels[i] = 0.f;
		if (neuralMode)
		{
			snapshot.leftHandLevels[i] =
				mUISnapshotNeuralLeftActivity[i].load(std::memory_order_relaxed);
			snapshot.rightHandLevels[i] =
				mUISnapshotNeuralRightActivity[i].load(std::memory_order_relaxed);
		}
		else
		{
			const std::size_t word = i / 32;
			const std::uint32_t bit = std::uint32_t{1} << (i % 32);
			snapshot.leftHandLevels[i] = (leftHeldMasks[word] & bit) ? 1.f : 0.f;
			snapshot.rightHandLevels[i] = (rightHeldMasks[word] & bit) ? 1.f : 0.f;
			snapshot.bothHandLevels[i] = (bothHeldMasks[word] & bit) ? 1.f : 0.f;
		}
	}

	snapshot.markerPosition = mUISnapshotSplitPoint.load(std::memory_order_relaxed);
	snapshot.neuralMode = neuralMode;
	snapshot.neuralInterpolating =
		mUISnapshotNeuralInterpolating.load(std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_acquire);

	const std::uint32_t after = mUISnapshotSequence.load(std::memory_order_acquire);
	if (before != after || (after & 1u))
		return false;

	sequence = after;
	return true;
}

void IntelliSplit::DecayNeuralVisualization(float p) noexcept
{
	for (std::size_t note = 0; note < intellisplit::kNumKeys; ++note)
	{
		if (!mNeuralLeftHeldNotes[note])
			mNeuralLeftActivity[note] = Utils::Smooth(mNeuralLeftActivity[note], 0.f, p);
		if (!mNeuralRightHeldNotes[note])
			mNeuralRightActivity[note] = Utils::Smooth(mNeuralRightActivity[note], 0.f, p);
	}
}

void IntelliSplit::RecordNeuralVisualizationNoteOn(int note, bool leftHand) noexcept
{
	if (!mNeuralMode || note < 0 || note >= intellisplit::kNumKeys)
		return;

	auto& heldNotes = leftHand ? mNeuralLeftHeldNotes[static_cast<std::size_t>(note)]
		: mNeuralRightHeldNotes[static_cast<std::size_t>(note)];
	auto& activity = leftHand ? mNeuralLeftActivity[static_cast<std::size_t>(note)]
		: mNeuralRightActivity[static_cast<std::size_t>(note)];
	auto& previousActivity = leftHand
		? mNeuralRightActivity[static_cast<std::size_t>(note)]
		: mNeuralLeftActivity[static_cast<std::size_t>(note)];
	heldNotes = true;
	activity = 1.f;
	previousActivity = 0.f;
}

void IntelliSplit::RecordNeuralVisualizationNoteOff(int note, bool leftHand) noexcept
{
	if (!mNeuralMode || note < 0 || note >= intellisplit::kNumKeys)
		return;

	auto& heldNotes = leftHand ? mNeuralLeftHeldNotes[static_cast<std::size_t>(note)]
		: mNeuralRightHeldNotes[static_cast<std::size_t>(note)];
	heldNotes = false;
}

void IntelliSplit::ResetNeuralVisualization() noexcept
{
	mNeuralLeftActivity.fill(0.f);
	mNeuralRightActivity.fill(0.f);
	mNeuralLeftHeldNotes.fill(0);
	mNeuralRightHeldNotes.fill(0);
}

void IntelliSplit::UpdateNeuralSplitCursor(int note, intellisplit::TrainingHand hand) noexcept
{
	const auto splitParameters = GetSplitParameters();
	const float splitPoint =
		mNeuralSplitCursor.ObserveClassifiedNote(note, hand, splitParameters);
	mSplitAlgorithm->SetSplitPointImmediately(splitPoint);
}

intellisplit::TrainingHand IntelliSplit::AssignNeuralInterpolatedNote(
	int note,
	bool hasTrajectory,
	float trajectorySplitPoint) noexcept
{
	mNeuralInterpolationActive = true;
	const auto splitParameters = GetSplitParameters();
	const auto hand = hasTrajectory
		? mNeuralSplitCursor.AssignInterpolatedNote(
			note, splitParameters, trajectorySplitPoint)
		: mNeuralSplitCursor.AssignInterpolatedNote(note, splitParameters);
	mSplitAlgorithm->SetSplitPointImmediately(mNeuralSplitCursor.SplitPoint());
	return hand;
}

void IntelliSplit::ApplyPendingUICommands()
{
	// UI and host callbacks enqueue hand flags; only the DSP thread mutates routing state.
	const std::uint32_t pendingReleases =
		mPendingHandNoteReleases.exchange(0, std::memory_order_acq_rel);
	if (pendingReleases & kReleaseLeftHand)
		ReleaseTrackedOutputNotesForHand(true);
	if (pendingReleases & kReleaseRightHand)
		ReleaseTrackedOutputNotesForHand(false);
	if (pendingReleases != 0)
		PublishUISnapshot();

	if (mCancelResetRequested.exchange(false, std::memory_order_acq_rel))
		mSplitAlgorithm->CancelReset();

	const int requestedAlgorithm = mPendingAlgorithmIndex.exchange(-1, std::memory_order_acq_rel);
	const bool presetLoadPending = mPresetLoadPending.exchange(false, std::memory_order_acq_rel);
	const bool trainingRoutingResetPending =
		mTrainingRoutingResetPending.exchange(false, std::memory_order_acq_rel);
	const bool requestedAlgorithmIsValid =
		requestedAlgorithm >= 0 && requestedAlgorithm < intellisplit::kNumAlgorithmModes;
	const bool requestedNeuralMode = requestedAlgorithm == kNeuralAlgorithmIndex;
	const bool neuralModeChanged = requestedAlgorithmIsValid && requestedNeuralMode != mNeuralMode;
	const bool algorithmChanged = requestedAlgorithmIsValid && !requestedNeuralMode &&
		mSplitAlgorithm != mSplitAlgorithms[static_cast<std::size_t>(requestedAlgorithm)].get();
	if (!algorithmChanged && !neuralModeChanged && !presetLoadPending && !trainingRoutingResetPending)
		return;

	const intellisplit::SplitParameters splitParameters = GetSplitParameters();

	ReleaseTrackedOutputNotes();
	for (auto& algorithm : mSplitAlgorithms)
	{
		for (std::size_t note = 0; note < intellisplit::kMidiNoteCount; ++note)
			algorithm->NoteOff(static_cast<intellisplit::MidiNote>(note));
		algorithm->Evolve(1.0f, splitParameters);
	}

	mMidiRouting.Clear();

	if (requestedAlgorithmIsValid)
	{
		if (!requestedNeuralMode)
			mSplitAlgorithm = mSplitAlgorithms[static_cast<std::size_t>(requestedAlgorithm)].get();
	}
	if (neuralModeChanged)
	{
		mNeuralMode = requestedNeuralMode;
		++mNeuralSessionGeneration;
		mNeuralScheduleHead = 0;
		mNeuralScheduleCount = 0;
	}
	if (trainingRoutingResetPending || presetLoadPending)
	{
		++mNeuralSessionGeneration;
		mNeuralScheduleHead = 0;
		mNeuralScheduleCount = 0;
	}
	if (neuralModeChanged || trainingRoutingResetPending || presetLoadPending)
	{
		ResetNeuralVisualization();
		mNeuralInterpolationActive = false;
		mNeuralSplitCursor.Reset(static_cast<float>(GetParam(kSplit)->Value()));
		mResetDeadlineSample = 0;
		mNeuralResetPending = false;
	}
	mSplitAlgorithm->Reset(static_cast<float>(GetParam(kSplit)->Value()));
	PublishUISnapshot();
}

void IntelliSplit::UpdateSmoothingCoefficient() noexcept
{
	mSmoothingCoefficient.store(
		Utils::ComputeSmoothingP(
			static_cast<float>(intellisplit::kUpdateIntervalMs),
			static_cast<float>(GetParam(kParamPSmooth)->Value())),
		std::memory_order_relaxed);
}

intellisplit::SplitParameters IntelliSplit::GetSplitParameters() const
{
	intellisplit::SplitParameters parameters;
	parameters.range = static_cast<int>(GetParam(kParamRange)->Value());
	parameters.minimumNote = GetParam(kOutputMin)->Int();
	parameters.maximumNote = GetParam(kOutputMax)->Int();
	const float resistance = static_cast<float>(GetParam(kCursorResistance)->Value() / 100.0);
	parameters.maximumSplitPointStep = intellisplit::kMaximumSplitPointStep -
		resistance * (intellisplit::kMaximumSplitPointStep - intellisplit::kMinimumSplitPointStep);
	return parameters;
}

void IntelliSplit::StartTrainingCapture(intellisplit::TrainingHand hand)
{
	const intellisplit::DatasetTrainingState trainingState = mTrainingDatasetWorker.TrainingState();
	if (trainingState == intellisplit::DatasetTrainingState::Queued ||
		trainingState == intellisplit::DatasetTrainingState::Training)
	{
		if (GetUI())
			GetUI()->ShowMessageBox("Wait for training to finish before starting another capture.",
				"IntelliSplit Training", kMB_OK);
		return;
	}

	intellisplit::TrainingHand previousHand;
	const bool wasFullCapture =
		mTrainingCapture.CurrentHand(previousHand) &&
		previousHand == intellisplit::TrainingHand::Full;
	mTrainingCapture.Stop();
	if (wasFullCapture && hand != intellisplit::TrainingHand::Full)
		mPendingAlgorithmIndex.store(GetParam(kAlgorithm)->Int(), std::memory_order_release);
	if (!mTrainingCapture.Begin(hand))
	{
		if (GetUI())
			GetUI()->ShowMessageBox("Could not start the training capture.", "IntelliSplit Training", kMB_OK);
		return;
	}

	if (hand == intellisplit::TrainingHand::Full)
		mPendingAlgorithmIndex.store(
			static_cast<int>(kSmoothDynamicAlgorithmIndex), std::memory_order_release);
	mTrainingRoutingResetPending.store(true, std::memory_order_release);
	RefreshTrainingStatus();
}

void IntelliSplit::ToggleTrainingCapturePause()
{
	if (!mTrainingCapture.Pause() && !mTrainingCapture.Resume())
	{
		if (GetUI())
			GetUI()->ShowMessageBox("Start a RIGHT, LEFT or FULL capture before pausing.", "IntelliSplit Training", kMB_OK);
		return;
	}

	RefreshTrainingStatus();
}

void IntelliSplit::StopTrainingCapture()
{
	intellisplit::TrainingHand trainingHand;
	const bool wasFullCapture =
		mTrainingCapture.CurrentHand(trainingHand) &&
		trainingHand == intellisplit::TrainingHand::Full;
	mTrainingCapture.Stop();
	if (wasFullCapture)
		mPendingAlgorithmIndex.store(GetParam(kAlgorithm)->Int(), std::memory_order_release);
	mTrainingRoutingResetPending.store(true, std::memory_order_release);
	RefreshTrainingStatus();
}

void IntelliSplit::StartNativeTraining()
{
	StopTrainingCapture();
	std::string error;
	if (!mTrainingDatasetWorker.RequestTraining(error))
	{
		if (GetUI())
			GetUI()->ShowMessageBox(error.c_str(), "IntelliSplit Training", kMB_OK);
		return;
	}
	RefreshTrainingStatus();
}

void IntelliSplit::ExportTrainingDataset(const char* path)
{
	std::string error;
	if (!mTrainingDatasetWorker.ExportCsv(path, error))
	{
		if (GetUI())
			GetUI()->ShowMessageBox(error.c_str(), "IntelliSplit Training", kMB_OK);
		return;
	}

	if (GetUI())
		GetUI()->ShowMessageBox("Training CSV exported.", "IntelliSplit Training", kMB_OK);
}

void IntelliSplit::ImportTrainingDataset(const char* path)
{
	std::string error;
	if (!mTrainingDatasetWorker.ImportCsv(path, error))
	{
		if (GetUI())
			GetUI()->ShowMessageBox(error.c_str(), "IntelliSplit Training", kMB_OK);
		return;
	}

	RefreshTrainingStatus();
	if (GetUI())
		GetUI()->ShowMessageBox("Sequence CSV loaded. Press TRAIN to build the model.",
			"IntelliSplit Training", kMB_OK);
}

void IntelliSplit::RefreshTrainingStatus()
{
	if (mPauseCaptureButton)
		mPauseCaptureButton->SetLabelStr(
			mTrainingCapture.IsPaused() ? "RESUME" : "PAUSE");
	if (mTrainingStatusControl)
		mTrainingStatusControl->SetDirty(false);
}

void IntelliSplit::UpdateNeuralControls()
{
	const bool neuralSelected = GetParam(kAlgorithm)->Int() == kNeuralAlgorithmIndex;
	if (mDecayTimeControl)
		mDecayTimeControl->SetDirty(false);
	if (mNeuralLatencyControl)
	{
		mNeuralLatencyControl->Hide(!neuralSelected);
		mNeuralLatencyControl->SetDirty(false);
	}
	const int algorithm = GetParam(kAlgorithm)->Int();
	const bool smoothOrNeuralSelected =
		algorithm == static_cast<int>(kSmoothDynamicAlgorithmIndex) ||
		algorithm == kNeuralAlgorithmIndex;
	if (mCursorResistanceControl)
	{
		mCursorResistanceControl->Hide(!smoothOrNeuralSelected);
		mCursorResistanceControl->SetDirty(false);
	}
	if (mGlobalSearchControl)
	{
		mGlobalSearchControl->Hide(!neuralSelected);
		mGlobalSearchControl->SetDirty(false);
	}
	if (mNeuralStatusLedControl)
	{
		mNeuralStatusLedControl->Hide(!neuralSelected);
		mNeuralStatusLedControl->SetDirty(false);
	}
}

void IntelliSplit::UpdateChannelModeButtons()
{
	const double mode = GetParam(kButtonGroup)->GetNormalized();
	const auto updateButton = [](IVButtonControl* button, bool selected) {
		if (!button)
			return;
		button->SetValue(selected ? 1.0 : 0.0);
		button->SetDirty(false);
	};

	updateButton(mLeftModeButton, mode == intellisplit::kChannelModeLeft);
	updateButton(mMixModeButton, mode == intellisplit::kChannelModeMix);
	updateButton(mRightModeButton, mode == intellisplit::kChannelModeRight);
}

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

bool IntelliSplit::SavePresetFile(const char* path) const
{
	if (!path || !path[0])
		return false;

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
}

bool IntelliSplit::LoadPresetFile(const char* path)
{
	if (!path || !path[0])
		return false;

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
	constexpr std::uint64_t kMaxModelBytes = 64u * 1024u * 1024u;
	std::string modelMarker;
	std::uint64_t modelSize = 0;
	if (!(preset >> modelMarker >> modelSize) || modelMarker != "MODEL_BYTES" ||
		modelSize > kMaxModelBytes)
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
}

void IntelliSplit::OnRestoreState()
{
	Plugin::OnRestoreState();
	mPresetLoadPending.store(true, std::memory_order_release);
	UpdateSmoothingCoefficient();
	mNeuralInferenceWorker.SetGlobalSearchEnabled(GetParam(kGlobalSearch)->Bool());
	UpdateChannelModeButtons();
	UpdateNeuralControls();
}

void IntelliSplit::OnUIOpen()
{
	mNeedsUISnapshot = true;
	mNeuralInferenceWorker.SetGlobalSearchEnabled(GetParam(kGlobalSearch)->Bool());
	UpdateNeuralControls();
	Plugin::OnUIOpen();
}

int IntelliSplit::TransposeNoteByOctaves(int note, int octaves) const
{
	note += octaves * 12;

	if (note < 0 || note >= intellisplit::kNumKeys)
		return -1;

	return note;
}

void IntelliSplit::OnUIClose()
{
	mBarGraphControl = nullptr;
	mTrainingStatusControl = nullptr;
	mPauseCaptureButton = nullptr;
	mDecayTimeControl = nullptr;
	mNeuralLatencyControl = nullptr;
	mCursorResistanceControl = nullptr;
	mGlobalSearchControl = nullptr;
	mNeuralStatusLedControl = nullptr;
	mPendingNeuralIndicator.store(NeuralIndicatorEvent::None, std::memory_order_release);
	mLeftModeButton = nullptr;
	mMixModeButton = nullptr;
	mRightModeButton = nullptr;
	mNeedsUISnapshot = false;
	Plugin::OnUIClose();
}

void IntelliSplit::OnIdle()
{
	RefreshTrainingStatus();
	UpdateNeuralControls();
	const NeuralIndicatorEvent indicator =
		mPendingNeuralIndicator.exchange(NeuralIndicatorEvent::None, std::memory_order_acq_rel);
	if (mNeuralStatusLedControl && indicator != NeuralIndicatorEvent::None)
		mNeuralStatusLedControl->Pulse(indicator == NeuralIndicatorEvent::Timeout);
	std::vector<std::uint8_t> trainedModelBytes;
	intellisplit::DatasetTrainingMetrics trainingMetrics;
	bool trainingSucceeded = false;
	std::string trainingError;
	if (mTrainingDatasetWorker.TakeTrainingResult(
		trainedModelBytes, trainingMetrics, trainingSucceeded, trainingError))
	{
		if (!trainingSucceeded)
		{
			if (GetUI())
				GetUI()->ShowMessageBox(trainingError.c_str(), "IntelliSplit Training", kMB_OK);
		}
		else
		{
			std::string modelError;
			std::vector<std::uint8_t> presetModelBytes;
			try
			{
				intellisplit::NeuralSequenceModel sequenceModel;
				if (!intellisplit::DeserializeNeuralSequenceModel(
					trainedModelBytes.data(), trainedModelBytes.size(), sequenceModel, modelError))
				{
					if (GetUI())
						GetUI()->ShowMessageBox(modelError.c_str(), "IntelliSplit Training", kMB_OK);
				}
				else
				{
					presetModelBytes = trainedModelBytes;
					if (!mNeuralInferenceWorker.RequestModelLoad(std::move(trainedModelBytes)))
					{
						if (GetUI())
							GetUI()->ShowMessageBox("Could not queue the trained model for loading.",
								"IntelliSplit Training", kMB_OK);
					}
					else
					{
						mNeuralModelBytes = std::move(presetModelBytes);
						char message[320];
						std::snprintf(message, sizeof(message),
							"Sequence model trained and queued.\nTemplates: %zu; FULL target: %zu notes.\nAlignment: %.1f%%.",
							trainingMetrics.trainingExamples, trainingMetrics.validationExamples,
							trainingMetrics.accuracy * 100.0f);
						if (GetUI())
							GetUI()->ShowMessageBox(message, "IntelliSplit Training", kMB_OK);
					}
				}
			}
			catch (const std::bad_alloc&)
			{
				if (GetUI())
					GetUI()->ShowMessageBox("Not enough memory to activate the trained model.",
						"IntelliSplit Training", kMB_OK);
			}
		}
	}

	const auto modelStatus = mNeuralInferenceWorker.ModelStatus();
	if (modelStatus != mLastNeuralModelStatus)
	{
		mLastNeuralModelStatus = modelStatus;
		if (modelStatus == intellisplit::NeuralModelStatus::Failed && GetUI())
		{
			const std::string error = mNeuralInferenceWorker.ModelError();
			GetUI()->ShowMessageBox(error.empty() ? "Neural model processing failed; uncertain notes will use cursor interpolation."
				: error.c_str(), "IntelliSplit Neural", kMB_OK);
		}
	}

	UISnapshot snapshot;
	std::uint32_t sequence = 0;
	if (!ReadUISnapshot(snapshot, sequence))
		return;

	if (sequence == 0)
	{
		snapshot.markerPosition = static_cast<float>(GetParam(kSplit)->Value());
		snapshot.neuralMode = GetParam(kAlgorithm)->Int() == kNeuralAlgorithmIndex;
	}

	if (!mNeedsUISnapshot && sequence == mLastUISnapshotSequence)
		return;

	SendControlMsgFromDelegate(
		kBarGraphControl,
		IBarGraphControl<intellisplit::kNumKeys>::kSnapshotMessageTag,
		static_cast<int>(sizeof(snapshot)),
		&snapshot);

	mLastUISnapshotSequence = sequence;
	mNeedsUISnapshot = false;
}
#endif
