#include "JPboxgroup.h"
#include "jp_box_factory.h"
#include <algorithm>
#include <chrono>
#include <unordered_map>
#include "../JPutils/jp_perf.h"
#include "../JPutils/jp_graph_index.h"

// Cue drafts, apply/cancel and synchronization of nested presets.
// The owning graph remains JPboxgroup: draft links borrow live FBOs and must
// be detached before graph deletion. Ownership is unchanged by this extraction.
namespace
{
    // These boxes can render staged parameters independently. Cameras acquire
    // the existing shared capture; images reuse the asynchronous decode cache.
    bool rendersCueDraft(int type)
    {
        return type == JPbox::SHADERBOX || type == JPbox::FRAMEDIFFERENCEBOX ||
            type == JPbox::ANALOGCOLORBOX || type == JPbox::TEXTBOX || type == JPbox::PAINTBOX || type == JPbox::IMAGEBOX || type == JPbox::CAMBOX;
    }
	void copyFboStraight(ofFbo &source, ofFbo &destination)
	{
		if (!source.isAllocated() || !destination.isAllocated()) return;
		ofPushStyle();
		destination.begin();
		ofClear(0, 0, 0, 0);
		ofEnableBlendMode(OF_BLENDMODE_DISABLED);
		ofSetColor(255);
		ofSetRectMode(OF_RECTMODE_CORNER);
		source.draw(0, 0, destination.getWidth(), destination.getHeight());
		destination.end();
		ofEnableAlphaBlending();
		ofPopStyle();
	}
}

bool JPboxgroup::setCueFromSelected()
{
	return setCueByIndex(openguinumber);
}

bool JPboxgroup::setCueByIndex(int index)
{
    jp_perf::Scope profile("cue.open");
	// The caller (setCueBoxByIndex / toggleCueBoxByIndex) sets the intended target
	// graph. clearCue() below resets targetPreset to nullptr, so capture and restore
	// it — otherwise a group-box cue would wrongly build its draft from the main graph.
	JPbox_preset *intendedTarget = cueState.targetPreset;
	if (index < 0 || index >= getCueTargetBoxSize())
	{
		clearCue();
		return false;
	}

	bool wasInspectorTarget = isCueDraftMode() && cueSelectedIndex() == cueState.sourceIndex;
	clearCue();
	cueState.targetPreset = intendedTarget;
	if (wasInspectorTarget && cueSelectedIndex() >= 0 && cueSelectedIndex() < getCueTargetBoxSize())
	{
		setControllers();
	}

	if (beginCueDraftForBoxIndex(index))
	{
		return true;
	}

	return false;
}

bool JPboxgroup::toggleCueByIndex(int index)
{
	cout << "toggleCueByIndex(" << index << ") targetBoxSize=" << getCueTargetBoxSize() << endl;
	if (index < 0 || index >= getCueTargetBoxSize())
	{
		cout << "  -> index out of range, clearCue" << endl;
		clearCue();
		return true;
	}
	cout << "  hasCue=" << hasCue() << " sourceIndex=" << cueState.sourceIndex << endl;
	if (hasCue() && cueState.sourceIndex == index)
	{
		cout << "  -> same index, clearing" << endl;
		clearCue();
		return true;
	}
	cout << "  -> calling setCueByIndex" << endl;
	return setCueByIndex(index);
}

void JPboxgroup::clearCue()
{
	jp_perf::Scope profile("cue.close");
	bool wasInspectorTarget = hasCue();
    endMappingEdit();
    endPaintEdit();
	removeCueAddedBoxesFromRealGraph();
	clearCueDraft();
	cueState.mode = CUE_NONE;
	cueState.sourceIndex = -1;
	cueState.previewIndex = -1;
	cueState.stagedActiveRenderIndex = -1;
	cueState.targetPreset = nullptr;
	cueFullscreenPreview = false;
	cueMonitorMode = CUE_MONITOR_FINAL_OUTPUT;
	cuePanelApplyArmed = false;
	pendingCueApply = false;
	pendingCueRebuild = false;
	if (wasInspectorTarget)
	{
		setControllers();
	}
}

bool JPboxgroup::applyCue()
{
	if (isCueDraftMode())
	{
		return applyCueDraftToSource();
	}
	if (isCueNormalPreviewMode())
	{
		if (cueState.stagedActiveRenderIndex >= 0 &&
			cueState.stagedActiveRenderIndex < getCueTargetBoxSize() &&
			cueState.stagedActiveRenderIndex != getCueTargetActiveRender())
		{
			updateTransition(cueState.stagedActiveRenderIndex);
		}
		return true;
	}
	return false;
}

bool JPboxgroup::hasCue() const
{
	return cueState.mode != CUE_NONE;
}
bool JPboxgroup::isCuePreparing() const { return cueState.mode == CUE_PREPARING || cueBuildForApply; }
bool JPboxgroup::cueBlocksEdits() const {
    return isCuePreparing() || cueState.mode == CUE_ERROR;
}

bool JPboxgroup::setCueBoxByIndex(int index)
{
	// Global cue: always target the main-graph tree.
	cueState.targetPreset = nullptr;
	return setCueByIndex(index);
}

bool JPboxgroup::setCueBoxByName(string boxName)
{
	cueState.targetPreset = nullptr;
	return setCueByIndex(findCueTargetBoxIndexByName(boxName));
}

bool JPboxgroup::toggleCueBoxByIndex(int index)
{
	cout << "toggleCueBoxByIndex(" << index << ") called" << endl;
	// The cue is a GLOBAL staging session over the whole main-graph tree, so it
	// always targets the main graph (nullptr). Edits inside groups stage into the
	// corresponding draft-tree sub-box (see getDraftBoxForCurrentInspector).
	cueState.targetPreset = nullptr;
	return toggleCueByIndex(index);
}

int JPboxgroup::getCueEntryIndexForCurrentView() const
{
	// The cue is global (main-graph tree). Return a MAIN-graph source index: inside
	// a group that is the main box containing the group; in the main graph the
	// selected box, else the active render.
	if (isGroupViewActive())
	{
		if (!activeGroupPath.empty())
		{
			return activeGroupPath[0];
		}
		return activerender != nullptr ? *activerender : -1;
	}
	if (openguinumber >= 0 && openguinumber < (int)boxes.size())
	{
		return openguinumber;
	}
	return activerender != nullptr ? *activerender : -1;
}

bool JPboxgroup::hasCueBox() const
{
	return hasCue();
}

// --- CUE target helpers ---
vector<JPbox *>& JPboxgroup::getCueTargetBoxes()
{
	return (cueState.targetPreset != nullptr) ? cueState.targetPreset->boxes : boxes;
}

int JPboxgroup::getCueTargetBoxSize() const
{
	return (cueState.targetPreset != nullptr) ? (int)cueState.targetPreset->boxes.size() : (int)boxes.size();
}

JPbox *JPboxgroup::getCueTargetBoxAt(int index) const
{
	if (index < 0) return nullptr;
	if (cueState.targetPreset != nullptr)
	{
		return (index < (int)cueState.targetPreset->boxes.size()) ? cueState.targetPreset->boxes[index] : nullptr;
	}
	return (index < (int)boxes.size()) ? boxes[index] : nullptr;
}

int &JPboxgroup::getCueTargetActiveRender()
{
	return (cueState.targetPreset != nullptr) ? cueState.targetPreset->activeRender : *activerender;
}

bool JPboxgroup::cueTargetsCurrentView() const
{
	if (!hasCue())
	{
		return false;
	}
	return isGroupViewActive() ? (cueState.targetPreset == getActivePreset())
							   : (cueState.targetPreset == nullptr);
}

int JPboxgroup::cueSelectedIndex() const
{
	// The cue is a GLOBAL staging session over the whole main-graph tree. This
	// returns the TOP-LEVEL main-graph box index for the current context: inside a
	// group that is the main box that contains the group (activeGroupPath[0]), so
	// dirty-marking and draft lookups stay at the main-graph level. The exact box
	// being edited (a sub-box deep in the tree) is resolved by
	// getDraftBoxForCurrentInspector().
	if (isGroupViewActive())
	{
		return activeGroupPath.empty() ? -1 : activeGroupPath[0];
	}
	return openguinumber;
}
JPbox *JPboxgroup::getDraftBoxForCurrentInspector()
{
	// Resolve the draft-tree box that the inspector is editing. The draft graph
	// clones the MAIN boxes (and, for presets, their internal sub-boxes via
	// copyPresetInternalState), so we navigate that draft tree by activeGroupPath
	// and finally the selected sub-box.
	if (!isCueDraftMode())
	{
		return nullptr;
	}
	if (!isGroupViewActive())
	{
		return getCueDraftBoxForRealIndex(openguinumber);
	}
	if (activeGroupPath.empty())
	{
		return nullptr;
	}
	JPbox_preset *dp = dynamic_cast<JPbox_preset *>(getCueDraftBoxForRealIndex(activeGroupPath[0]));
	if (dp == nullptr)
	{
		return nullptr;
	}
	for (size_t depth = 1; depth < activeGroupPath.size(); depth++)
	{
		int idx = activeGroupPath[depth];
		if (idx < 0 || idx >= (int)dp->boxes.size() || dp->boxes[idx] == nullptr)
		{
			return nullptr;
		}
		dp = dynamic_cast<JPbox_preset *>(dp->boxes[idx]);
		if (dp == nullptr)
		{
			return nullptr;
		}
	}
	if (groupInspectorIndex < 0 || groupInspectorIndex >= (int)dp->boxes.size())
	{
		return nullptr;
	}
	return dp->boxes[groupInspectorIndex];
}

int JPboxgroup::findCueTargetBoxIndexByName(const string &boxName) const
{
	const vector<JPbox *> &target = (cueState.targetPreset != nullptr) ? cueState.targetPreset->boxes : boxes;
	for (int i = 0; i < (int)target.size(); i++)
	{
		if (target[i] != nullptr && target[i]->name == boxName)
		{
			return i;
		}
	}
	return -1;
}

bool JPboxgroup::promoteCueToActive()
{
	return requestCueApply();
}

bool JPboxgroup::requestCueApply()
{
	if (!hasCue() || cueBlocksEdits())
	{
		return false;
	}
	pendingCueApply = true;
	return true;
}

void JPboxgroup::processPendingCueApply()
{
	if (!pendingCueApply)
	{
		return;
	}
	pendingCueApply = false;
	applyCue();
}

void JPboxgroup::requestCueRebuild()
{
	if (hasCue())
	{
		pendingCueRebuild = true;
	}
}

void JPboxgroup::processPendingCueRebuild()
{
	if (!pendingCueRebuild)
	{
		return;
	}
	pendingCueRebuild = false;
	rebuildCueAfterGraphChange();
}

