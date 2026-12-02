#include "IntelliSplit.h"
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "Utils.h"

#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string>

using namespace iplug;
using namespace iplug::igraphics;

namespace
{
constexpr int kMaxOctaveShift = intellisplit::kNumKeys / 12;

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
		g.FillRoundRect(graphSurface, IRECT(mRECT.L + 10.f, mRECT.T + 267.f, mRECT.R - 10.f, mRECT.B - 7.f), 3.f);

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
			"NOTE ACTIVITY", IRECT(mRECT.L + 16.f, mRECT.T + 267.f, mRECT.L + 125.f, mRECT.T + 284.f));
		g.DrawText(IText(11.f, muted, nullptr, EAlign::Far, EVAlign::Middle),
			"128 KEYS", IRECT(mRECT.R - 110.f, mRECT.T + 267.f, mRECT.R - 16.f, mRECT.T + 284.f));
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
}

IntelliSplit::IntelliSplit(const InstanceInfo& info)
	: Plugin(info, MakeConfig(kNumParams, intellisplit::kNumPresets))
	, mSplitAlgorithms{std::make_unique<intellisplit::DynamicSplitAlgorithm>(),
		std::make_unique<intellisplit::SmoothedDynamicSplitAlgorithm>()}
	, mSplitAlgorithm(mSplitAlgorithms[0].get())
{
	for (auto& level : mUISnapshotActivity)
		level.store(0.0f, std::memory_order_relaxed);

	GetParam(kParamPSmooth)->InitDouble("Decay Time", 500., 0., 10000., 1., "ms");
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
	GetParam(kAlgorithm)->InitEnum("Split Algorithm", 0, {"Dynamic", "Smooth Dynamic"});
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

		const float margin = 12.f;
		const float innerWidth = bounds.W() - 2.f * margin;
		const float topGap = 4.f;
		const float topRowY = bounds.T + 44.f;
		const float knobHeight = 62.f;
		const float numberHeight = 50.f;

		float controlX = bounds.L + margin;
		const float minMaxWidth = 56.f;
		const IRECT minRect = IRECT::MakeXYWH(controlX, topRowY + 6.f, minMaxWidth, numberHeight);
		controlX = minRect.R + topGap;
		const IRECT smoothRect = IRECT::MakeXYWH(controlX, topRowY, 72.f, knobHeight);
		controlX = smoothRect.R + topGap;
		const IRECT rangeRect = IRECT::MakeXYWH(controlX, topRowY, 104.f, knobHeight);
		controlX = rangeRect.R + topGap;
		const IRECT resetRect = IRECT::MakeXYWH(controlX, topRowY, 56.f, knobHeight);
		controlX = resetRect.R + topGap;
		const IRECT maxRect = IRECT::MakeXYWH(controlX, topRowY + 6.f, minMaxWidth, numberHeight);

		pGraphics->AttachControl(new IVNumberBoxControl(minRect, kOutputMin, nullptr, "MIN", numberBoxStyle, true, intellisplit::kDefaultMinimumNote, 0, intellisplit::kNumKeys - 1, "%0.0f", false));
		auto decayTimeKnob = new IVKnobControl(smoothRect, kParamPSmooth, "DECAY TIME", knobStyle);
		decayTimeKnob->SetPointerThickness(3.5f);
		pGraphics->AttachControl(decayTimeKnob);
		auto handReachKnob = new IVKnobControl(rangeRect, kParamRange, "HAND REACH (ST)", knobStyle);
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

		mOldLeftChannel = GetParam(kOutputChannelSx)->Int() - 1;
		mOldRightChannel = GetParam(kOutputChannelDx)->Int() - 1;

		auto numberBoxHandler = [this](IControl* pCaller)
			{
				int paramIdx = pCaller->GetParamIdx();
				DBGMSG("Handler chiamato da paramIdx=%d\n", paramIdx);

				if (paramIdx == kOutputChannelSx)
				{
					int channel = static_cast<IVNumberBoxControl*>(pCaller)->GetRealValue() - 1;
					SendAllNotesOffFromUI(mOldLeftChannel);
					mOldLeftChannel = channel;
				}
				else if (paramIdx == kOutputChannelDx)
				{
					int channel = static_cast<IVNumberBoxControl*>(pCaller)->GetRealValue() - 1;
					SendAllNotesOffFromUI(mOldRightChannel);
					mOldRightChannel = channel;
				}
				else if (paramIdx == kSplit)
				{
					if (mBarGraphControl)
						mBarGraphControl->SetMarkerPos(static_cast<float>(GetParam(kSplit)->Value()));
				}
				else if (paramIdx == kOutputTrasSx)
				{
					int channel = GetParam(kOutputChannelSx)->Int() - 1;
					SendAllNotesOffFromUI(channel);

				}
				else if (paramIdx == kOutputTrasDx)
				{
					int channel = GetParam(kOutputChannelDx)->Int() - 1;
					SendAllNotesOffFromUI(channel);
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

		const float graphY = bounds.T + 285.f;
		mBarGraphControl = new IBarGraphControl<intellisplit::kNumKeys>(
			IRECT::MakeXYWH(bounds.L + margin, graphY, innerWidth, bounds.B - graphY - 10.f));
		pGraphics->AttachControl(mBarGraphControl, kBarGraphControl);

		UISnapshot initialSnapshot;
		std::uint32_t snapshotSequence = 0;
		if (!ReadUISnapshot(initialSnapshot, snapshotSequence) || snapshotSequence == 0)
			initialSnapshot.markerPosition = static_cast<float>(GetParam(kSplit)->Value());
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
	bool publishUISnapshot = false;

	if (mCurrentSample >= mNextEvolveSample)
	{
		const float pSmooth = Utils::ComputeSmoothingP(intellisplit::kUpdateIntervalMs, GetParam(kParamPSmooth)->Value());
		intellisplit::SplitParameters splitParameters;
		splitParameters.range = static_cast<int>(GetParam(kParamRange)->Value());
		splitParameters.minimumNote = GetParam(kOutputMin)->Int();
		splitParameters.maximumNote = GetParam(kOutputMax)->Int();
		mSplitAlgorithm->Evolve(pSmooth, splitParameters);
		mNextEvolveSample = mCurrentSample + static_cast<std::int64_t>(GetSampleRate() / PLUG_FPS);
		publishUISnapshot = true;
	}

	mCurrentSample = blockEnd;

	if (!mSplitAlgorithm->IsJustReset() && !mSplitAlgorithm->HasHeldNotes() && mResetDeadlineSample <= blockEnd) {
		const float splitPoint = GetParam(kSplit)->Value();
		mSplitAlgorithm->Reset(splitPoint);
		publishUISnapshot = true;
	}

	if (publishUISnapshot)
		PublishUISnapshot();
}

void IntelliSplit::ProcessMidiMsg(const IMidiMsg& msg)
{
	ApplyPendingUICommands();

	int msgType = msg.StatusMsg();
	const int note = msg.NoteNumber();
	const auto midiNote = static_cast<intellisplit::MidiNote>(note);

	const int channel = msg.Channel();
	const int velocity = msg.Velocity();
	if (msgType == IMidiMsg::kNoteOn && velocity == 0)
		msgType = IMidiMsg::kNoteOff;

	const int outCh1 = GetParam(kOutputChannelSx)->Int() - 1;
	const int outCh2 = GetParam(kOutputChannelDx)->Int() - 1;

	IMidiMsg outMsg;

	switch (msgType)
	{
	case IMidiMsg::kNoteOn:
	{
		mChannelNoteByInputChannel[channel] = midiNote;

		const float pSmooth = Utils::ComputeSmoothingP(intellisplit::kUpdateIntervalMs, GetParam(kParamPSmooth)->Value());
		intellisplit::SplitParameters splitParameters;
		splitParameters.range = static_cast<int>(GetParam(kParamRange)->Value());
		splitParameters.minimumNote = GetParam(kOutputMin)->Int();
		splitParameters.maximumNote = GetParam(kOutputMax)->Int();
		const auto assignment = mSplitAlgorithm->NoteOn(midiNote, splitParameters, pSmooth);
		PublishUISnapshot();
		const int splitType = GetParam(kButtonGroup)->Value();

		if (assignment == intellisplit::HandAssignment::Both)
		{
			IMidiMsg outMsgR, outMsgL;

			if (splitType >= 0) {
				const int transposedNote = TransposeNoteByOctaves(note, GetParam(kOutputTrasDx)->Int());
				if (transposedNote >= 0) {
					outMsgR.MakeNoteOnMsg(transposedNote, velocity, msg.mOffset, outCh2);
					mRightNotes.push_back(midiNote);
					SendMidiMsg(outMsgR);
				}
			}

			if (splitType <= 0) {
				const int transposedNote = TransposeNoteByOctaves(note, GetParam(kOutputTrasSx)->Int());
				if (transposedNote >= 0) {
					outMsgL.MakeNoteOnMsg(transposedNote, velocity, msg.mOffset, outCh1);
					mLeftNotes.push_back(midiNote);
					SendMidiMsg(outMsgL);
				}
			}
		}
		else {
			const bool leftHand = assignment == intellisplit::HandAssignment::Left;
			const int octaveShift = leftHand ? GetParam(kOutputTrasSx)->Int() : GetParam(kOutputTrasDx)->Int();
			const int transposedNote = TransposeNoteByOctaves(note, octaveShift);
			if (transposedNote >= 0) {
				const int outCh = leftHand ? outCh1 : outCh2;
				outMsg.MakeNoteOnMsg(transposedNote, velocity, msg.mOffset, outCh);
				if (leftHand)
					mLeftNotes.push_back(midiNote);
				else
					mRightNotes.push_back(midiNote);
				SendMidiMsg(outMsg);
			}
		}
		break;
	}
	case IMidiMsg::kNoteOff:
	{
		if (mLeftNotes.contains(midiNote))
		{
			const int noteTransA = TransposeNoteByOctaves(note, GetParam(kOutputTrasSx)->Int());
			if (noteTransA >= 0)
			{
				outMsg.MakeNoteOffMsg(noteTransA, msg.mOffset, outCh1);
				SendMidiMsg(outMsg);
			}
			mLeftNotes.remove_value(midiNote);
		}

		if (mRightNotes.contains(midiNote))
		{
			const int noteTransB = TransposeNoteByOctaves(note, GetParam(kOutputTrasDx)->Int());
			if (noteTransB >= 0)
			{
				outMsg.MakeNoteOffMsg(noteTransB, msg.mOffset, outCh2);
				SendMidiMsg(outMsg);
			}
			mRightNotes.remove_value(midiNote);
		}

		mSplitAlgorithm->NoteOff(midiNote);

		mResetDeadlineSample = mCurrentSample + static_cast<std::int64_t>((GetParam(kTimeReset)->Value() / 1000.0) * GetSampleRate());
		break;
	}

	case IMidiMsg::kPolyAftertouch:
	{
		const int pressure = msg.PolyAfterTouch();
		const bool leftHand = mLeftNotes.contains(midiNote);

		if (leftHand && mRightNotes.contains(midiNote))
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

		if (mAllNotesOffFromUI.load() && cc == IMidiMsg::EControlChangeMsg::kAllNotesOff)
		{
			outMsg.MakeControlChangeMsg(cc, val, channel, msg.mOffset);
			SendMidiMsg(outMsg);
			mAllNotesOffFromUI.store(false);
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
		const int bendVal = msg.PitchWheel();

		if (channel == 0)
		{
			outMsg.MakePitchWheelMsg(bendVal, outCh1, msg.mOffset);
			IMidiMsg outMsg2;
			outMsg2.MakePitchWheelMsg(bendVal, outCh2, msg.mOffset);
			SendMidiMsg(outMsg);
			SendMidiMsg(outMsg2);
		}
		else
		{
			const std::uint8_t noteOnChannel = mChannelNoteByInputChannel[channel];
			outMsg.MakePitchWheelMsg(bendVal, mLeftNotes.contains(noteOnChannel) ? outCh1 : outCh2, msg.mOffset);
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

void IntelliSplit::OnParamChange(int paramIdx, EParamSource source, int sampleOffset)
{
	if (paramIdx == kSplit)
		mCancelResetRequested.store(true, std::memory_order_release);
	else if (paramIdx == kAlgorithm)
		mPendingAlgorithmIndex.store(GetParam(kAlgorithm)->Int(), std::memory_order_release);

	Plugin::OnParamChange(paramIdx, source, sampleOffset);
}

void IntelliSplit::PublishUISnapshot()
{
	// Odd sequence values mark a write in progress so the UI can discard partial snapshots.
	mUISnapshotSequence.fetch_add(1, std::memory_order_acq_rel);

	const auto& activity = mSplitAlgorithm->GetActivity();
	for (std::size_t i = 0; i < activity.size(); ++i)
		mUISnapshotActivity[i].store(activity[i], std::memory_order_relaxed);

	mUISnapshotSplitPoint.store(mSplitAlgorithm->SplitPoint(), std::memory_order_relaxed);
	mUISnapshotSequence.fetch_add(1, std::memory_order_release);
}

bool IntelliSplit::ReadUISnapshot(UISnapshot& snapshot, std::uint32_t& sequence) const
{
	const std::uint32_t before = mUISnapshotSequence.load(std::memory_order_acquire);
	if (before & 1u)
		return false;

	for (std::size_t i = 0; i < snapshot.levels.size(); ++i)
		snapshot.levels[i] = mUISnapshotActivity[i].load(std::memory_order_relaxed);

	snapshot.markerPosition = mUISnapshotSplitPoint.load(std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_acquire);

	const std::uint32_t after = mUISnapshotSequence.load(std::memory_order_acquire);
	if (before != after || (after & 1u))
		return false;

	sequence = after;
	return true;
}

void IntelliSplit::ApplyPendingUICommands()
{
	if (mCancelResetRequested.exchange(false, std::memory_order_acq_rel))
		mSplitAlgorithm->CancelReset();

	const int requestedAlgorithm = mPendingAlgorithmIndex.exchange(-1, std::memory_order_acq_rel);
	const bool presetLoadPending = mPresetLoadPending.exchange(false, std::memory_order_acq_rel);
	const bool requestedAlgorithmIsValid =
		requestedAlgorithm >= 0 && requestedAlgorithm < intellisplit::kNumAlgorithms;
	const bool algorithmChanged = requestedAlgorithmIsValid &&
		mSplitAlgorithm != mSplitAlgorithms[static_cast<std::size_t>(requestedAlgorithm)].get();
	if (!algorithmChanged && !presetLoadPending)
		return;

	const bool hadHeldNotes = mSplitAlgorithm->HasHeldNotes() || mLeftNotes.size() > 0 || mRightNotes.size() > 0;
	intellisplit::SplitParameters splitParameters;
	splitParameters.range = static_cast<int>(GetParam(kParamRange)->Value());
	splitParameters.minimumNote = GetParam(kOutputMin)->Int();
	splitParameters.maximumNote = GetParam(kOutputMax)->Int();

	for (auto& algorithm : mSplitAlgorithms)
	{
		for (std::size_t note = 0; note < intellisplit::kMidiNoteCount; ++note)
			algorithm->NoteOff(static_cast<intellisplit::MidiNote>(note));
		algorithm->Evolve(1.0f, splitParameters);
	}

	mLeftNotes.clear();
	mRightNotes.clear();

	if (hadHeldNotes && !presetLoadPending)
	{
		IMidiMsg allNotesOff;
		allNotesOff.MakeControlChangeMsg(IMidiMsg::kAllNotesOff, 0, GetParam(kOutputChannelSx)->Int() - 1);
		SendMidiMsg(allNotesOff);
		allNotesOff.MakeControlChangeMsg(IMidiMsg::kAllNotesOff, 0, GetParam(kOutputChannelDx)->Int() - 1);
		SendMidiMsg(allNotesOff);
	}

	if (algorithmChanged)
		mSplitAlgorithm = mSplitAlgorithms[static_cast<std::size_t>(requestedAlgorithm)].get();
	mSplitAlgorithm->Reset(static_cast<float>(GetParam(kSplit)->Value()));
	PublishUISnapshot();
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

bool IntelliSplit::SavePresetFile(const char* path) const
{
	if (!path || !path[0])
		return false;

	std::ofstream preset(std::filesystem::u8path(path), std::ios::out | std::ios::trunc);
	if (!preset)
		return false;

	preset << "INTELLISPLIT_PRESET 1\n" << std::setprecision(17);
	for (int paramIdx = 1; paramIdx < kNumParams; ++paramIdx)
	{
		if (paramIdx == kBarGraphControl)
			continue;
		preset << paramIdx << ' ' << GetParam(paramIdx)->Value() << '\n';
	}

	return preset.good();
}

bool IntelliSplit::LoadPresetFile(const char* path)
{
	if (!path || !path[0])
		return false;

	std::ifstream preset(std::filesystem::u8path(path));
	if (!preset)
		return false;

	std::string signature;
	int version = 0;
	if (!(preset >> signature >> version) || signature != "INTELLISPLIT_PRESET" || version != 1)
		return false;

	std::array<double, kNumParams> values{};
	for (int paramIdx = 1; paramIdx < kNumParams; ++paramIdx)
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

	std::string trailingData;
	if (preset >> trailingData)
		return false;
	if (!preset.eof())
		return false;

	IMidiMsg allNotesOff;
	allNotesOff.MakeControlChangeMsg(IMidiMsg::kAllNotesOff, 0, GetParam(kOutputChannelSx)->Int() - 1);
	SendMidiMsgFromUI(allNotesOff);
	allNotesOff.MakeControlChangeMsg(IMidiMsg::kAllNotesOff, 0, GetParam(kOutputChannelDx)->Int() - 1);
	SendMidiMsgFromUI(allNotesOff);

	for (int paramIdx = 1; paramIdx < kNumParams; ++paramIdx)
	{
		if (paramIdx == kBarGraphControl)
			continue;
		SendParameterValueFromUI(paramIdx, GetParam(paramIdx)->ToNormalized(values[static_cast<std::size_t>(paramIdx)]));
	}

	mPresetLoadPending.store(true, std::memory_order_release);
	OnRestoreState();
	return true;
}

void IntelliSplit::OnRestoreState()
{
	Plugin::OnRestoreState();
	UpdateChannelModeButtons();
}

void IntelliSplit::OnUIOpen()
{
	mNeedsUISnapshot = true;
	Plugin::OnUIOpen();
}

int IntelliSplit::TransposeNoteByOctaves(int note, int octaves) const
{
	note += octaves * 12;

	if (note < 0 || note >= intellisplit::kNumKeys)
		return -1;

	return note;
}

void IntelliSplit::SendAllNotesOffFromUI(int channel)
{
	IMidiMsg msg;
	mAllNotesOffFromUI.store(true);
	msg.MakeControlChangeMsg(IMidiMsg::kAllNotesOff, 0, channel);
	SendMidiMsgFromUI(msg);
	DBGMSG("kAllNotesOff=%d\n", channel);
}

void IntelliSplit::OnUIClose()
{
	mBarGraphControl = nullptr;
	mLeftModeButton = nullptr;
	mMixModeButton = nullptr;
	mRightModeButton = nullptr;
	mNeedsUISnapshot = false;
	Plugin::OnUIClose();
}

void IntelliSplit::OnIdle()
{
	UISnapshot snapshot;
	std::uint32_t sequence = 0;
	if (!ReadUISnapshot(snapshot, sequence))
		return;

	if (sequence == 0)
		snapshot.markerPosition = static_cast<float>(GetParam(kSplit)->Value());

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