bool JPboxgroup::rebuildCueAfterGraphChange()
{
	if (!hasCue())
	{
		return false;
	}

	if (isCueNormalPreviewMode())
	{
		if (cueState.sourceIndex < 0 || cueState.sourceIndex >= getCueTargetBoxSize() ||
			cueState.previewIndex < 0 || cueState.previewIndex >= getCueTargetBoxSize() ||
			getCueTargetBoxAt(cueState.sourceIndex) == nullptr || getCueTargetBoxAt(cueState.previewIndex) == nullptr)
		{
			clearCue();
			return false;
		}
		return true;
	}

	if (!isCueDraftMode())
	{
		return false;
	}
	// Rebuild the draft graph — check all draft real indices are still valid
	for (int i = 0; i < (int)cueState.draftRealIndices.size(); i++)
	{
		int realIndex = cueState.draftRealIndices[i];
		if (realIndex < 0 || realIndex >= getCueTargetBoxSize() ||
			getCueTargetBoxAt(realIndex) == nullptr || cueState.draftBoxes[i] == nullptr)
		{
			clearCue();
			return false;
		}
	}

	if (!isCueDraftMode())
	{
		return false;
	}

	struct PresetExposedInputSnapshot
	{
		vector<string> presetPath;
		vector<JPbox_preset::ExposedTextureInput> inputs;
	};
	std::function<void(
		JPbox_preset *,
		const vector<string> &,
		vector<PresetExposedInputSnapshot> &)>
		snapshotExposedInputs =
		[&snapshotExposedInputs](
			JPbox_preset *preset,
			const vector<string> &path,
			vector<PresetExposedInputSnapshot> &result) {
			if (preset == nullptr)
			{
				return;
			}
			PresetExposedInputSnapshot item;
			item.presetPath = path;
			item.inputs = preset->exposedTextureInputs;
			result.push_back(item);
			for (JPbox *box : preset->boxes)
			{
				if (box != nullptr &&
					box->getTipo() == JPbox::PRESETBOX)
				{
					vector<string> childPath = path;
					childPath.push_back(box->name);
					snapshotExposedInputs(
						dynamic_cast<JPbox_preset *>(box),
						childPath, result);
				}
			}
		};
	auto restoreExposedInputs =
		[](JPbox_preset *root,
		   const vector<PresetExposedInputSnapshot> &items) {
			for (const PresetExposedInputSnapshot &item :
				items)
			{
				JPbox_preset *preset = root;
				for (const string &name : item.presetPath)
				{
					JPbox_preset *next = nullptr;
					if (preset != nullptr)
					{
						for (JPbox *box : preset->boxes)
						{
							if (box != nullptr &&
								box->name == name &&
								box->getTipo() ==
									JPbox::PRESETBOX)
							{
								next = dynamic_cast<
									JPbox_preset *>(box);
								break;
							}
						}
					}
					preset = next;
				}
				if (preset != nullptr)
				{
					preset->setExposedTextureInputs(
						item.inputs);
				}
			}
		};

	struct DraftSnapshot
	{
		int realIndex = -1;
		string name;
		JPParameterGroup parameters;
		bool onoff = true;
		bool bypass = false;
		vector<string> linkNames;
		vector<bool> linkSet;
		vector<int> presetActiveRenders;
		vector<PresetLinkAssignment> presetLinks;
		vector<PresetExposedInputSnapshot>
			presetExposedInputs;
		unsigned int dirtyFlags = CUE_DIRTY_NONE;
		bool hasMedia = false;
		JPMediaState media;
	};

	vector<DraftSnapshot> snapshots;
	for (int i = 0; i < cueState.draftRealIndices.size(); i++)
	{
		int realIndex = cueState.draftRealIndices[i];
		if (realIndex < 0 || realIndex >= getCueTargetBoxSize() ||
			i < 0 || i >= cueState.draftBoxes.size() ||
			getCueTargetBoxAt(realIndex) == nullptr || cueState.draftBoxes[i] == nullptr)
		{
			continue;
		}
		DraftSnapshot snapshot;
		snapshot.realIndex = realIndex;
		snapshot.name = getCueTargetBoxAt(realIndex)->name;
		snapshot.parameters = cueState.draftBoxes[i]->parameters;
		snapshot.onoff = cueState.draftBoxes[i]->getonoff();
		snapshot.bypass = cueState.draftBoxes[i]->getBypass();
		if (auto *media = dynamic_cast<JPMediaInspectable *>(cueState.draftBoxes[i]))
		{
			snapshot.hasMedia = true;
			snapshot.media = media->mediaState();
		}
		if (cueState.draftBoxes[i]->getTipo() == JPbox::PRESETBOX)
		{
			JPbox_preset *draftPreset =
				dynamic_cast<JPbox_preset *>(cueState.draftBoxes[i]);
			snapshotPresetActiveRenders(
				draftPreset, snapshot.presetActiveRenders);
			snapshotPresetLinks(
				draftPreset, snapshot.presetLinks);
			snapshotExposedInputs(
				draftPreset, {},
				snapshot.presetExposedInputs);
		}
		for (int linkIndex = 0; linkIndex < cueState.draftBoxes[i]->fbohandlergroup.getSize(); linkIndex++)
		{
			bool isSet = cueState.draftBoxes[i]->fbohandlergroup.getisPointerSet(linkIndex);
			snapshot.linkSet.push_back(isSet);
			snapshot.linkNames.push_back(isSet ? cueState.draftBoxes[i]->fbohandlergroup.getFboName(linkIndex) : "");
		}
		snapshot.dirtyFlags = getCueDraftDirtyFlags(realIndex);
		if (snapshot.dirtyFlags != CUE_DIRTY_NONE)
		{
			snapshots.push_back(snapshot);
		}
	}

	int sourceIndex = cueState.sourceIndex;
	int keepStagedActiveRenderIndex = cueState.stagedActiveRenderIndex;
	bool keepFullscreenPreview = cueFullscreenPreview;
	CueMonitorMode keepMonitorMode = cueMonitorMode;

	if (sourceIndex < 0 || sourceIndex >= getCueTargetBoxSize() ||
		getCueTargetBoxAt(sourceIndex) == nullptr)
	{
		clearCue();
		return false;
	}

	if (!buildCueDraftGraph(sourceIndex))
	{
		return false;
	}

	cueFullscreenPreview = keepFullscreenPreview;
	cueMonitorMode = keepMonitorMode;
	if (keepStagedActiveRenderIndex >= 0 && keepStagedActiveRenderIndex < getCueTargetBoxSize())
	{
		setCueStagedActiveRenderIndex(keepStagedActiveRenderIndex);
	}
	cueState.dirtyDraftRealIndices.clear();
	for (int i = 0; i < cueState.draftDirtyFlags.size(); i++)
	{
		cueState.draftDirtyFlags[i] = CUE_DIRTY_NONE;
	}

	for (int i = 0; i < snapshots.size(); i++)
	{
		int realIndex = snapshots[i].realIndex;
		if (realIndex < 0 || realIndex >= getCueTargetBoxSize() ||
			getCueTargetBoxAt(realIndex) == nullptr ||
			getCueTargetBoxAt(realIndex)->name != snapshots[i].name)
		{
			realIndex = findCueTargetBoxIndexByName(snapshots[i].name);
		}

		JPbox *draftBox = getCueDraftBoxForRealIndex(realIndex);
		if (draftBox == nullptr)
		{
			continue;
		}

		copyParametersByNameOrIndex(draftBox->parameters, snapshots[i].parameters);
		if (snapshots[i].hasMedia)
			if (auto *media = dynamic_cast<JPMediaInspectable *>(draftBox))
				media->mediaState() = snapshots[i].media;
		draftBox->setonoff(snapshots[i].onoff);
		draftBox->setBypass(snapshots[i].bypass);
		if (!snapshots[i].presetActiveRenders.empty() &&
			draftBox->getTipo() == JPbox::PRESETBOX)
		{
			int valueIndex = 0;
			restorePresetActiveRenders(dynamic_cast<JPbox_preset *>(draftBox),
								 snapshots[i].presetActiveRenders, valueIndex);
		}
		if (!snapshots[i].presetExposedInputs.empty() &&
			draftBox->getTipo() == JPbox::PRESETBOX)
		{
			restoreExposedInputs(
				dynamic_cast<JPbox_preset *>(draftBox),
				snapshots[i].presetExposedInputs);
		}
		if (!snapshots[i].presetLinks.empty() &&
			draftBox->getTipo() == JPbox::PRESETBOX)
		{
			restorePresetLinks(
				dynamic_cast<JPbox_preset *>(draftBox),
				snapshots[i].presetLinks);
		}
		for (int linkIndex = 0; linkIndex < snapshots[i].linkSet.size() &&
								   linkIndex < draftBox->fbohandlergroup.getSize(); linkIndex++)
		{
			if (!snapshots[i].linkSet[linkIndex])
			{
				draftBox->fbohandlergroup.deleteFboPointer(linkIndex);
				continue;
			}
			int linkedRealIndex = findCueTargetBoxIndexByName(snapshots[i].linkNames[linkIndex]);
			JPbox *linkedDraft = getCueDraftBoxForRealIndex(linkedRealIndex);
			if (linkedDraft != nullptr)
			{
				draftBox->fbohandlergroup.setFboPointer(&linkedDraft->fbo, &linkedDraft->name, linkIndex);
			}
			else if (linkedRealIndex >= 0 && linkedRealIndex < getCueTargetBoxSize() && getCueTargetBoxAt(linkedRealIndex) != nullptr)
			{
				JPbox *linkedReal = getCueTargetBoxAt(linkedRealIndex);
				draftBox->fbohandlergroup.setFboPointer(&linkedReal->fbo, &linkedReal->name, linkIndex);
			}
		}
		markCueDraftDirty(realIndex, snapshots[i].dirtyFlags);
	}
	for (int i = 0; i < cueState.cueAddedRealIndices.size(); i++)
	{
		markCueDraftDirty(cueState.cueAddedRealIndices[i], CUE_DIRTY_ADDED);
	}

	// Rebuild the inspector controllers if the current selection maps to a draft
	// (selection index is preserved across the rebuild for both main and group).
	if (getCueDraftBoxForRealIndex(cueSelectedIndex()) != nullptr)
	{
		setControllers();
	}
	rewireCueDraftGraph();
	updateCueDraftGraph();
	return true;
}

bool JPboxgroup::beginCueDraftForActiveShader()
{
	return beginCueDraftForBoxIndex(getCueTargetActiveRender());
}

void JPboxgroup::clearCueDraft()
{
    ++cueBuildGeneration;
    cueBuildForApply = false;
    retireRenderScene(cuePreparedOutgoing);
    cueBuildNodes.clear();
    cueBuildCursor = cueStorageCursor = 0;
    cueBuildError.clear();
    cueLastUpdateFrame = ~uint64_t(0);
    cueUpdateRequested = false;
    // Detach controls before retiring the graph they address.
    retiringCueHistory = true;
    cueDraftHistory.clear();
    retiringCueHistory = false;
    for (auto *draft : cueState.draftBoxes) cueRetirement.retire(draft);
    cueState.draftBoxes.clear();
	cueState.draftRealIndices.clear();
	cueState.dirtyDraftRealIndices.clear();
	cueState.draftDirtyFlags.clear();
	cueState.draftBaselineParameters.clear();
	cueState.draftBaselineOnOff.clear();
	cueState.draftBaselineBypass.clear();
	cueState.draftInspectorRealIndex = -1;
	cueState.draftSourceBox = nullptr;
	cueState.draftOutputBox = nullptr;
	cueState.draftOutputRealIndex = -1;
	cueState.stagedActiveRenderIndex = -1;
}

void JPboxgroup::retireRenderScene(std::unique_ptr<RetainedScene> &scene)
{
    if (!scene) return;
    for (auto *node : scene->nodes) cueRetirement.retire(node);
    scene->nodes.clear();
    scene.reset();
}

bool JPboxgroup::applyCueDraftToSource()
{
    if (!isCueDraftMode() || cueBlocksEdits()) return false;
    const int staged = cueState.stagedActiveRenderIndex;
    const bool changesOutput = staged >= 0 && staged < getCueTargetBoxSize() &&
        staged != getCueTargetActiveRender();
    if (cueState.dirtyDraftRealIndices.empty() && !changesOutput) return true;

    // Keep the live graph and the edited draft intact until the outgoing scene
    // is ready. This uses the same bounded render-thread builder as opening CUE.
    if (!sessionFadeActive && mainTransitionState().progress() >= 1.f &&
        TransitionSR::preferences().quality != jp_transition::Quality::Capture) {
        ++cueBuildGeneration;
        cueWorkGeneration = cueBuildGeneration;
        cueBuildForApply = true;
        cueBuildCursor = cueStorageCursor = 0;
        cueBuildStage = CueBuildStage::Create;
        cueBuildStarted = std::chrono::steady_clock::now();
        cuePreparedOutgoing = std::make_unique<RetainedScene>();
        cuePreparedOutgoing->active = activerender ? *activerender : 0;
        cuePreparedOutgoing->finalLayers = finalQuickImages;
        if (!snapshotCueBuildSources(boxes)) return false;
        setControllers();
        return true;
    }
    // Interrupted fades and explicit Capture quality already use the displayed
    // frame as the outgoing presentation, without a second animated scene.
    return commitCueDraftToSource(nullptr);
}

bool JPboxgroup::commitCueDraftToSource(std::unique_ptr<RetainedScene> liveBeforeApply)
{
	if (!isCueDraftMode())
	{
		retireRenderScene(liveBeforeApply);
		return false;
	}
	int sourceIndex = cueState.sourceIndex;
	bool draftWasInspectorTarget = getCueDraftBoxForRealIndex(cueSelectedIndex()) != nullptr;
	int stagedActiveIndex = cueState.stagedActiveRenderIndex;
	int targetSize = getCueTargetBoxSize();
	int targetActiveRender = getCueTargetActiveRender();
	if (stagedActiveIndex < 0 || stagedActiveIndex >= targetSize)
	{
		stagedActiveIndex = targetActiveRender;
	}
	bool activeRenderChanged = stagedActiveIndex != targetActiveRender;
	if (cueState.dirtyDraftRealIndices.empty() && !activeRenderChanged)
	{
		retireRenderScene(liveBeforeApply);
		return true;
	}
    // Preserve the whole outgoing presentation, including FINAL, before applying
    // draft edits. Interrupted changes deliberately start from the displayed mix.
    jp_perf::Scope commitProfile("cue.apply_commit");
    ofFbo visibleBeforeApply=captureSessionOutput();
    if (sessionFadeActive || mainTransitionState().progress() < 1.f)
        retireRenderScene(liveBeforeApply);

	vector<int> dirtyIndices = cueState.dirtyDraftRealIndices;
	vector<int> deletedIndices = getCueDirtyIndices(CUE_DIRTY_DELETED);
	std::sort(deletedIndices.begin(), deletedIndices.end(), std::greater<int>());
	vector<JPbox*> &targetBoxes = getCueTargetBoxes();
	for (int i = 0; i < dirtyIndices.size(); i++)
	{
		int realIndex = dirtyIndices[i];
		unsigned int flags = getCueDraftDirtyFlags(realIndex);
		if ((flags & CUE_DIRTY_DELETED) != 0)
		{
			continue;
		}
		int draftIndex = findCueDraftCloneIndexForRealIndex(realIndex);
		if (realIndex < 0 || realIndex >= targetSize ||
			draftIndex < 0 || draftIndex >= cueState.draftBoxes.size() ||
			targetBoxes[realIndex] == nullptr || cueState.draftBoxes[draftIndex] == nullptr)
		{
			continue;
		}
		if ((flags & (CUE_DIRTY_PARAMS | CUE_DIRTY_LINKS |
					  CUE_DIRTY_ADDED | CUE_DIRTY_PRESET_ACTIVE |
					  CUE_DIRTY_BYPASS_PAUSE)) != 0)
		{
			copyParametersByNameOrIndex(targetBoxes[realIndex]->parameters, cueState.draftBoxes[draftIndex]->parameters);
			targetBoxes[realIndex]->copyCustomStateFrom(
				cueState.draftBoxes[draftIndex]);
			// For a preset/group, the editable state (incl. exposed params) lives
			// in its internal sub-boxes; commit those staged edits back to the live
			// preset too.
			if (targetBoxes[realIndex]->getTipo() == JPbox::PRESETBOX &&
				cueState.draftBoxes[draftIndex]->getTipo() == JPbox::PRESETBOX)
			{
				copyPresetInternalState(dynamic_cast<JPbox_preset *>(targetBoxes[realIndex]),
										dynamic_cast<JPbox_preset *>(cueState.draftBoxes[draftIndex]));
			}
		}
		if ((flags & (CUE_DIRTY_BYPASS_PAUSE | CUE_DIRTY_ADDED)) != 0)
		{
			targetBoxes[realIndex]->setonoff(cueState.draftBoxes[draftIndex]->getonoff());
			targetBoxes[realIndex]->setBypass(cueState.draftBoxes[draftIndex]->getBypass());
		}
		if ((flags & (CUE_DIRTY_LINKS | CUE_DIRTY_ADDED)) != 0)
		{
			copyCueDraftLinksToReal(realIndex);
		}
	}
	cueApplyingCommit = true;
	for (int i = 0; i < deletedIndices.size(); i++)
	{
		int realIndex = deletedIndices[i];
		if (realIndex >= 0 && realIndex < targetSize && !isCueAddedRealIndex(realIndex))
		{
			if (cueState.targetPreset != nullptr)
			{
				// Delete from the target preset's own box vector (deleteBoxAtIndex
				// only handles the main graph).
				vector<JPbox *> &pb = cueState.targetPreset->boxes;
				if (realIndex < (int)pb.size() && pb[realIndex] != nullptr)
				{
					// Applying a cue is a commit, not an edit the user walks
					// back with Ctrl+Z - the cue has its own cancel. So the box
					// is detached through the shared helper for consistency and
					// then retired outside the commit.
					JPGraphDetachedBox detached = detachBoxFromView(pb,
						realIndex, cueState.targetPreset);
					cueRetirement.retire(static_cast<JPbox *>(detached.box));
				}
			}
			else
			{
				deleteBoxAtIndex(realIndex);
			}
			if (stagedActiveIndex == realIndex)
			{
				stagedActiveIndex = targetActiveRender;
			}
			else if (stagedActiveIndex > realIndex)
			{
				stagedActiveIndex--;
			}
		}
	}
	cueApplyingCommit = false;
	cueState.cueAddedRealIndices.clear();
	// Group-internal boxes added during the cue are already in their presets;
	// keep them (just drop the staging tracking) since we are committing.
	cueAddedGroupBoxes.clear();
    // The normal graph update renders the incoming state on the next frame.
    // A second full update here used to stall and advance feedback twice.
    targetSize = getCueTargetBoxSize();
	if (stagedActiveIndex >= 0 && stagedActiveIndex < targetSize)
	{
		getCueTargetActiveRender() = stagedActiveIndex;
		// The shared crossfader drives MAIN only. Group presets own their local
		// child crossfade, so do not hijack MAIN with a sub-box FBO.
		if (cueState.targetPreset == nullptr)
		{
            transition.setLerpValue(1.f);
            transition.setFboPointer1(nullptr);
            transition.setFboPointer2(&targetBoxes[stagedActiveIndex]->fbo);
		}
	}

    // The scene compositor owns this CUE apply. Do not also animate a group's
    // child selection underneath it, which would apply the transition twice.
    std::function<void(const vector<JPbox *> &)> settleGroups = [&](const vector<JPbox *> &nodes) {
        for (auto *node : nodes) if (auto *group = dynamic_cast<JPbox_preset *>(node)) {
            settleGroups(group->boxes);
            group->clearActiveRenderMorph();
            group->activeRenderTransition.setLerpValue(1.f);
            group->activeRenderTransitionRunning = false;
            group->activeTransitionSnapshot.clear();
            group->lastCompositedActiveRender = group->activeRender;
            group->activeRenderTransitionTarget = group->activeRender;
        }
    };
    settleGroups(boxes);

    retireRenderScene(outgoingScene);
    outgoingScene=std::move(liveBeforeApply);
    sessionFadeSnapshot=std::move(visibleBeforeApply);
    sessionFadeActive=sessionFadeSnapshot.isAllocated(); sessionFadeStarted=false;
    configureSceneTransition();

	bool keepFullscreenPreview = cueFullscreenPreview;
	CueMonitorMode keepMonitorMode = cueMonitorMode;
	int rebuildSourceIndex = sourceIndex;
	if (rebuildSourceIndex < 0 || rebuildSourceIndex >= targetSize || targetBoxes[rebuildSourceIndex] == nullptr)
	{
		rebuildSourceIndex = stagedActiveIndex;
	}
	if (rebuildSourceIndex < 0 || rebuildSourceIndex >= targetSize || targetBoxes[rebuildSourceIndex] == nullptr)
	{
		rebuildSourceIndex = targetActiveRender;
	}
	if (rebuildSourceIndex >= 0 && rebuildSourceIndex < targetSize && startCuePreparation(rebuildSourceIndex))
	{
		cueFullscreenPreview = keepFullscreenPreview;
		cueMonitorMode = keepMonitorMode;
		cueState.stagedActiveRenderIndex = getCueTargetActiveRender();
	}
	else
	{
		clearCue();
		return true;
	}
	if (draftWasInspectorTarget && getCueDraftBoxForRealIndex(cueSelectedIndex()) != nullptr)
	{
		setControllers();
	}
	return true;
}

JPbox *JPboxgroup::getInspectorBox()
{
    if (cueBlocksEdits()) return nullptr;
	// While a (global) cue is active, edit the corresponding DRAFT-tree box so all
	// changes stage in the cue instead of the live graph — anywhere in the tree,
	// main graph or inside any group.
	if (isCueDraftMode())
	{
		JPbox *draftBox = getDraftBoxForCurrentInspector();
		if (draftBox != nullptr)
		{
			cueState.draftInspectorRealIndex = cueSelectedIndex();
			return draftBox;
		}
	}

	// Group view: real sub-box from the active preset (uses groupInspectorIndex).
	if (isGroupViewActive() && groupInspectorIndex >= 0)
	{
		JPbox_preset *preset = getActivePreset();
		if (preset != nullptr && groupInspectorIndex < (int)preset->boxes.size())
		{
			return preset->boxes[groupInspectorIndex];
		}
	}
	// Main view: real box.
	if (openguinumber >= 0 && openguinumber < boxes.size())
	{
		return boxes[openguinumber];
	}
	return nullptr;
}

JPbox *JPboxgroup::getCuePreviewBox()
{
    if (cueBlocksEdits() || !hasCue()) return nullptr;
	if (cueMonitorMode == CUE_MONITOR_SELECTED_BOX &&
		cueSelectedIndex() >= 0 && cueSelectedIndex() < getCueTargetBoxSize())
	{
		JPbox *draftBox = getCueDraftBoxForRealIndex(cueSelectedIndex());
		if (draftBox != nullptr)
		{
			return draftBox;
		}
		return getCueTargetBoxAt(cueSelectedIndex());
	}
	if (isCueDraftMode())
	{
		// Show the STAGED draft output so all pending changes are visible in the
		// CUE window before Apply, while the live output stays untouched.
		if (cueState.draftOutputBox != nullptr)
		{
			return cueState.draftOutputBox;
		}
		return cueState.draftSourceBox;
	}
	if (isCueNormalPreviewMode() &&
		cueState.previewIndex >= 0 && cueState.previewIndex < getCueTargetBoxSize())
	{
		return getCueTargetBoxAt(cueState.previewIndex);
	}
	return nullptr;
}

JPbox *JPboxgroup::getCueDraftSourceBox()
{
	return cueState.draftSourceBox;
}

JPbox *JPboxgroup::getCueDraftBoxForRealIndex(int index) const
{
	if (!isCueDraftMode())
	{
		return nullptr;
	}
	int draftIndex = findCueDraftCloneIndexForRealIndex(index);
	if (draftIndex >= 0 && draftIndex < cueState.draftBoxes.size())
	{
		return cueState.draftBoxes[draftIndex];
	}
	return nullptr;
}

JPbox *JPboxgroup::getCueDraftBoxForCurrentViewIndex(int index) const
{
	if (!isCueDraftMode() || index < 0)
	{
		return nullptr;
	}
	if (!isGroupViewActive())
	{
		return getCueDraftBoxForRealIndex(index);
	}
	JPbox_preset *draftPreset = getDraftPresetForCurrentView();
	if (draftPreset == nullptr || index >= (int)draftPreset->boxes.size())
	{
		return nullptr;
	}
	return draftPreset->boxes[index];
}

JPbox *JPboxgroup::getEditableBoxForRealIndex(int index)
{
    if (cueBlocksEdits()) return nullptr;
	if (index < 0 || index >= boxes.size())
	{
		return nullptr;
	}
	JPbox *draftBox = getCueDraftBoxForRealIndex(index);
	if (draftBox != nullptr)
	{
		return draftBox;
	}
	return boxes[index];
}

bool JPboxgroup::beginCueDraftForBoxIndex(int index)
{
	if (index < 0 || index >= getCueTargetBoxSize() || getCueTargetBoxSize() == 0 ||
		getCueTargetActiveRender() < 0 || getCueTargetActiveRender() >= getCueTargetBoxSize())
	{
		return false;
	}
	if (getCueTargetBoxAt(index) == nullptr)
	{
		return false;
	}
	return startCuePreparation(index);
}

bool JPboxgroup::startCuePreparation(int sourceIndex)
{
    jp_perf::Scope profile("cue.snapshot");
    clearCueDraft();
    endMappingEdit();
    endPaintEdit();
    shaderboxagarrado = ouletagarrado = draw_SelectionRect = false;
    cualestaagarrado = outlet_cualestaagarrado = -1;
    cueBuildStarted = std::chrono::steady_clock::now();
    cueState.mode = CUE_PREPARING;
    cueState.sourceIndex = sourceIndex;
    cueState.previewIndex = -1;
    cueState.stagedActiveRenderIndex = getCueTargetActiveRender();
    cueWorkGeneration = cueBuildGeneration;
    cueBuildStage = CueBuildStage::Create;
    if (!snapshotCueBuildSources(getCueTargetBoxes())) return false;
    setControllers();
    return true;
}

bool JPboxgroup::snapshotCueBuildSources(const vector<JPbox *> &target)
{
    cueBuildNodes.clear();
    std::unordered_map<const ofFbo *, int> byFbo;
    std::function<void(JPbox *, int, int)> capture = [&](JPbox *source, int parent, int root) {
        if (!source) throw std::runtime_error("Caja no disponible");
        const int index = int(cueBuildNodes.size());
        cueBuildNodes.emplace_back();
        auto &node = cueBuildNodes.back();
        node.source = source; node.parent = parent; node.rootIndex = root;
        node.uid = source->uid; node.instanceUid = source->instanceUid;
        node.name = source->name; node.directory = source->dir;
        node.type = source->getTipo(); node.parameters = source->parameters;
        node.on = source->getonoff(); node.bypass = source->getBypass();
        node.position.set(source->x, source->y);
        node.width = int(source->fbo.getWidth()); node.height = int(source->fbo.getHeight());
        node.fileStamp = source->datemodified;
        // This is logical state only: no textures, capture handles or GPU reads.
        if (node.type != JPbox::SHADERBOX) source->saveCustomState(node.custom);
        byFbo.emplace(&source->fbo, index);
        for (int i = 0; i < source->fbohandlergroup.getSize(); ++i) {
            node.samplers.push_back(source->fbohandlergroup.getName(i));
            node.inputFbos.push_back(source->fbohandlergroup.getisPointerSet(i) ?
                source->fbohandlergroup.getFboPointerReference(i) : nullptr);
        }
        if (auto *group = dynamic_cast<JPbox_preset *>(source)) {
            node.activeRender = group->activeRender;
            node.exposed = group->exposedParams;
            node.exposedOrigins = group->exposedParamOriginalIndices;
            node.exposedInputs = group->exposedTextureInputs;
            node.zoom = group->viewportZoom; node.pan = group->viewportPan;
            // capture() may grow/reallocate cueBuildNodes: do not retain node.
            for (auto *child : group->boxes) capture(child, index, root);
        }
    };
    try {
        for (size_t i = 0; i < target.size(); ++i) capture(target[i], -1, int(i));
        for (auto &node : cueBuildNodes) for (const auto *input : node.inputFbos) {
            const auto found = byFbo.find(input);
            node.inputNodes.push_back(found == byFbo.end() ? -1 : found->second);
        }
    } catch (const std::exception &error) {
        failCuePreparation(error.what());
        return false;
    }
    return true;
}

bool JPboxgroup::cuePreparationSourcesMatch() const
{
    if (cueBuildForApply && (!cuePreparedOutgoing ||
        cuePreparedOutgoing->active != (activerender ? *activerender : 0))) return false;
    // Compare live ownership before dereferencing ANY saved source pointer.
    // This also handles OSC deletion/reordering and an entirely replaced scene.
    size_t cursor = 0;
    std::function<bool(const vector<JPbox *> &, int)> check =
        [&](const vector<JPbox *> &nodes, int parent) {
        for (auto *source : nodes) {
            if (cursor >= cueBuildNodes.size() || !source) return false;
            const int index = int(cursor++);
            const auto &snapshot = cueBuildNodes[index];
            if (source != snapshot.source || source->uid != snapshot.uid ||
                source->instanceUid != snapshot.instanceUid ||
                source->name != snapshot.name || source->dir != snapshot.directory ||
                source->getTipo() != snapshot.type || parent != snapshot.parent ||
                int(source->fbo.getWidth()) != snapshot.width ||
                int(source->fbo.getHeight()) != snapshot.height ||
                source->datemodified != snapshot.fileStamp ||
                source->fbohandlergroup.getSize() != int(snapshot.samplers.size())) return false;
            for (int inlet = 0; inlet < source->fbohandlergroup.getSize(); ++inlet) {
                const ofFbo *input = source->fbohandlergroup.getisPointerSet(inlet) ?
                    source->fbohandlergroup.getFboPointerReference(inlet) : nullptr;
                if (input != snapshot.inputFbos[inlet] ||
                    source->fbohandlergroup.getName(inlet) != snapshot.samplers[inlet]) return false;
            }
            if (auto *group = dynamic_cast<JPbox_preset *>(source))
                if (!check(group->boxes, index)) return false;
        }
        return true;
    };
    // New entry points always target the main tree. A legacy targeted preset
    // must still be owned by that tree before its children can be consulted.
    if (cueState.targetPreset && !cueBuildForApply) {
        bool owned = false;
        std::function<void(const vector<JPbox *> &)> find = [&](const vector<JPbox *> &nodes) {
            for (auto *node : nodes) if (auto *group = dynamic_cast<JPbox_preset *>(node)) {
                if (group == cueState.targetPreset) owned = true;
                find(group->boxes);
            }
        };
        find(boxes);
        return owned && check(cueState.targetPreset->boxes, -1) && cursor == cueBuildNodes.size();
    }
    return check(boxes, -1) && cursor == cueBuildNodes.size();
}

void JPboxgroup::failCuePreparation(const string &reason)
{
    clearCueDraft();
    cueState.mode = CUE_ERROR;
    cueBuildError = reason;
    setControllers();
}

void JPboxgroup::advanceCueWork()
{
    using Clock = std::chrono::steady_clock;
    const auto started = Clock::now();
    const auto elapsed = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - started).count(); };
    {
        jp_perf::Scope profile("cue.retire");
        cueRetirement.drain(2.0);
    }
    if (isCueDraftMode() && !cueBuildForApply) { updateCueDraftGraphNow(); return; }
    if (!isCuePreparing() || cueWorkGeneration != cueBuildGeneration) return;
    // Avoid accumulating a new full scene while an older one is still retiring.
    if (!cueRetirement.empty() || elapsed() >= 2.0) return;
    jp_perf::Scope profile("cue.prepare_step");
    if (!cuePreparationSourcesMatch()) {
        failCuePreparation("La composicion cambio. Cerra CUE y volve a abrirlo.");
        return;
    }
    try {
        // A large topology validation must not starve the queue forever. The
        // budget is cooperative: always make at least one unit of progress.
        bool advanced = false;
        while ((!advanced || elapsed() < 2.0) && isCuePreparing()) {
            advanced = true;
            if (cueBuildStage == CueBuildStage::Create) {
                if (cueBuildCursor == cueBuildNodes.size()) {
                    cueBuildCursor = 0; cueBuildStage = CueBuildStage::Storage; continue;
                }
                jp_perf::Scope step("cue.clone");
                auto &node = cueBuildNodes[cueBuildCursor++];
                auto *draft = cloneCueNode(node.source, false, cueBuildForApply || node.parent >= 0);
                if (!draft) throw std::runtime_error("No se pudo preparar una caja");
                node.draft = draft;
                if (node.parent >= 0) {
                    auto *parent = dynamic_cast<JPbox_preset *>(cueBuildNodes[node.parent].draft);
                    parent->boxes.push_back(draft);
                } else if (cueBuildForApply) {
                    cuePreparedOutgoing->nodes.push_back(draft);
                } else {
                    cueState.draftBoxes.push_back(draft);
                    cueState.draftRealIndices.push_back(node.rootIndex);
                    cueState.draftDirtyFlags.push_back(CUE_DIRTY_NONE);
                    cueState.draftBaselineParameters.push_back(node.parameters);
                    cueState.draftBaselineOnOff.push_back(node.on);
                    cueState.draftBaselineBypass.push_back(node.bypass);
                    if (node.rootIndex == cueState.sourceIndex) cueState.draftSourceBox = draft;
                }
                draft->parameters = node.parameters;
                draft->setonoff(node.on); draft->setBypass(node.bypass);
                draft->setPos(node.position.x, node.position.y);
                if (node.type != JPbox::SHADERBOX) draft->loadCustomState(node.custom);
                if (auto *group = dynamic_cast<JPbox_preset *>(draft)) {
                    group->activeRender = node.activeRender;
                    group->exposedParams = node.exposed;
                    group->exposedParamOriginalIndices = node.exposedOrigins;
                    group->exposedTextureInputs = node.exposedInputs;
                    group->viewportZoom = node.zoom; group->viewportPan = node.pan;
                    group->rebuildExposedTextureInputHandlers();
                }
            } else if (cueBuildStage == CueBuildStage::Storage) {
                if (cueBuildCursor == cueBuildNodes.size()) {
                    cueBuildCursor = 0; cueBuildStage = CueBuildStage::Links; continue;
                }
                jp_perf::Scope step("cue.storage");
                auto &node = cueBuildNodes[cueBuildCursor];
                auto *shader = dynamic_cast<JPbox_shader *>(node.draft);
                auto *sourceShader = dynamic_cast<JPbox_shader *>(node.source);
                if (cueStorageCursor == 0) {
                    copyFboStraight(node.source->fbo, node.draft->fbo);
                    if (shader) shader->seedTransitionFeedback(node.source->fbo);
                    ++cueStorageCursor;
                } else if (shader && cueStorageCursor <= shader->passFbos.size() * 2) {
                    const size_t pass = (cueStorageCursor - 1) / 2;
                    const int slot = int((cueStorageCursor - 1) % 2);
                    auto &target = shader->passFbos[pass][slot];
                    target.allocate(node.draft->fbo.getWidth(), node.draft->fbo.getHeight(), GL_RGBA);
                    target.begin(); ofClear(0, 0, 0, 0); target.end();
                    if (pass < sourceShader->passFbos.size())
                        copyFboStraight(sourceShader->passFbos[pass][slot], target);
                    if (pass < sourceShader->passCurrent.size())
                        shader->passCurrent[pass] = sourceShader->passCurrent[pass];
                    ++cueStorageCursor;
                } else { ++cueBuildCursor; cueStorageCursor = 0; }
            } else if (cueBuildStage == CueBuildStage::Links) {
                if (cueBuildCursor == cueBuildNodes.size()) {
                    cueBuildCursor = 0; cueBuildStage = CueBuildStage::FirstFrame; continue;
                }
                auto &node = cueBuildNodes[cueBuildCursor++];
                for (size_t inlet = 0; inlet < node.samplers.size(); ++inlet) {
                    const int target = node.draft->fbohandlergroup.findIndexByName(node.samplers[inlet]);
                    if (target < 0) continue;
                    const int input = node.inputNodes[inlet];
                    if (input >= 0) {
                        auto *source = cueBuildNodes[input].draft;
                        node.draft->fbohandlergroup.setFboPointer(&source->fbo, &source->name, target);
                    } else node.draft->fbohandlergroup.deleteFboPointer(target);
                }
                if (auto *group = dynamic_cast<JPbox_preset *>(node.draft)) group->syncExposedTextureInputs();
            } else if (cueBuildStage == CueBuildStage::FirstFrame) {
                // Storage already copied valid frames. The retained graph will
                // animate through the scene compositor after the atomic commit.
                if (cueBuildForApply) { cueBuildStage = CueBuildStage::Publish; continue; }
                if (cueBuildCursor == cueState.draftBoxes.size()) {
                    cueBuildStage = CueBuildStage::Publish; continue;
                }
                jp_perf::Scope step("cue.first_render");
                const int index = int(cueBuildCursor++);
                auto *draft = cueState.draftBoxes[index];
                auto *source = getCueTargetBoxAt(cueState.draftRealIndices[index]);
                draft->setRenderThisFrame(true);
                if (rendersCueDraft(source->getTipo())) draft->update();
                else copyFboStraight(source->fbo, draft->fbo);
            } else {
                if (cueBuildForApply) {
                    cueBuildNodes.clear();
                    cueBuildForApply = false;
                    auto prepared = std::move(cuePreparedOutgoing);
                    jp_perf::record("cue.apply_ready_ms", std::chrono::duration<double, std::milli>(Clock::now() - cueBuildStarted).count());
                    commitCueDraftToSource(std::move(prepared));
                    return;
                }
                if (!cueState.draftSourceBox) throw std::runtime_error("Fuente de CUE no disponible");
                cueState.mode = CUE_DRAFT_CHAIN;
                cueState.draftOutputRealIndex = cueState.stagedActiveRenderIndex;
                cueState.draftOutputBox = getCueDraftBoxForRealIndex(cueState.stagedActiveRenderIndex);
                cueBuildNodes.clear();
                cueLastUpdateFrame = uint64_t(ofGetFrameNum());
                setControllers();
                jp_perf::record("cue.ready_wait_ms", std::chrono::duration<double, std::milli>(Clock::now() - cueBuildStarted).count());
                // The initial frame has already been produced. Regular updates
                // begin on the next call, not twice in this application frame.
                return;
            }
        }
    } catch (const std::exception &error) { failCuePreparation(error.what()); }
}

bool JPboxgroup::buildCueDraftGraph(int sourceIndex)
{
	if (sourceIndex < 0 || sourceIndex >= getCueTargetBoxSize() ||
		getCueTargetBoxAt(sourceIndex) == nullptr)
	{
		clearCueDraft();
		cueState.mode = CUE_NONE;
		cueState.sourceIndex = -1;
		cueState.previewIndex = -1;
		return false;
	}

	bool draftWasInspectorTarget = isCueDraftMode() && cueSelectedIndex() == cueState.sourceIndex;
	clearCueDraft();

	vector<JPbox*> &targetBoxes = getCueTargetBoxes();
	for (int realIndex = 0; realIndex < (int)targetBoxes.size(); realIndex++)
	{
		if (targetBoxes[realIndex] == nullptr)
		{
			continue;
		}
		JPbox *draft = cloneBoxForCueDraft(realIndex);
		if (draft == nullptr)
		{
			clearCueDraft();
			cueState.mode = CUE_NONE;
			cueState.sourceIndex = -1;
			cueState.previewIndex = -1;
			if (draftWasInspectorTarget)
			{
				setControllers();
			}
			return false;
		}
		cueState.draftBoxes.push_back(draft);
		cueState.draftRealIndices.push_back(realIndex);
		cueState.draftDirtyFlags.push_back(CUE_DIRTY_NONE);
		cueState.draftBaselineParameters.push_back(draft->parameters);
		cueState.draftBaselineOnOff.push_back(draft->getonoff());
		cueState.draftBaselineBypass.push_back(draft->getBypass());
		if (realIndex == sourceIndex)
		{
			cueState.draftSourceBox = draft;
		}
	}

	cueState.mode = cueState.draftSourceBox != nullptr ? CUE_DRAFT_CHAIN : CUE_NONE;
	cueState.sourceIndex = sourceIndex;
	cueState.previewIndex = -1;
	cueState.stagedActiveRenderIndex = getCueTargetActiveRender();
	setCueStagedActiveRenderIndex(cueState.stagedActiveRenderIndex);
	cueFullscreenPreview = false;
	rewireCueDraftGraph();
	updateCueDraftGraph();
	// Rebuild the inspector so its sliders bind to the DRAFT box's parameters
	// (group-aware: cueSelectedIndex() is groupInspectorIndex in group view). Without
	// this, editing in a group cue would keep hitting the live box's parameters.
	if (getCueDraftBoxForRealIndex(cueSelectedIndex()) != nullptr)
	{
		setControllers();
	}
	return isCueDraftMode();
}

bool JPboxgroup::collectCueDraftPath(int currentIndex, int activeIndex, vector<int> &path, vector<bool> &visiting)
{
	if (currentIndex < 0 || currentIndex >= boxes.size() || visiting[currentIndex])
	{
		return false;
	}
	if (currentIndex == activeIndex)
	{
		if (std::find(path.begin(), path.end(), currentIndex) == path.end())
		{
			path.insert(path.begin(), currentIndex);
		}
		return true;
	}

	visiting[currentIndex] = true;
	bool foundPath = false;
	string currentName = boxes[currentIndex]->name;
	for (int consumerIndex = 0; consumerIndex < boxes.size(); consumerIndex++)
	{
		if (consumerIndex == currentIndex || boxes[consumerIndex] == nullptr)
		{
			continue;
		}
		for (int linkIndex = 0; linkIndex < boxes[consumerIndex]->fbohandlergroup.getSize(); linkIndex++)
		{
			if (boxes[consumerIndex]->fbohandlergroup.getisPointerSet(linkIndex) &&
				boxes[consumerIndex]->fbohandlergroup.getFboName(linkIndex) == currentName &&
				collectCueDraftPath(consumerIndex, activeIndex, path, visiting))
			{
				foundPath = true;
			}
		}
	}
	visiting[currentIndex] = false;

	if (foundPath && std::find(path.begin(), path.end(), currentIndex) == path.end())
	{
		path.insert(path.begin(), currentIndex);
	}
	return foundPath;
}

JPbox *JPboxgroup::cloneCueNode(JPbox *source, bool includeChildren, bool preserveSourceType)
{
    if (!source) return nullptr;
    JPbox *draft = nullptr;
    const int type = source->getTipo();
    if (auto *shader = dynamic_cast<JPbox_shader *>(source)) {
        auto *clone = new JPbox_shader();
        clone->setupCueClone(*shader, source->name);
        draft = clone;
    } else if (auto *preset = dynamic_cast<JPbox_preset *>(source)) {
        auto *clone = new JPbox_preset();
        clone->setupCueClone(*preset, source->name);
        draft = clone;
        if (includeChildren) {
            for (auto *child : preset->boxes) {
                auto *copy = cloneCueNode(child, true, true);
                if (!copy) { cueRetirement.retire(clone); return nullptr; }
                clone->boxes.push_back(copy);
            }
            for (size_t i = 0; i < preset->boxes.size(); ++i)
                copyBoxLinksByName(clone->boxes[i], preset->boxes[i], clone->boxes);
            clone->syncExposedTextureInputs();
        }
    } else if (rendersCueDraft(type) || preserveSourceType) {
        draft = jp_box_factory::create(source->dir, jp_box_factory::Context::Interactive);
        if (!draft) return nullptr;
        draft->setup(source->dir, source->name);
        if (includeChildren) draft->copyCustomStateFrom(source);
    } else {
        // Device/video sources mirror live output; never open a second device.
        draft = new JPbox();
        draft->setup(source->dir, source->name);
        draft->setTipo(-1); // a mirror proxy has no concrete device capability
    }
    draft->parameters = source->parameters;
    draft->setonoff(source->getonoff());
    draft->setBypass(source->getBypass());
    draft->setPos(source->x, source->y);
    draft->name = source->name;
    draft->uid = source->uid;
    if (includeChildren && (type == JPbox::IMAGEBOX || type == JPbox::CAMBOX))
        copyFboStraight(source->fbo, draft->fbo);
    return draft;
}

JPbox *JPboxgroup::cloneBoxForCueDraft(int index)
{
    return cloneCueNode(getCueTargetBoxAt(index), true);
}

void JPboxgroup::copyEditableBoxState(JPbox *destination, JPbox *source)
{
	if (destination == nullptr || source == nullptr)
	{
		return;
	}
	destination->parameters = source->parameters;
	destination->setonoff(source->getonoff());
	destination->setBypass(source->getBypass());
	destination->setPos(source->x, source->y);
	destination->copyCustomStateFrom(source);
}

void JPboxgroup::copyBoxLinksByName(
	JPbox *destination,
	JPbox *source,
	const vector<JPbox *> &destinationSiblings)
{
	if (destination == nullptr || source == nullptr)
	{
		return;
	}
	for (int destinationIndex = 0;
		 destinationIndex < destination->fbohandlergroup.getSize();
		 destinationIndex++)
	{
		const string samplerName =
			destination->fbohandlergroup.getName(destinationIndex);
		const int sourceIndex =
			source->fbohandlergroup.findIndexByName(samplerName);
		if (sourceIndex < 0 ||
			!source->fbohandlergroup.getisPointerSet(sourceIndex))
		{
			destination->fbohandlergroup.deleteFboPointer(destinationIndex);
			continue;
		}

		const string linkedName =
			source->fbohandlergroup.getFboName(sourceIndex);
		JPbox *linkedDestination = nullptr;
		for (JPbox *candidate : destinationSiblings)
		{
			if (candidate != nullptr && candidate->name == linkedName)
			{
				linkedDestination = candidate;
				break;
			}
		}
		if (linkedDestination != nullptr)
		{
			destination->fbohandlergroup.setFboPointer(
				&linkedDestination->fbo,
				&linkedDestination->name,
				destinationIndex);
		}
		else
		{
			destination->fbohandlergroup.deleteFboPointer(destinationIndex);
		}
	}
}

void JPboxgroup::snapshotPresetLinks(
	JPbox_preset *preset,
	vector<PresetLinkAssignment> &assignments,
	const vector<string> &presetPath) const
{
	if (preset == nullptr)
	{
		return;
	}
	for (JPbox *box : preset->boxes)
	{
		if (box == nullptr)
		{
			continue;
		}
		for (int linkIndex = 0;
			 linkIndex < box->fbohandlergroup.getSize();
			 linkIndex++)
		{
			if (preset->isExposedTextureInputTarget(
					box->name,
					box->fbohandlergroup.getName(linkIndex)))
			{
				continue;
			}
			PresetLinkAssignment assignment;
			assignment.presetPath = presetPath;
			assignment.boxName = box->name;
			assignment.samplerName =
				box->fbohandlergroup.getName(linkIndex);
			assignment.connected =
				box->fbohandlergroup.getisPointerSet(linkIndex);
			if (assignment.connected)
			{
				assignment.sourceName =
					box->fbohandlergroup.getFboName(linkIndex);
			}
			assignments.push_back(assignment);
		}

		if (box->getTipo() == JPbox::PRESETBOX)
		{
			vector<string> childPath = presetPath;
			childPath.push_back(box->name);
			snapshotPresetLinks(
				dynamic_cast<JPbox_preset *>(box),
				assignments,
				childPath);
		}
	}
}

void JPboxgroup::restorePresetLinks(
	JPbox_preset *preset,
	const vector<PresetLinkAssignment> &assignments)
{
	if (preset == nullptr)
	{
		return;
	}

	for (const PresetLinkAssignment &assignment : assignments)
	{
		JPbox_preset *parentPreset = preset;
		for (const string &presetName : assignment.presetPath)
		{
			JPbox_preset *nextPreset = nullptr;
			for (JPbox *candidate : parentPreset->boxes)
			{
				if (candidate != nullptr &&
					candidate->name == presetName &&
					candidate->getTipo() == JPbox::PRESETBOX)
				{
					nextPreset = dynamic_cast<JPbox_preset *>(candidate);
					break;
				}
			}
			parentPreset = nextPreset;
			if (parentPreset == nullptr)
			{
				break;
			}
		}
		if (parentPreset == nullptr)
		{
			continue;
		}

		JPbox *targetBox = nullptr;
		JPbox *sourceBox = nullptr;
		for (JPbox *candidate : parentPreset->boxes)
		{
			if (candidate == nullptr)
			{
				continue;
			}
			if (candidate->name == assignment.boxName)
			{
				targetBox = candidate;
			}
			if (assignment.connected &&
				candidate->name == assignment.sourceName)
			{
				sourceBox = candidate;
			}
		}
		if (targetBox == nullptr)
		{
			continue;
		}

		const int linkIndex =
			targetBox->fbohandlergroup.findIndexByName(
				assignment.samplerName);
		if (linkIndex < 0)
		{
			continue;
		}
		if (assignment.connected && sourceBox != nullptr)
		{
			targetBox->fbohandlergroup.setFboPointer(
				&sourceBox->fbo, &sourceBox->name, linkIndex);
		}
		else
		{
			targetBox->fbohandlergroup.deleteFboPointer(linkIndex);
		}
	}
}

JPbox_preset *JPboxgroup::getDraftPresetForCurrentView() const
{
	if (!isCueDraftMode() || activeGroupPath.empty())
	{
		return nullptr;
	}

	JPbox_preset *draftPreset = dynamic_cast<JPbox_preset *>(
		getCueDraftBoxForRealIndex(activeGroupPath[0]));
	if (draftPreset == nullptr)
	{
		return nullptr;
	}

	for (size_t depth = 1; depth < activeGroupPath.size(); depth++)
	{
		int index = activeGroupPath[depth];
		if (index < 0 || index >= (int)draftPreset->boxes.size() ||
			draftPreset->boxes[index] == nullptr)
		{
			return nullptr;
		}
		draftPreset = dynamic_cast<JPbox_preset *>(draftPreset->boxes[index]);
		if (draftPreset == nullptr)
		{
			return nullptr;
		}
	}
	return draftPreset;
}

void JPboxgroup::copyPresetInternalState(JPbox_preset *destination, JPbox_preset *source)
{
	if (destination == nullptr || source == nullptr)
	{
		return;
	}
	destination->activeRender = source->boxes.empty() ? 0 :
		ofClamp(source->activeRender, 0, (int)source->boxes.size() - 1);
	destination->exposedParams = source->exposedParams;
	destination->exposedParamOriginalIndices =
		source->exposedParamOriginalIndices;
	destination->setExposedTextureInputs(
		source->exposedTextureInputs);
	int n = std::min((int)destination->boxes.size(), (int)source->boxes.size());
	for (int i = 0; i < n; i++)
	{
		if (destination->boxes[i] == nullptr || source->boxes[i] == nullptr)
		{
			continue;
		}
		destination->boxes[i]->parameters = source->boxes[i]->parameters; // deep copy
		destination->boxes[i]->setonoff(source->boxes[i]->getonoff());
		destination->boxes[i]->setBypass(source->boxes[i]->getBypass());
		destination->boxes[i]->copyCustomStateFrom(
			source->boxes[i]);
        if (source->boxes[i]->getTipo() == JPbox::IMAGEBOX || source->boxes[i]->getTipo() == JPbox::CAMBOX)
            copyFboStraight(source->boxes[i]->fbo, destination->boxes[i]->fbo);
		copyBoxLinksByName(
			destination->boxes[i],
			source->boxes[i],
			destination->boxes);
		if (destination->boxes[i]->getTipo() == JPbox::PRESETBOX &&
			source->boxes[i]->getTipo() == JPbox::PRESETBOX)
		{
			copyPresetInternalState(dynamic_cast<JPbox_preset *>(destination->boxes[i]),
									dynamic_cast<JPbox_preset *>(source->boxes[i]));
		}
	}
	destination->syncExposedTextureInputs();
}

bool JPboxgroup::synchronizeCuePresetStructure(
	JPbox_preset *destination,
	JPbox_preset *source)
{
	if (destination == nullptr || source == nullptr)
	{
		return false;
	}

	bool structureMatches =
		destination->boxes.size() == source->boxes.size();
	if (structureMatches)
	{
		for (int i = 0; i < (int)source->boxes.size(); i++)
		{
			JPbox *destinationBox = destination->boxes[i];
			JPbox *sourceBox = source->boxes[i];
			if (destinationBox == nullptr || sourceBox == nullptr ||
				destinationBox->name != sourceBox->name ||
				destinationBox->dir != sourceBox->dir ||
				destinationBox->getTipo() != sourceBox->getTipo())
			{
				structureMatches = false;
				break;
			}
		}
	}

	if (!structureMatches)
	{
		destination->clear();
		for (JPbox *sourceBox : source->boxes)
		{
			if (sourceBox == nullptr)
			{
				continue;
			}
			string cloneName = sourceBox->name;
			JPbox *clone =
				jp_box_factory::create(sourceBox->dir, jp_box_factory::Context::Interactive);
			if (clone == nullptr)
			{
				destination->clear();
				return false;
			}
			clone->setup(sourceBox->dir, cloneName);
			clone->name = sourceBox->name;
			// Mirrors the live child, so it carries the same identity - see the
			// note in the draft clone above.
			clone->uid = sourceBox->uid;
			copyEditableBoxState(clone, sourceBox);
			destination->boxes.push_back(clone);
		}
		destination->resizeExposedParams(
			(int)destination->boxes.size());
	}

	for (int i = 0;
		i < (int)source->boxes.size() &&
		i < (int)destination->boxes.size();
		i++)
	{
		JPbox *destinationBox = destination->boxes[i];
		JPbox *sourceBox = source->boxes[i];
		if (destinationBox == nullptr || sourceBox == nullptr)
		{
			continue;
		}
		if (sourceBox->getTipo() == JPbox::PRESETBOX)
		{
			if (destinationBox->getTipo() != JPbox::PRESETBOX ||
				!synchronizeCuePresetStructure(
					dynamic_cast<JPbox_preset *>(
						destinationBox),
					dynamic_cast<JPbox_preset *>(
						sourceBox)))
			{
				return false;
			}
		}
	}
	return true;
}

void JPboxgroup::snapshotPresetActiveRenders(JPbox_preset *source, vector<int> &values) const
{
	if (source == nullptr)
	{
		return;
	}
	values.push_back(source->activeRender);
	for (JPbox *box : source->boxes)
	{
		if (box != nullptr && box->getTipo() == JPbox::PRESETBOX)
		{
			snapshotPresetActiveRenders(dynamic_cast<JPbox_preset *>(box), values);
		}
	}
}

void JPboxgroup::restorePresetActiveRenders(JPbox_preset *destination, const vector<int> &values, int &valueIndex) const
{
	if (destination == nullptr || valueIndex >= (int)values.size())
	{
		return;
	}
	destination->activeRender = destination->boxes.empty() ? 0 :
		ofClamp(values[valueIndex], 0, (int)destination->boxes.size() - 1);
	valueIndex++;
	for (JPbox *box : destination->boxes)
	{
		if (box != nullptr && box->getTipo() == JPbox::PRESETBOX)
		{
			restorePresetActiveRenders(dynamic_cast<JPbox_preset *>(box), values, valueIndex);
		}
	}
}

int JPboxgroup::findCueDraftCloneIndexForRealIndex(int index) const
{
	for (int i = 0; i < cueState.draftRealIndices.size(); i++)
	{
		if (cueState.draftRealIndices[i] == index)
		{
			return i;
		}
	}
	return -1;
}

bool JPboxgroup::isCueSourceIndex(int index) const
{
	if (isCueDraftMode())
	{
		return isCueDraftRealIndex(index);
	}
	return hasCue() && cueState.sourceIndex == index;
}

bool JPboxgroup::isCueDraftRealIndex(int index) const
{
	return findCueDraftCloneIndexForRealIndex(index) >= 0;
}

bool JPboxgroup::isRealIndexDraftEditable(int index) const
{
	return isCueDraftMode() && isCueDraftRealIndex(index);
}

bool JPboxgroup::isCueDraftDirty(int index) const
{
	unsigned int flags = getCueDraftDirtyFlags(index);
	return (flags & ~CUE_DIRTY_STAGED_ACTIVE) != CUE_DIRTY_NONE;
}

unsigned int JPboxgroup::getCueDraftDirtyFlags(int index) const
{
	int draftIndex = findCueDraftCloneIndexForRealIndex(index);
	if (draftIndex < 0 || draftIndex >= cueState.draftDirtyFlags.size())
	{
		return CUE_DIRTY_NONE;
	}
	return cueState.draftDirtyFlags[draftIndex];
}

bool JPboxgroup::isCueDeletedRealIndex(int index) const
{
	return (getCueDraftDirtyFlags(index) & CUE_DIRTY_DELETED) != 0;
}

bool JPboxgroup::isCueDraftMode() const
{
	return cueState.mode == CUE_DRAFT_CHAIN;
}

bool JPboxgroup::isCueNormalPreviewMode() const
{
	return cueState.mode == CUE_NORMAL_PREVIEW;
}

bool JPboxgroup::setCueStagedActiveRenderIndex(int index)
{
	if (!hasCue() || index < 0 || index >= getCueTargetBoxSize() || getCueTargetBoxAt(index) == nullptr)
	{
		return false;
	}
	cueState.stagedActiveRenderIndex = index;
	// The CUE OUTPUT preview renders cueState.draftOutputBox. Point it at the
	// DRAFT clone of the staged active render (not the live box), and refresh it
	// every time the staged index changes, so the preview reflects staged edits.
	JPbox *draftOut = getCueDraftBoxForRealIndex(index);
	cueState.draftOutputBox = draftOut != nullptr ? draftOut : getCueTargetBoxAt(index);
	cueState.draftOutputRealIndex = index;
	markCueDraftDirty(cueState.sourceIndex, CUE_DIRTY_STAGED_ACTIVE);
	return true;
}

void JPboxgroup::markCueDraftDirty(int index, unsigned int flags)
{
	if (!isCueDraftMode() || !isCueDraftRealIndex(index))
	{
		return;
	}
	int draftIndex = findCueDraftCloneIndexForRealIndex(index);
	if (draftIndex >= 0 && draftIndex < cueState.draftDirtyFlags.size())
	{
		cueState.draftDirtyFlags[draftIndex] |= flags;
	}
	if (std::find(cueState.dirtyDraftRealIndices.begin(),
				  cueState.dirtyDraftRealIndices.end(),
				  index) == cueState.dirtyDraftRealIndices.end())
	{
		cueState.dirtyDraftRealIndices.push_back(index);
	}
}

void JPboxgroup::removeCueDraftDirty(int index, unsigned int flags)
{
	int draftIndex = findCueDraftCloneIndexForRealIndex(index);
	if (draftIndex >= 0 && draftIndex < cueState.draftDirtyFlags.size())
	{
		if (flags == 0)
		{
			cueState.draftDirtyFlags[draftIndex] = CUE_DIRTY_NONE;
		}
		else
		{
			cueState.draftDirtyFlags[draftIndex] &= ~flags;
		}
	}
	if (getCueDraftDirtyFlags(index) == CUE_DIRTY_NONE)
	{
		cueState.dirtyDraftRealIndices.erase(
			std::remove(cueState.dirtyDraftRealIndices.begin(),
						cueState.dirtyDraftRealIndices.end(),
						index),
			cueState.dirtyDraftRealIndices.end());
	}
}

bool JPboxgroup::isCueAddedRealIndex(int index) const
{
	return std::find(cueState.cueAddedRealIndices.begin(),
					 cueState.cueAddedRealIndices.end(),
					 index) != cueState.cueAddedRealIndices.end();
}

void JPboxgroup::addCueAddedRealIndex(int index)
{
	if (index < 0 || index >= boxes.size())
	{
		return;
	}
	if (!isCueAddedRealIndex(index))
	{
		cueState.cueAddedRealIndices.push_back(index);
	}
	markCueDraftDirty(index, CUE_DIRTY_ADDED);
}

vector<int> JPboxgroup::getCueDirtyIndices(unsigned int mask) const
{
	vector<int> result;
	for (int i = 0; i < cueState.draftRealIndices.size(); i++)
	{
		if (i >= cueState.draftDirtyFlags.size())
		{
			continue;
		}
		unsigned int flags = cueState.draftDirtyFlags[i];
		if (flags == CUE_DIRTY_NONE)
		{
			continue;
		}
		if (mask != 0 && (flags & mask) == 0)
		{
			continue;
		}
		result.push_back(cueState.draftRealIndices[i]);
	}
	return result;
}

string JPboxgroup::getCueDirtySummary() const
{
	int params = 0;
	int bypassPause = 0;
	int links = 0;
	int added = 0;
	int deleted = 0;
	bool stagedActive = false;
	bool presetActive = false;
	for (int i = 0; i < cueState.draftDirtyFlags.size(); i++)
	{
		unsigned int flags = cueState.draftDirtyFlags[i];
		if (flags & CUE_DIRTY_PARAMS) params++;
		if (flags & CUE_DIRTY_BYPASS_PAUSE) bypassPause++;
		if (flags & CUE_DIRTY_LINKS) links++;
		if (flags & CUE_DIRTY_ADDED) added++;
		if (flags & CUE_DIRTY_DELETED) deleted++;
		if (flags & CUE_DIRTY_STAGED_ACTIVE) stagedActive = true;
		if (flags & CUE_DIRTY_PRESET_ACTIVE) presetActive = true;
	}
	vector<string> parts;
	if (params > 0) parts.push_back("params " + ofToString(params));
	if (bypassPause > 0) parts.push_back("pause " + ofToString(bypassPause));
	if (links > 0) parts.push_back("links " + ofToString(links));
	if (added > 0) parts.push_back("new " + ofToString(added));
	if (deleted > 0) parts.push_back("delete " + ofToString(deleted));
	if (stagedActive) parts.push_back("active");
	if (presetActive) parts.push_back("group active");
	if (parts.empty())
	{
		return "";
	}
	string summary = " (";
	for (int i = 0; i < parts.size(); i++)
	{
		if (i > 0)
		{
			summary += ", ";
		}
		summary += parts[i];
	}
	summary += ")";
	return summary;
}

bool JPboxgroup::revertCueDraftBox(int index)
{
	// Operate on the cue's target graph (main or the active preset in group view).
	vector<JPbox *> &tboxes = getCueTargetBoxes();
	int &tActiveRender = getCueTargetActiveRender();
	int *selPtr = isGroupViewActive() ? &groupInspectorIndex : &openguinumber;

	if (!isCueDraftMode() || index < 0 || index >= (int)tboxes.size())
	{
		return false;
	}
	if (isCueAddedRealIndex(index))
	{
		string deletedName = tboxes[index]->name;
		for (int k = (int)tboxes.size() - 1; k >= 0; k--)
		{
			if (k == index || tboxes[k] == nullptr)
			{
				continue;
			}
			for (int l = 0; l < tboxes[k]->fbohandlergroup.getSize(); l++)
			{
				if (tboxes[k]->fbohandlergroup.getFboName(l) == deletedName)
				{
					tboxes[k]->fbohandlergroup.deleteFboPointer(l);
				}
			}
		}
		dropFinalLayersForDestroyedBox(tboxes[index]);
		tboxes[index]->clear();
		delete tboxes[index];
		tboxes[index] = nullptr;
		tboxes.erase(tboxes.begin() + index);
		cueState.cueAddedRealIndices.erase(
			std::remove(cueState.cueAddedRealIndices.begin(),
						cueState.cueAddedRealIndices.end(),
						index),
			cueState.cueAddedRealIndices.end());
		removeCueDraftDirty(index);
		for (int &addedIndex : cueState.cueAddedRealIndices)
		{
			if (addedIndex > index)
			{
				addedIndex--;
			}
		}
		for (int &dirtyIndex : cueState.dirtyDraftRealIndices)
		{
			if (dirtyIndex > index)
			{
				dirtyIndex--;
			}
		}
		if (*selPtr == index)
		{
			*selPtr = -1;
			for (int c = 0; c < controllers.size(); c++)
			{
				delete controllers[c];
				controllers[c] = nullptr;
			}
			controllers.clear();
		}
		else if (*selPtr > index)
		{
			(*selPtr)--;
		}
		if (tActiveRender > index)
		{
			tActiveRender--;
		}
		tActiveRender = tboxes.empty() ? 0 : ofClamp(tActiveRender, 0, int(tboxes.size()) - 1);
		requestCueRebuild();
		return true;
	}
	int draftIndex = findCueDraftCloneIndexForRealIndex(index);
	if (draftIndex < 0 || draftIndex >= cueState.draftBoxes.size() ||
		draftIndex >= cueState.draftBaselineParameters.size() ||
		tboxes[index] == nullptr || cueState.draftBoxes[draftIndex] == nullptr)
	{
		return false;
	}
	cueState.draftBoxes[draftIndex]->parameters = cueState.draftBaselineParameters[draftIndex];
	cueState.draftBoxes[draftIndex]->setonoff(cueState.draftBaselineOnOff[draftIndex]);
	cueState.draftBoxes[draftIndex]->setBypass(cueState.draftBaselineBypass[draftIndex]);
	cueState.draftBoxes[draftIndex]->copyCustomStateFrom(
		tboxes[index]);
	if (cueState.draftBoxes[draftIndex]->getTipo() == JPbox::PRESETBOX &&
		tboxes[index]->getTipo() == JPbox::PRESETBOX)
	{
		copyPresetInternalState(
			dynamic_cast<JPbox_preset *>(cueState.draftBoxes[draftIndex]),
			dynamic_cast<JPbox_preset *>(tboxes[index]));
	}
	removeCueDraftDirty(index);
	if (cueSelectedIndex() == index)
	{
		setControllers();
	}
	rewireCueDraftGraph();
	updateCueDraftGraph();
	return true;
}

void JPboxgroup::removeCueAddedBoxesFromRealGraph()
{
	if (cueState.cueAddedRealIndices.empty())
	{
		return;
	}
	// Operate on the cue's target graph (main boxes, or the target preset's
	// boxes in group view) and keep the matching selection index consistent.
	vector<JPbox *> &tboxes = getCueTargetBoxes();
	int &tActiveRender = getCueTargetActiveRender();
	int *selPtr = isGroupViewActive() ? &groupInspectorIndex : &openguinumber;

	vector<int> added = cueState.cueAddedRealIndices;
	std::sort(added.begin(), added.end(), std::greater<int>());
	added.erase(std::unique(added.begin(), added.end()), added.end());
	cueState.cueAddedRealIndices.clear();
	for (int i = 0; i < added.size(); i++)
	{
		int index = added[i];
		if (index < 0 || index >= (int)tboxes.size() || tboxes[index] == nullptr)
		{
			continue;
		}
		string deletedName = tboxes[index]->name;
		for (int k = (int)tboxes.size() - 1; k >= 0; k--)
		{
			if (k == index || tboxes[k] == nullptr)
			{
				continue;
			}
			for (int l = 0; l < tboxes[k]->fbohandlergroup.getSize(); l++)
			{
				if (tboxes[k]->fbohandlergroup.getFboName(l) == deletedName)
				{
					tboxes[k]->fbohandlergroup.deleteFboPointer(l);
				}
			}
		}
		dropFinalLayersForDestroyedBox(tboxes[index]);
		cueRetirement.retire(tboxes[index]);
		tboxes[index] = nullptr;
		tboxes.erase(tboxes.begin() + index);
		if (*selPtr == index)
		{
			*selPtr = -1;
			for (int c = 0; c < controllers.size(); c++)
			{
				delete controllers[c];
				controllers[c] = nullptr;
			}
			controllers.clear();
		}
		else if (*selPtr > index)
		{
			(*selPtr)--;
		}
		if (tActiveRender > index)
		{
			tActiveRender--;
		}
	}
	if (!tboxes.empty())
	{
		tActiveRender = ofClamp(tActiveRender, 0, int(tboxes.size()) - 1);
	}
	else
	{
		tActiveRender = 0;
	}
}
void JPboxgroup::removeCueAddedGroupBoxes()
{
	if (cueAddedGroupBoxes.empty())
	{
		return;
	}
	for (auto &entry : cueAddedGroupBoxes)
	{
		JPbox_preset *preset = entry.first;
		JPbox *box = entry.second;
		if (preset == nullptr || box == nullptr)
		{
			continue;
		}
		int idx = -1;
		for (int i = 0; i < (int)preset->boxes.size(); i++)
		{
			if (preset->boxes[i] == box)
			{
				idx = i;
				break;
			}
		}
		if (idx < 0)
		{
			continue; // already removed
		}
		// Drop any sibling links referencing this box.
		string deletedName = box->name;
		for (int k = 0; k < (int)preset->boxes.size(); k++)
		{
			if (k == idx || preset->boxes[k] == nullptr)
			{
				continue;
			}
			for (int l = 0; l < preset->boxes[k]->fbohandlergroup.getSize(); l++)
			{
				if (preset->boxes[k]->fbohandlergroup.getFboName(l) == deletedName)
				{
					preset->boxes[k]->fbohandlergroup.deleteFboPointer(l);
				}
			}
		}
		dropFinalLayersForDestroyedBox(box);
		cueRetirement.retire(box);
		preset->boxes.erase(preset->boxes.begin() + idx);
		if (preset->activeRender > idx)
		{
			preset->activeRender--;
		}
		preset->activeRender = preset->boxes.empty() ? 0 : ofClamp(preset->activeRender, 0, (int)preset->boxes.size() - 1);
		// Fix the group-view selection if it pointed at/after the removed box.
		if (isGroupViewActive() && getActivePreset() == preset)
		{
			if (groupInspectorIndex == idx)
			{
				groupInspectorIndex = -1;
			}
			else if (groupInspectorIndex > idx)
			{
				groupInspectorIndex--;
			}
		}
	}
	cueAddedGroupBoxes.clear();
}

bool JPboxgroup::commitCueDraftLink(int targetRealIndex, int linkIndex, int sourceRealIndex)
{
	vector<JPbox *> &target = getCueTargetBoxes();
	if (!isCueDraftMode() ||
		targetRealIndex < 0 || targetRealIndex >= (int)target.size() ||
		sourceRealIndex < 0 || sourceRealIndex >= (int)target.size())
	{
		return false;
	}
	JPbox *targetDraft = getCueDraftBoxForRealIndex(targetRealIndex);
	JPbox *sourceDraft = getCueDraftBoxForRealIndex(sourceRealIndex);
	if (targetDraft == nullptr ||
		linkIndex < 0 ||
		linkIndex >= targetDraft->fbohandlergroup.getSize() ||
		target[sourceRealIndex] == nullptr)
	{
		return false;
	}
	if (sourceDraft != nullptr)
	{
		targetDraft->fbohandlergroup.setFboPointer(&sourceDraft->fbo, &sourceDraft->name, linkIndex);
	}
	else
	{
		targetDraft->fbohandlergroup.setFboPointer(&target[sourceRealIndex]->fbo, &target[sourceRealIndex]->name, linkIndex);
	}
	markCueDraftDirty(targetRealIndex, CUE_DIRTY_LINKS);
	updateCueDraftGraph();
	return true;
}

void JPboxgroup::copyCueDraftLinksToReal(int realIndex)
{
	vector<JPbox *> &target = getCueTargetBoxes();
	int draftIndex = findCueDraftCloneIndexForRealIndex(realIndex);
	if (draftIndex < 0 || draftIndex >= cueState.draftBoxes.size() ||
		realIndex < 0 || realIndex >= (int)target.size() ||
		cueState.draftBoxes[draftIndex] == nullptr ||
		target[realIndex] == nullptr)
	{
		return;
	}
	JPbox *draftBox = cueState.draftBoxes[draftIndex];
	int maxLinks = std::min(draftBox->fbohandlergroup.getSize(), target[realIndex]->fbohandlergroup.getSize());
	for (int linkIndex = 0; linkIndex < maxLinks; linkIndex++)
	{
		if (!draftBox->fbohandlergroup.getisPointerSet(linkIndex))
		{
			target[realIndex]->fbohandlergroup.deleteFboPointer(linkIndex);
			continue;
		}
		string linkedName = draftBox->fbohandlergroup.getFboName(linkIndex);
		int linkedRealIndex = findCueTargetBoxIndexByName(linkedName);
		if (linkedRealIndex >= 0 && linkedRealIndex < (int)target.size() && target[linkedRealIndex] != nullptr)
		{
			target[realIndex]->fbohandlergroup.setFboPointer(&target[linkedRealIndex]->fbo,
															&target[linkedRealIndex]->name,
															linkIndex);
		}
		else
		{
			target[realIndex]->fbohandlergroup.deleteFboPointer(linkIndex);
		}
	}
}

void JPboxgroup::rewireCueDraftGraph()
{
	vector<JPbox *> &target = getCueTargetBoxes();
	for (int draftIndex = 0; draftIndex < cueState.draftBoxes.size(); draftIndex++)
	{
		int realIndex = cueState.draftRealIndices[draftIndex];
		if (realIndex < 0 || realIndex >= (int)target.size() || cueState.draftBoxes[draftIndex] == nullptr)
		{
			continue;
		}
		if ((getCueDraftDirtyFlags(realIndex) & CUE_DIRTY_LINKS) != 0)
		{
			continue;
		}
		for (int linkIndex = 0; linkIndex < cueState.draftBoxes[draftIndex]->fbohandlergroup.getSize() &&
			 linkIndex < target[realIndex]->fbohandlergroup.getSize(); linkIndex++)
		{
			if (!target[realIndex]->fbohandlergroup.getisPointerSet(linkIndex))
			{
				continue;
			}
			string linkedName = target[realIndex]->fbohandlergroup.getFboName(linkIndex);
			int linkedRealIndex = findCueTargetBoxIndexByName(linkedName);
			int linkedDraftIndex = findCueDraftCloneIndexForRealIndex(linkedRealIndex);
			if (linkedDraftIndex >= 0 && linkedDraftIndex < cueState.draftBoxes.size())
			{
				cueState.draftBoxes[draftIndex]->fbohandlergroup.setFboPointer(&cueState.draftBoxes[linkedDraftIndex]->fbo,
																			   &cueState.draftBoxes[linkedDraftIndex]->name,
																			   linkIndex);
			}
			else if (linkedRealIndex >= 0 && linkedRealIndex < (int)target.size())
			{
				cueState.draftBoxes[draftIndex]->fbohandlergroup.setFboPointer(&target[linkedRealIndex]->fbo,
																			   &target[linkedRealIndex]->name,
																			   linkIndex);
			}
		}
	}
}

void JPboxgroup::updateCueDraftGraph()
{
    // Input callbacks only request work. The regular render update is the sole
    // publisher, so several slider/link events cannot advance feedback twice.
    cueUpdateRequested = true;
}

void JPboxgroup::updateCueDraftGraphNow()
{
    if (!isCueDraftMode()) return;
    cueLastUpdateFrame = uint64_t(ofGetFrameNum());
    cueUpdateRequested = false;
    jp_perf::Scope profile("cue.render");
	vector<JPbox *> &target = getCueTargetBoxes();
	vector<bool> required(cueState.draftBoxes.size(), false);
    const auto sourceIndices = jp_graph_index::firstIndices<ofFbo*>(cueState.draftBoxes,
        [](JPbox *box) { return &box->fbo; });
	std::function<void(int)> markDraftDependencies = [&](int index)
	{
		if (index < 0 || index >= (int)cueState.draftBoxes.size() ||
			required[index] || cueState.draftBoxes[index] == nullptr)
		{
			return;
		}
		required[index] = true;
		JPbox *consumer = cueState.draftBoxes[index];
		for (int inlet = 0; inlet < consumer->fbohandlergroup.getSize(); ++inlet)
		{
			if (!consumer->fbohandlergroup.getisPointerSet(inlet)) continue;
			ofFbo *input = consumer->fbohandlergroup.getFboPointerReference(inlet);
            const auto source = sourceIndices.find(input);
            if (source != sourceIndices.end()) markDraftDependencies(source->second);
		}
	};
	auto markDraftBox = [&](JPbox *box)
	{
        if (!box) return;
        const auto source = sourceIndices.find(&box->fbo);
        if (source != sourceIndices.end()) markDraftDependencies(source->second);
	};
	markDraftBox(cueState.draftOutputBox);
	markDraftBox(getCuePreviewBox());
	for (int i = 0; i < (int)cueState.draftBoxes.size(); ++i)
	{
		if (cueState.draftBoxes[i] != nullptr)
		{
			cueState.draftBoxes[i]->setRenderThisFrame(required[i]);
		}
	}
	for (int i = 0; i < cueState.draftBoxes.size(); i++)
	{
		if (cueState.draftBoxes[i] == nullptr)
		{
			continue;
		}
		int realIndex = cueState.draftRealIndices[i];
		if (realIndex >= 0 && realIndex < (int)target.size() && target[realIndex] != nullptr)
		{
			int type = target[realIndex]->getTipo();
			if (type == target[realIndex]->PRESETBOX)
			{
				if (isCueDraftDirty(realIndex))
				{
					// Staged edits: re-render the draft preset, re-rendering its
					// supported sub-boxes with their own parameters, sharing
                    // camera capture and mirroring unsupported sources.
					renderPresetDraftMirroringLive(dynamic_cast<JPbox_preset *>(cueState.draftBoxes[i]),
												   dynamic_cast<JPbox_preset *>(target[realIndex]));
				}
				else
				{
					// Clean passthrough: mirror the live composite.
					copyFboStraight(target[realIndex]->fbo,
						cueState.draftBoxes[i]->fbo);
				}
				continue;
			}
			if (!rendersCueDraft(type))
			{
				// Sources without an independent draft renderer mirror live output.
				cueState.draftBoxes[i]->update();
				copyFboStraight(target[realIndex]->fbo,
					cueState.draftBoxes[i]->fbo);
				continue;
			}
		}
		// Re-render supported boxes with staged parameters and draft graph inputs.
		if (cueState.draftBoxes[i] != nullptr)
		{
			cueState.draftBoxes[i]->update();
		}
	}
}
void JPboxgroup::renderPresetDraftMirroringLive(JPbox_preset *draftPreset, JPbox_preset *livePreset)
{
	if (draftPreset == nullptr || livePreset == nullptr)
	{
		return;
	}
	// This renderer intentionally bypasses JPbox_preset::update(), so resolve
	// staged public inlets here before any child shader samples its inputs.
	draftPreset->pruneInvalidExposedTextureInputs();
	draftPreset->syncExposedTextureInputs();
	int n = std::min((int)draftPreset->boxes.size(), (int)livePreset->boxes.size());
	// Render internal boxes back-to-front (dependency order, matching JPbox_preset::updateFBO).
	for (int i = n - 1; i >= 0; i--)
	{
		JPbox *d = draftPreset->boxes[i];
		JPbox *l = livePreset->boxes[i];
		if (d == nullptr || l == nullptr)
		{
			continue;
		}
		int t = l->getTipo();
		if (rendersCueDraft(t))
		{
			// Re-render with staged params, reading its (draft internal) inputs.
			d->update();
		}
		else if (t == JPbox::PRESETBOX)
		{
			renderPresetDraftMirroringLive(dynamic_cast<JPbox_preset *>(d),
										   dynamic_cast<JPbox_preset *>(l));
		}
		else if (d->fbo.isAllocated() && l->fbo.isAllocated())
		{
			// Other sources (video/spout/ndi): mirror the live
			// output instead of re-opening the device.
			copyFboStraight(l->fbo, d->fbo);
		}
	}
	// Composite through the same local crossfade used by live presets so a
	// staged group activation animates in the CUE preview as well.
	draftPreset->renderActiveRender();
}

void JPboxgroup::copyParametersByNameOrIndex(JPParameterGroup &destination, JPParameterGroup &source)
{
	for (int srcIndex = 0; srcIndex < source.getSize(); srcIndex++)
	{
		int dstIndex = -1;
		string srcName = source.getName(srcIndex);
		for (int i = 0; i < destination.getSize(); i++)
		{
			if (destination.getName(i) == srcName)
			{
				dstIndex = i;
				break;
			}
		}
		if (dstIndex < 0 && srcIndex < destination.getSize())
		{
			dstIndex = srcIndex;
		}
		if (dstIndex < 0 || dstIndex >= destination.getSize() ||
			destination.getType(dstIndex) != source.getType(srcIndex))
		{
			continue;
		}
		if (source.getType(srcIndex) == source.FLOAT)
		{
			destination.setFloatValue(source.getFloatValue(srcIndex), dstIndex);
			destination.setFloatLerpValue(source.getLerpValue(srcIndex), dstIndex);
			destination.setRangeMin(source.getRangeMin(srcIndex), dstIndex);
			destination.setRangeMax(source.getRangeMax(srcIndex), dstIndex);
			destination.setRangeEnabled(
				source.getJParameter(srcIndex)->rangeEnabled, dstIndex);
			destination.setSpeed(source.getSpeed(srcIndex), dstIndex);
			destination.setBpmRate(source.getBpmRate(srcIndex), dstIndex);
			destination.setAudioSource(source.getAudioSource(srcIndex), dstIndex);
			destination.setAudioDiv(source.getAudioDiv(srcIndex), dstIndex);
			destination.setAudioBase(source.getAudioBase(srcIndex), dstIndex);
			destination.setAudioAmount(source.getAudioAmount(srcIndex), dstIndex);
			destination.setAudioInvert(source.getAudioInvert(srcIndex), dstIndex);
		destination.setAudioDrivesSpeed(source.getAudioDrivesSpeed(srcIndex), dstIndex);
		destination.setAudioSpeedDirection(source.getAudioSpeedDirection(srcIndex), dstIndex);
			destination.setAudioThreshold(source.getAudioThreshold(srcIndex), dstIndex);
			destination.setAudioCurve(source.getAudioCurve(srcIndex), dstIndex);
			destination.setAudioAttackMs(source.getAudioAttackMs(srcIndex), dstIndex);
			destination.setAudioReleaseMs(source.getAudioReleaseMs(srcIndex), dstIndex);
			destination.setmovetype(source.getMovType(srcIndex), dstIndex);
			destination.setlastmovetype(
				source.getLastMovType(srcIndex), dstIndex);
		}
		else if (source.getType(srcIndex) == source.BOOL)
		{
			destination.setBoolValue(source.getBoolValue(srcIndex), dstIndex);
		}
		JPParameter *destinationParameter = destination.getJParameter(dstIndex);
		JPParameter *sourceParameter = source.getJParameter(srcIndex);
		destinationParameter->randomLocked = sourceParameter->randomLocked;
		destinationParameter->defaultFloatValue =
			sourceParameter->defaultFloatValue;
		destinationParameter->defaultBoolValue =
			sourceParameter->defaultBoolValue;
	}
}
