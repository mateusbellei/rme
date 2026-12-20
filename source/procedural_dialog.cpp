//////////////////////////////////////////////////////////////////////
// This file is part of Remere's Map Editor
//////////////////////////////////////////////////////////////////////

#include "main.h"

#include "procedural_dialog.h"
#include "procedural_headless.h"
#include "procedural_recipe.h"
#include "editor.h"
#include "gui.h"
#include "world_editor.h"
#include "world_existing_editor.h"
#include "world_export.h"
#include "world_inputs.h"
#include "world_decoration.h"
#include <wx/imagpng.h>
#include <wx/wfstream.h>
#include "procedural_mask.h"
#include <wx/scrolwin.h>
#include <wx/dcclient.h>
#include <cmath>
#include <wx/progdlg.h>
#include <wx/stopwatch.h>
#include <wx/display.h>
#include <wx/dir.h>
#include <wx/notebook.h>
#include <wx/statline.h>

namespace {
	wxSize DialogSize(wxWindow* parent, int width, int height) {
		int monitor = wxDisplay::GetFromWindow(parent);
		wxDisplay display(monitor == wxNOT_FOUND ? 0 : monitor);
		const wxRect area = display.GetClientArea();
		return wxSize(std::min(width, std::max(320, area.width - 40)), std::min(height, std::max(320, area.height - 60)));
	}
	WorldGen::ProgressCallback DialogProgress(wxProgressDialog& dialog) {
		// Shared state makes copied std::function callbacks throttle the same dialog.
		struct State {
			wxStopWatch elapsed;
			wxString last;
			int percent = -1;
		};
		auto state = std::make_shared<State>();
		return [&dialog, state](const char* stage, int percent) {
			const wxString label = wxString::FromUTF8(stage);
			if (label == state->last && percent == state->percent && state->elapsed.Time() < 40) {
				return true;
			}
			state->last = label;
			state->percent = percent;
			state->elapsed.Start();
			return dialog.Update(percent, label);
		};
	}
}

enum {
	ID_BROWSE_IMAGE = wxID_HIGHEST + 3001,
	ID_BROWSE_LEGEND,
	ID_SAVE_RECIPE,
	ID_LOAD_RECIPE,
	ID_GENERATE,
	ID_MODE_IMAGE,
	ID_MODE_PROMPT,
	ID_MODE_PROMPT_IMAGE,
	ID_USE_SELECTION,
	ID_BORDERIZE,
	ID_RANDOMIZE,
	ID_PLACE_WALLS,
	ID_PRESET,
	ID_ELEVATION,
	ID_DOODADS,
	ID_DOODAD_DENSITY,
	ID_REFERENCE_WEIGHT,
	ID_SIDECAR,
	ID_MODE_WORLD,
	ID_WORLD_SETTINGS
};

ProceduralDialog::ProceduralDialog(wxWindow* parent, Editor& editor) :
	wxDialog(parent, wxID_ANY, "Procedural Generation", wxDefaultPosition, wxSize(560, 680), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
	editor(editor) {
	content = new wxScrolledWindow(this, wxID_ANY);
	content->SetScrollRate(0, 16);
	wxBoxSizer* top = new wxBoxSizer(wxVERTICAL);
	auto* title = new wxStaticText(content, wxID_ANY, "World recipe");
	title->SetFont(title->GetFont().Bold());
	top->Add(title, 0, wxALL, 8);
	recipeChoice = new wxChoice(content, wxID_ANY);
	recipeChoice->Append("Choose another recipe...");
	const wxString directory = g_gui.GetProceduralDataDirectory() + "recipes/";
	wxDir recipes;
	wxString filename;
	if (wxDir::Exists(directory) && recipes.Open(directory) && recipes.GetFirst(&filename, "*.json", wxDIR_FILES)) {
		do { recipeFiles.Add(directory + filename); } while (recipes.GetNext(&filename));
	}
	recipeFiles.Sort();
	for (const auto& file : recipeFiles) {
		wxString label = wxFileName(file).GetName();
		label.Replace("_", " ");
		recipeChoice->Append(label);
	}
	recipeChoice->SetSelection(0);
	top->Add(recipeChoice, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
	recipeSummary = new wxStaticText(content, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
	recipeSummary->SetMinSize(wxSize(1, 2 * recipeSummary->GetCharHeight() + 6));
	top->Add(recipeSummary, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
	advanced = new wxCheckBox(content, wxID_ANY, "Show legend, PNG import and text prompt tools");
	top->Add(advanced, 0, wxLEFT | wxRIGHT | wxBOTTOM, 8);

	modeBox = new wxStaticBoxSizer(wxVERTICAL, content, "Mode");
	rbImageMask = new wxRadioButton(content, ID_MODE_IMAGE, "Image mask -> biomes", wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
	rbTextPrompt = new wxRadioButton(content, ID_MODE_PROMPT, "Text prompt -> map");
	rbPromptWithImage = new wxRadioButton(content, ID_MODE_PROMPT_IMAGE, "Prompt + reference image");
	rbWorldPlan = new wxRadioButton(content, ID_MODE_WORLD, "World planner: continents, settlements and caves");
	modeBox->Add(rbImageMask, 0, wxALL, 4);
	modeBox->Add(rbTextPrompt, 0, wxALL, 4);
	modeBox->Add(rbPromptWithImage, 0, wxALL, 4);
	modeBox->Add(rbWorldPlan, 0, wxALL, 4);
	top->Add(modeBox, 0, wxEXPAND | wxALL, 8);

	wxFlexGridSizer* grid = new wxFlexGridSizer(0, 2, 8, 8);
	formGrid = grid;
	grid->AddGrowableCol(1, 1);

	grid->Add(new wxStaticText(content, wxID_ANY, "Image:"), 0, wxALIGN_CENTER_VERTICAL);
	wxBoxSizer* imageRow = new wxBoxSizer(wxHORIZONTAL);
	txtImagePath = new wxTextCtrl(content, wxID_ANY);
	imageRow->Add(txtImagePath, 1, wxEXPAND | wxRIGHT, 4);
	imageRow->Add(new wxButton(content, ID_BROWSE_IMAGE, "Browse..."), 0);
	grid->Add(imageRow, 1, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Legend / color mappings (JSON):"), 0, wxALIGN_CENTER_VERTICAL);
	wxBoxSizer* legendRow = new wxBoxSizer(wxHORIZONTAL);
	txtLegendPath = new wxTextCtrl(content, wxID_ANY, g_gui.GetProceduralDataDirectory() + wxString("world_legend.json"));
	txtLegendPath->SetName("Legend path");
	legendRow->Add(txtLegendPath, 1, wxEXPAND | wxRIGHT, 4);
	legendRow->Add(new wxButton(content, ID_BROWSE_LEGEND, "Browse..."), 0);
	grid->Add(legendRow, 1, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Prompt:"), 0, wxALIGN_TOP);
	txtPrompt = new wxTextCtrl(content, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 72), wxTE_MULTILINE);
	grid->Add(txtPrompt, 1, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Preset:"), 0, wxALIGN_CENTER_VERTICAL);
	cboPreset = new wxComboBox(content, ID_PRESET, wxEmptyString, wxDefaultPosition, wxDefaultSize, 0, nullptr, wxCB_READONLY);
	cboPreset->Append("Auto (from prompt)");
	cboPreset->Append("Forest");
	cboPreset->Append("Desert");
	cboPreset->Append("Cave");
	cboPreset->Append("City");
	cboPreset->Append("Coast");
	cboPreset->Append("Mountain (multi-floor)");
	cboPreset->Append("Ice / Snow");
	cboPreset->SetSelection(0);
	grid->Add(cboPreset, 1, wxEXPAND);

	lblElevation = new wxStaticText(content, wxID_ANY, "Elevation / depth (0 = auto/off):");
	grid->Add(lblElevation, 0, wxALIGN_CENTER_VERTICAL);
	spnElevation = new wxSpinCtrl(content, ID_ELEVATION, "0", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 6, 0);
	grid->Add(spnElevation, 0, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Reference blend %:"), 0, wxALIGN_CENTER_VERTICAL);
	spnReferenceWeight = new wxSpinCtrl(content, ID_REFERENCE_WEIGHT, "0", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 100, 35);
	grid->Add(spnReferenceWeight, 0, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Width / height / floor"), 0, wxALIGN_CENTER_VERTICAL);
	wxBoxSizer* sizeRow = new wxBoxSizer(wxHORIZONTAL);
	spnWidth = new wxSpinCtrl(content, wxID_ANY, "512", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 65000, 512);
	spnHeight = new wxSpinCtrl(content, wxID_ANY, "512", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 65000, 512);
	spnZ = new wxSpinCtrl(content, wxID_ANY, "7", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 15, 7);
	sizeRow->Add(spnWidth, 1, wxRIGHT, 4);
	sizeRow->Add(spnHeight, 1, wxRIGHT, 4);
	sizeRow->Add(spnZ, 1);
	grid->Add(sizeRow, 1, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Master seed"), 0, wxALIGN_CENTER_VERTICAL);
	spnSeed = new wxSpinCtrlDouble(content, wxID_ANY, "1337", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 4294967295.0, 1337, 1);
	spnSeed->SetDigits(0);
	spnSeed->SetName("Master seed");
	spnWidth->SetName("Region width");
	spnHeight->SetName("Region height");
	spnZ->SetName("Surface floor");
	grid->Add(spnSeed, 0, wxEXPAND);

	grid->Add(new wxStaticText(content, wxID_ANY, "Origin X / Y"), 0, wxALIGN_CENTER_VERTICAL);
	wxBoxSizer* originRow = new wxBoxSizer(wxHORIZONTAL);
	spnOriginX = new wxSpinCtrl(content, wxID_ANY, "0", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, MAP_MAX_WIDTH, 0);
	spnOriginY = new wxSpinCtrl(content, wxID_ANY, "0", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, MAP_MAX_HEIGHT, 0);
	originRow->Add(spnOriginX, 1, wxRIGHT, 4);
	originRow->Add(spnOriginY, 1);
	grid->Add(originRow, 1, wxEXPAND);
	top->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

	wxStaticBoxSizer* sbTarget = new wxStaticBoxSizer(wxVERTICAL, content, "Target area");
	chkUseSelection = new wxCheckBox(content, ID_USE_SELECTION, "Use current map selection");
	chkUseSelection->SetName("Use current map selection");
	sbTarget->Add(chkUseSelection, 0, wxALL, 4);
	targetSummary = new wxStaticText(content, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
	targetSummary->SetMinSize(wxSize(1, 2 * targetSummary->GetCharHeight() + 6));
	sbTarget->Add(targetSummary, 0, wxEXPAND | wxALL, 4);
	chkProtectExisting = new wxCheckBox(content, wxID_ANY, "Protect existing tiles when applying a world");
	chkProtectExisting->SetValue(true);
	sbTarget->Add(chkProtectExisting, 0, wxALL, 4);
	top->Add(sbTarget, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

	auto* actions = new wxBoxSizer(wxHORIZONTAL);
	btnWorldSettings = new wxButton(content, ID_WORLD_SETTINGS, "World settings...");
	actions->Add(btnWorldSettings, 1, wxRIGHT, 8);
	auto* improveExisting = new wxButton(content, wxID_ANY, "Analyze / improve existing map...");
	actions->Add(improveExisting, 1);
	improveExisting->Bind(wxEVT_BUTTON, &ProceduralDialog::OnImproveExisting, this);
	top->Add(actions, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

	wxStaticBoxSizer* sbPipeline = new wxStaticBoxSizer(wxVERTICAL, content, "Post-processing");
	chkBorderize = new wxCheckBox(content, ID_BORDERIZE, "Borderize after generation");
	chkRandomize = new wxCheckBox(content, ID_RANDOMIZE, "Randomize ground variants");
	chkPlaceWalls = new wxCheckBox(content, ID_PLACE_WALLS, "Place walls on cave/city edges");
	chkDoodads = new wxCheckBox(content, ID_DOODADS, "Place biome doodads (trees, ice props, etc.)");
	chkSidecar = new wxCheckBox(content, ID_SIDECAR, "Run Python sidecar (LLM hook)");
	chkBorderize->SetValue(true);
	chkRandomize->SetValue(true);
	chkPlaceWalls->SetValue(true);
	sbPipeline->Add(chkBorderize, 0, wxALL, 4);
	sbPipeline->Add(chkRandomize, 0, wxALL, 4);
	sbPipeline->Add(chkPlaceWalls, 0, wxALL, 4);
	sbPipeline->Add(chkDoodads, 0, wxALL, 4);
	sbPipeline->Add(chkSidecar, 0, wxALL, 4);
	wxBoxSizer* doodadRow = new wxBoxSizer(wxHORIZONTAL);
	doodadRow->Add(new wxStaticText(content, wxID_ANY, "Doodad density %:"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	spnDoodadDensity = new wxSpinCtrl(content, ID_DOODAD_DENSITY, "12", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 100, 12);
	doodadRow->Add(spnDoodadDensity, 0);
	sbPipeline->Add(doodadRow, 0, wxALL, 4);
	top->Add(sbPipeline, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

	content->SetSizer(top);
	auto* outer = new wxBoxSizer(wxVERTICAL);
	outer->Add(content, 1, wxEXPAND);
	outer->Add(new wxStaticLine(this), 0, wxEXPAND);
	auto* bottom = new wxBoxSizer(wxHORIZONTAL);
	bottom->Add(new wxButton(this, ID_LOAD_RECIPE, "Load recipe..."), 0, wxRIGHT, 6);
	bottom->Add(new wxButton(this, ID_SAVE_RECIPE, "Save recipe..."), 0, wxRIGHT, 6);
	bottom->AddStretchSpacer();
	btnGenerate = new wxButton(this, ID_GENERATE, "Preview world...");
	bottom->Add(btnGenerate, 0, wxRIGHT, 6);
	bottom->Add(new wxButton(this, wxID_CANCEL, "Close"), 0);
	outer->Add(bottom, 0, wxEXPAND | wxALL, 10);
	SetSizer(outer);
	SetMinSize(DialogSize(this, FromDIP(510), FromDIP(450)));
	SetSize(DialogSize(this, FromDIP(610), FromDIP(690)));
	Layout();
	CentreOnParent();

	rbWorldPlan->SetValue(true);
	UpdateElevationLabel();
	{
		wxCommandEvent modeEvent;
		OnModeChanged(modeEvent);
	}

	if (editor.hasSelection()) {
		chkUseSelection->SetValue(true);
		SyncFromSelection();
	}

	Bind(wxEVT_BUTTON, &ProceduralDialog::OnBrowseImage, this, ID_BROWSE_IMAGE);
	Bind(wxEVT_BUTTON, &ProceduralDialog::OnBrowseLegend, this, ID_BROWSE_LEGEND);
	Bind(wxEVT_BUTTON, &ProceduralDialog::OnSaveRecipe, this, ID_SAVE_RECIPE);
	Bind(wxEVT_BUTTON, &ProceduralDialog::OnLoadRecipe, this, ID_LOAD_RECIPE);
	Bind(wxEVT_BUTTON, &ProceduralDialog::OnWorldSettings, this, ID_WORLD_SETTINGS);
	Bind(wxEVT_RADIOBUTTON, &ProceduralDialog::OnModeChanged, this, ID_MODE_WORLD);
	Bind(wxEVT_BUTTON, &ProceduralDialog::OnGenerate, this, ID_GENERATE);
	Bind(wxEVT_RADIOBUTTON, &ProceduralDialog::OnModeChanged, this, ID_MODE_IMAGE);
	Bind(wxEVT_RADIOBUTTON, &ProceduralDialog::OnModeChanged, this, ID_MODE_PROMPT);
	Bind(wxEVT_RADIOBUTTON, &ProceduralDialog::OnModeChanged, this, ID_MODE_PROMPT_IMAGE);
	Bind(wxEVT_CHECKBOX, &ProceduralDialog::OnUseSelectionChanged, this, ID_USE_SELECTION);
	advanced->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) { OnModeChanged(event); });
	recipeChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
		const int index = recipeChoice->GetSelection();
		if (index == 0) {
			recipeChoice->SetSelection(activeRecipe);
			wxCommandEvent event;
			OnLoadRecipe(event);
		} else if (index > 0 && !LoadRecipe(recipeFiles[index - 1])) {
			recipeChoice->SetSelection(activeRecipe);
		}
	});
	Bind(wxEVT_COMBOBOX, &ProceduralDialog::OnPresetChanged, this, ID_PRESET);
	chkProtectExisting->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { RefreshSummary(); });
	for (auto* spin : { spnWidth, spnHeight, spnZ, spnOriginX, spnOriginY }) {
		spin->Bind(wxEVT_TEXT, [this](wxCommandEvent& event) { RefreshSummary(); event.Skip(); });
		spin->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent& event) { RefreshSummary(); event.Skip(); });
	}
	const auto starter = directory + "starter.json";
	if (wxFileExists(starter)) LoadRecipe(starter);
	RefreshSummary();
	recipeChoice->SetFocus();
}

void ProceduralDialog::ShowRegion(const GenerationRegion& region) {
	spnOriginX->SetValue(region.originX);
	spnOriginY->SetValue(region.originY);
	spnWidth->SetValue(region.width);
	spnHeight->SetValue(region.height);
	spnZ->SetValue(region.z);
}

void ProceduralDialog::SyncFromSelection() {
	const bool local = rbWorldPlan->GetValue() && !worldSettings.natureMaskPath.empty();
	if (local) chkUseSelection->SetValue(false);
	chkUseSelection->Enable(!local);
	const bool selected = chkUseSelection->GetValue() && editor.hasSelection();
	if (selected) {
		if (!usingSelection) manualRegion = BuildSpecFromDialog().region;
		const Position lo = editor.selection.minPosition(), hi = editor.selection.maxPosition();
		GenerationRegion region;
		region.originX = lo.x;
		region.originY = lo.y;
		region.width = hi.x - lo.x + 1;
		region.height = hi.y - lo.y + 1;
		region.z = lo.z;
		ShowRegion(region);
	} else if (usingSelection) {
		ShowRegion(manualRegion);
	}
	usingSelection = selected;
	for (auto* spin : { spnWidth, spnHeight, spnZ, spnOriginX, spnOriginY }) spin->Enable(!selected);
	RefreshSummary();
}

void ProceduralDialog::RefreshSummary() {
	const auto& settings = worldSettings.settings;
	const bool world = rbWorldPlan->GetValue();
	const bool local = world && !worldSettings.natureMaskPath.empty();
	wxString summary;
	if (world) {
		summary = wxString::Format("%s  |  Towns %d  |  Buildings per town %d  |  Upper floors %d  |  Cave levels %d",
			settings.shape == WorldGen::LandShape::Continent ? "Continent" : "Archipelago",
			settings.settlementCount, settings.buildingsPerSettlement, settings.buildingLevels - 1, settings.caveDepth);
		wxArrayString fixed;
		if (!worldSettings.heightmapPath.empty() || !worldSettings.biomeHintsPath.empty() || !worldSettings.landMaskPath.empty()) fixed.Add("PNG terrain");
		if (!settings.settlementAnchors.empty()) fixed.Add("town centers");
		if (settings.caveSeed) fixed.Add(wxString::Format("cave seed %u", *settings.caveSeed));
		if (worldSettings.objectSeed) fixed.Add(wxString::Format("object seed %u", *worldSettings.objectSeed));
		wxString fixedList = wxJoin(fixed, ',');
		fixedList.Replace(",", ", ");
		summary += fixed.empty() ? wxString("\nCaves and objects use the master seed.") : "\nFixed inputs  |  " + fixedList;
	} else {
		summary = "Direct generation uses the fields below. Review the target before generating.\nSwitch to World planner for a preview with multiple floors.";
	}
	recipeSummary->SetLabelText(summary);
	recipeSummary->SetToolTip(summary + (activeRecipe ? "\n" + recipeFiles[activeRecipe - 1] : wxString()));
	const bool selection = chkUseSelection->GetValue();
	const auto region = BuildSpecFromDialog().region;
	auto target = wxString::Format("X %d..%d    Y %d..%d    Surface z=%d", region.originX, region.originX + region.width - 1,
		region.originY, region.originY + region.height - 1, region.z);
	wxString reason;
	if (selection && !editor.hasSelection()) reason = "No tiles selected. Uncheck selection to use the recipe area.";
	else if (selection && editor.selection.minPosition().z != editor.selection.maxPosition().z) reason = "Select tiles on one floor only.";
	else if (world) {
		auto current = settings;
		current.width = region.width;
		current.height = region.height;
		std::string issue;
		if (!WorldGen::ValidateSettings(current, issue)) reason = wxstr(issue);
		else if (region.originX + region.width > editor.map.getWidth() || region.originY + region.height > editor.map.getHeight())
			reason = wxString::Format("Outside the %d x %d map. Change the origin or size.", editor.map.getWidth(), editor.map.getHeight());
		else if (region.z < std::max(current.buildingLevels - 1, current.mountainLevels) || region.z + current.caveDepth > MAP_MAX_LAYER)
			reason = "Adjust the surface floor or reduce building, mountain or cave levels.";
		else if (local && selection) reason = "Uncheck selection to use the local mask at its saved origin.";
	}
	if (selection) target += "    |    Selection bounds";
	if (!reason.empty()) target += "\n" + reason;
	else if (local && chkProtectExisting->GetValue()) target += "\nLocal mask protected. Enable replacement in the preview to apply.";
	else if (local) target += wxString::Format("\nReplace nature inside the mask on z=%d only.", region.z + worldSettings.natureFloor);
	else if (selection) target += "\nGeneration fills the rectangle. Improve edits selected tiles only.";
	else if (world && !chkProtectExisting->GetValue()) target += "\nApplying can replace existing ground and objects across all planned floors.";
	else target += "\nSmaller z is above the surface. Larger z is underground.";
	targetSummary->SetLabelText(target);
	targetSummary->SetToolTip(target);
	btnGenerate->Enable(reason.empty());
	btnGenerate->SetToolTip(reason.empty() ? wxString(world ? "Inspect terrain and floors before applying." : "Generate directly into the map.") : reason);
}

void ProceduralDialog::UpdateElevationLabel() {
	const GenerationPreset preset = GetSelectedPreset();
	if (preset == GenerationPreset::Cave) {
		lblElevation->SetLabel("Cave depth (floors down):");
	} else if (preset == GenerationPreset::Mountain || preset == GenerationPreset::Ice) {
		lblElevation->SetLabel("Elevation levels (floors up):");
	} else {
		lblElevation->SetLabel("Elevation / depth (0 = auto/off):");
	}
}

void ProceduralDialog::OnUseSelectionChanged(wxCommandEvent& event) {
	SyncFromSelection();
}

void ProceduralDialog::OnModeChanged(wxCommandEvent& event) {
	if (!advanced->GetValue() && !rbWorldPlan->GetValue()) rbWorldPlan->SetValue(true);
	const bool worldMode = rbWorldPlan->GetValue();
	content->GetSizer()->Show(modeBox, advanced->GetValue());
	auto row = [&](size_t index, bool visible) { formGrid->Show(index * 2, visible); formGrid->Show(index * 2 + 1, visible); };
	row(0, !worldMode); row(1, advanced->GetValue());
	for (size_t index : { size_t(2), size_t(3), size_t(4), size_t(5) }) row(index, !worldMode);
	chkSidecar->Show(!worldMode); chkPlaceWalls->Show(!worldMode);
	const bool imageMode = rbImageMask->GetValue();
	const bool promptImageMode = rbPromptWithImage->GetValue();
	const bool promptMode = rbTextPrompt->GetValue() || promptImageMode;
	txtImagePath->Enable(!worldMode && (imageMode || promptImageMode));
	txtLegendPath->Enable(true);
	txtPrompt->Enable(!worldMode && promptMode);
	cboPreset->Enable(!worldMode && promptMode);
	spnReferenceWeight->Enable(!worldMode && promptImageMode);
	spnElevation->Enable(!worldMode);
	chkSidecar->Enable(!worldMode);
	chkPlaceWalls->Enable(!worldMode);
	chkPlaceWalls->SetLabel(worldMode ? "Building walls are required by the world planner" : "Place walls on cave/city edges");
	btnWorldSettings->Enable(worldMode);
	chkProtectExisting->Enable(worldMode);
	btnGenerate->SetLabel(worldMode ? "Preview world..." : "Generate");
	// Loading a recipe must preserve its legend and pipeline, even for matching filenames.
	if (event.GetEventObject() && !txtLegendPath->IsEmpty()) {
		const auto data = g_gui.GetProceduralDataDirectory();
		const wxFileName current(txtLegendPath->GetValue());
		if (worldMode && current.SameAs(wxFileName(data + "default_legend.json"))) {
			txtLegendPath->SetValue(data + "world_legend.json");
		} else if (!worldMode && current.SameAs(wxFileName(data + "world_legend.json"))) {
			txtLegendPath->SetValue(data + "default_legend.json");
		}
	}
	SyncFromSelection();
	content->Layout(); content->FitInside();
}

void ProceduralDialog::OnPresetChanged(wxCommandEvent& event) {
	const GenerationPreset preset = GetSelectedPreset();
	if (preset == GenerationPreset::Mountain && spnElevation->GetValue() == 0) {
		spnElevation->SetValue(4);
	}
	if (preset == GenerationPreset::Ice) {
		chkDoodads->SetValue(true);
	}
	if (preset == GenerationPreset::Forest) {
		chkDoodads->SetValue(true);
	}
	UpdateElevationLabel();
}

GenerationPreset ProceduralDialog::GetSelectedPreset() const {
	switch (cboPreset->GetSelection()) {
		case 1:
			return GenerationPreset::Forest;
		case 2:
			return GenerationPreset::Desert;
		case 3:
			return GenerationPreset::Cave;
		case 4:
			return GenerationPreset::City;
		case 5:
			return GenerationPreset::Coast;
		case 6:
			return GenerationPreset::Mountain;
		case 7:
			return GenerationPreset::Ice;
		default:
			return GenerationPreset::Auto;
	}
}

void ProceduralDialog::SetPresetSelection(GenerationPreset preset) {
	switch (preset) {
		case GenerationPreset::Forest:
			cboPreset->SetSelection(1);
			break;
		case GenerationPreset::Desert:
			cboPreset->SetSelection(2);
			break;
		case GenerationPreset::Cave:
			cboPreset->SetSelection(3);
			break;
		case GenerationPreset::City:
			cboPreset->SetSelection(4);
			break;
		case GenerationPreset::Coast:
			cboPreset->SetSelection(5);
			break;
		case GenerationPreset::Mountain:
			cboPreset->SetSelection(6);
			break;
		case GenerationPreset::Ice:
			cboPreset->SetSelection(7);
			break;
		default:
			cboPreset->SetSelection(0);
			break;
	}
	UpdateElevationLabel();
}

GenerationSpec ProceduralDialog::BuildSpecFromDialog() const {
	GenerationSpec spec;
	spec.region.originX = spnOriginX->GetValue();
	spec.region.originY = spnOriginY->GetValue();
	spec.world = worldSettings;
	spec.world.protectExisting = chkProtectExisting->GetValue();
	spec.region.width = spnWidth->GetValue();
	spec.region.height = spnHeight->GetValue();
	spec.region.z = spnZ->GetValue();
	spec.useSelection = chkUseSelection->GetValue();
	spec.seed = static_cast<uint32_t>(spnSeed->GetValue());
	spec.preset = GetSelectedPreset();
	spec.elevation.maxLevels = spnElevation->GetValue();
	spec.doodads.enabled = chkDoodads->GetValue();
	spec.doodads.density = spnDoodadDensity->GetValue();
	spec.reference.blendWeight = spnReferenceWeight->GetValue();
	spec.useSidecar = !rbWorldPlan->GetValue() && chkSidecar->GetValue();
	spec.pipeline.borderizeAfter = chkBorderize->GetValue();
	spec.pipeline.randomizeGround = chkRandomize->GetValue();
	spec.pipeline.placeWalls = chkPlaceWalls->GetValue();
	spec.imageMask.legendPath = txtLegendPath->GetValue();
	spec.imageMask.imagePath = txtImagePath->GetValue();
	spec.textPrompt.prompt = txtPrompt->GetValue();

	if (rbWorldPlan->GetValue()) {
		spec.source = GenerationSource::WorldPlan;
	} else if (rbImageMask->GetValue()) {
		spec.source = GenerationSource::ImageMask;
	} else if (rbPromptWithImage->GetValue()) {
		spec.source = GenerationSource::PromptWithImage;
	} else {
		spec.source = GenerationSource::TextPrompt;
	}
	return spec;
}

void ProceduralDialog::ApplySpecToDialog(const GenerationSpec& spec) {
	worldSettings = spec.world;
	chkProtectExisting->SetValue(spec.world.protectExisting);
	const bool keepSelection = chkUseSelection->GetValue() && editor.hasSelection() && spec.world.natureMaskPath.empty();
	usingSelection = false;
	ShowRegion(spec.region);
	chkUseSelection->SetValue(spec.useSelection || keepSelection);
	spnSeed->SetValue(static_cast<double>(spec.seed));
	SetPresetSelection(spec.preset);
	spnElevation->SetValue(spec.elevation.maxLevels);
	chkDoodads->SetValue(spec.doodads.enabled);
	spnDoodadDensity->SetValue(spec.doodads.density);
	spnReferenceWeight->SetValue(spec.reference.blendWeight);
	chkSidecar->SetValue(spec.useSidecar);
	chkBorderize->SetValue(spec.pipeline.borderizeAfter);
	chkRandomize->SetValue(spec.pipeline.randomizeGround);
	chkPlaceWalls->SetValue(spec.pipeline.placeWalls);
	txtLegendPath->SetValue(spec.imageMask.legendPath);
	txtImagePath->SetValue(spec.imageMask.imagePath);
	txtPrompt->SetValue(spec.textPrompt.prompt);

	rbWorldPlan->SetValue(spec.source == GenerationSource::WorldPlan);
	rbImageMask->SetValue(spec.source == GenerationSource::ImageMask);
	rbTextPrompt->SetValue(spec.source == GenerationSource::TextPrompt);
	rbPromptWithImage->SetValue(spec.source == GenerationSource::PromptWithImage);
	advanced->SetValue(spec.source != GenerationSource::WorldPlan);
	{
		wxCommandEvent modeEvent;
		OnModeChanged(modeEvent);
	}
}

void ProceduralDialog::OnBrowseImage(wxCommandEvent& event) {
	wxFileDialog dlg(this, "Select mask image", "", "", "Images (*.png;*.jpg;*.jpeg;*.bmp)|*.png;*.jpg;*.jpeg;*.bmp", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() == wxID_OK) {
		txtImagePath->SetValue(dlg.GetPath());
	}
}

void ProceduralDialog::OnBrowseLegend(wxCommandEvent& event) {
	wxFileDialog dlg(this, "Select legend or PNGtoOTBM color mappings", "", "", "JSON (*.json)|*.json", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() == wxID_OK) {
		txtLegendPath->SetValue(dlg.GetPath());
	}
}

void ProceduralDialog::OnSaveRecipe(wxCommandEvent& event) {
	wxFileDialog dlg(this, "Save generation recipe", g_gui.GetProceduralDataDirectory() + wxString("recipes"), "recipe.json", "JSON (*.json)|*.json", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
	if (dlg.ShowModal() != wxID_OK) {
		return;
	}
	wxString error;
	const auto spec = BuildSpecFromDialog();
	if (!ProceduralRecipe::CheckEditorOutput(dlg.GetPath(), g_gui.GetProceduralDataDirectory(), spec, {}, {}, error) ||
		!ProceduralRecipe::Save(dlg.GetPath(), spec, error, ProceduralRecipe::PathMode::RelativeToRecipe)) {
		g_gui.PopupDialog(this, "Save failed", error, wxOK | wxICON_ERROR);
	} else {
		SelectRecipe(dlg.GetPath());
	}
}

void ProceduralDialog::OnLoadRecipe(wxCommandEvent& event) {
	wxFileDialog dlg(this, "Load generation recipe", g_gui.GetProceduralDataDirectory() + wxString("recipes"), "", "JSON (*.json)|*.json", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	if (dlg.ShowModal() != wxID_OK) {
		return;
	}
	LoadRecipe(dlg.GetPath());
}

bool ProceduralDialog::LoadRecipe(const wxString& path) {
	GenerationSpec spec;
	wxString error;
	if (!ProceduralRecipe::Load(path, spec, error)) {
		g_gui.PopupDialog(this, "Load failed", error, wxOK | wxICON_ERROR);
		return false;
	}
	ApplySpecToDialog(spec);
	SelectRecipe(path);
	return true;
}

void ProceduralDialog::SelectRecipe(const wxString& path) {
	const wxFileName chosen(path);
	size_t index = 0;
	while (index < recipeFiles.size() && !chosen.SameAs(wxFileName(recipeFiles[index]))) ++index;
	if (index == recipeFiles.size()) {
		recipeFiles.Add(path);
		const bool bundled = wxFileName::DirName(chosen.GetPath()).SameAs(wxFileName::DirName(g_gui.GetProceduralDataDirectory() + "recipes"));
		recipeChoice->Append((bundled ? "Saved - " : "External - ") + chosen.GetFullName());
	}
	activeRecipe = int(index) + 1;
	recipeChoice->SetSelection(activeRecipe);
	recipeChoice->SetToolTip(path);
	RefreshSummary();
}

void ProceduralDialog::OnGenerate(wxCommandEvent& event) {
	if (rbWorldPlan->GetValue()) {
		OnPreviewWorld(event);
		return;
	}
	const GenerationSpec spec = BuildSpecFromDialog();
	wxString error;
	if (!ProceduralHeadless::Run(editor, spec, error)) {
		if (!error.empty()) {
			g_gui.PopupDialog(this, "Generation failed", error, wxOK | wxICON_ERROR);
		}
	}
}

void ProceduralDialog::OnWorldSettings(wxCommandEvent& event) {
	wxDialog dialog(this, wxID_ANY, "World settings", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
	auto* pages = new wxNotebook(&dialog, wxID_ANY);
	wxScrolledWindow* content = nullptr;
	wxFlexGridSizer* grid = nullptr;
	auto page = [&](const wxString& title, const wxString& hint) {
		content = new wxScrolledWindow(pages, wxID_ANY);
		content->SetScrollRate(12, 12);
		auto* layout = new wxBoxSizer(wxVERTICAL);
		auto* intro = new wxStaticText(content, wxID_ANY, hint);
		intro->Wrap(FromDIP(540));
		layout->Add(intro, 0, wxALL, 12);
		grid = new wxFlexGridSizer(0, 2, 8, 8);
		grid->AddGrowableCol(1);
		layout->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);
		content->SetSizer(layout);
		pages->AddPage(content, title);
	};
	page("Terrain", "Shape the coast, mountains and rivers. PNG inputs can constrain terrain even when the master seed changes.");
	grid->Add(new wxStaticText(content, wxID_ANY, "Land shape:"), 0, wxALIGN_CENTER_VERTICAL);
	wxChoice* shape = new wxChoice(content, wxID_ANY);
	shape->Append("Continent");
	shape->Append("Archipelago");
	shape->SetSelection(worldSettings.settings.shape == WorldGen::LandShape::Archipelago ? 1 : 0);
	grid->Add(shape, 1, wxEXPAND);
	auto spin = [&](const wxString& label, int low, int high, int initial) {
		grid->Add(new wxStaticText(content, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
		auto* control = new wxSpinCtrl(content, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, low, high, initial);
		grid->Add(control, 1, wxEXPAND);
		return control;
	};
	const auto& settings = worldSettings.settings;
	auto* sea = spin("Sea level (2000-6500):", 2000, 6500, settings.seaLevel);
	auto* roughness = spin("Coast roughness %:", 0, 100, settings.coastRoughness);
	grid->Add(new wxStaticText(content, wxID_ANY, "Relief style:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* relief = new wxChoice(content, wxID_ANY);
	relief->Append("Smooth highlands");
	relief->Append("Mountain ridges and breached valleys");
	relief->SetSelection(settings.relief == WorldGen::ReliefStyle::Ridges ? 1 : 0);
	grid->Add(relief, 1, wxEXPAND);
	auto* biomeDetail = spin("Local biome variation %:", 0, 100, settings.biomeDetail);
	auto* temperature = spin("Temperature adjustment:", -5000, 5000, settings.temperatureBias);
	auto* moisture = spin("Moisture adjustment:", -5000, 5000, settings.moistureBias);
	grid->Add(new wxStaticText(content, wxID_ANY, "Maximum river width:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* riverWidth = new wxChoice(content, wxID_ANY);
	for (const char* width : { "1", "3", "5", "7" }) {
		riverWidth->Append(width);
	}
	riverWidth->SetSelection((settings.riverWidth - 1) / 2);
	grid->Add(riverWidth, 1, wxEXPAND);
	auto* rivers = spin("River sources:", 0, 64, settings.riverCount);
	auto* mountainLevels = spin("Mountain floors above surface:", 0, 4, settings.mountainLevels);

	page("Towns and roads", "Set placement and building targets. Some lots may be skipped to preserve access and terrain.");
	grid->Add(new wxStaticText(content, wxID_ANY, "Settlement layout:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* settlementLayout = new wxChoice(content, wxID_ANY);
	settlementLayout->Append("Organic village lots");
	settlementLayout->Append("City street blocks");
	settlementLayout->Append("Staggered village lots");
	settlementLayout->SetSelection(worldSettings.settings.staggeredLots ? 2 : worldSettings.settings.settlementLayout == WorldGen::SettlementLayout::Blocks ? 1 : 0);
	grid->Add(settlementLayout, 1, wxEXPAND);
	auto* towns = spin("Settlements:", 0, 32, settings.settlementCount);
	grid->Add(new wxStaticText(content, wxID_ANY, "Authored settlement centers:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* fixedCenters = new wxCheckBox(content, wxID_ANY, "Keep recipe anchors (uncheck for automatic sites)");
	fixedCenters->SetValue(!settings.settlementAnchors.empty());
	fixedCenters->Enable(!settings.settlementAnchors.empty());
	grid->Add(fixedCenters, 0, wxEXPAND);
	towns->Enable(settings.settlementAnchors.empty());
	fixedCenters->Bind(wxEVT_CHECKBOX, [=](wxCommandEvent&) { towns->Enable(!fixedCenters->GetValue()); if (fixedCenters->GetValue()) towns->SetValue(int(settings.settlementAnchors.size())); });
	grid->Add(new wxStaticText(content, wxID_ANY, "Settlement habitats:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* diverseSettlements = new wxCheckBox(content, wxID_ANY, "Prefer different biomes");
	diverseSettlements->SetValue(settings.diverseSettlements);
	grid->Add(diverseSettlements, 0, wxEXPAND);
	auto* buildings = spin("Buildings per settlement:", 0, 64, settings.buildingsPerSettlement);
	auto* floors = spin("Building floors:", 1, 4, settings.buildingLevels);
	grid->Add(new wxStaticText(content,wxID_ANY,"Mountain roads:"),0,wxALIGN_CENTER_VERTICAL);
	auto* passes=new wxCheckBox(content,wxID_ANY,"Allow costly passes through ridges");
	passes->SetValue(settings.mountainPasses);grid->Add(passes,0,wxEXPAND);
    grid->Add(new wxStaticText(content,wxID_ANY,"Building sites:"),0,wxALIGN_CENTER_VERTICAL);
    auto* terrainLots=new wxCheckBox(content,wxID_ANY,"Prefer flat dry sites");terrainLots->SetValue(settings.terrainAwareLots);grid->Add(terrainLots,0,wxEXPAND);
	auto* streetVariation = spin("Street irregularity %:", 0, 60, settings.streetVariation);
	auto* road = spin("Road width:", 1, 4, settings.roadWidth);
	auto* span = spin("Island bridge span (0 = off):", 0, 64, settings.maxBridgeSpan);
	span->SetName("Island bridge span");
	span->SetToolTip("Maximum water tiles per footbridge. Connect isolated towns and outdoor stairs where a straight span fits.");

	page("Caves and travel", "Choose underground levels and travel links. Physical stairs need compatible directional items.");
	grid->Add(new wxStaticText(content, wxID_ANY, "Vertical travel:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* physicalStairs = new wxCheckBox(content, wxID_ANY, "Physical directional stairs");
	physicalStairs->SetValue(settings.physicalStairs); grid->Add(physicalStairs, 0, wxEXPAND);
	auto* depth = spin("Cave floors below surface:", 0, 8, settings.caveDepth);
	auto* caveEntrances = spin("Surface cave entrances:", 1, 16, settings.caveEntrances);
	caveEntrances->Enable(settings.caveDepth > 0);
	depth->Bind(wxEVT_SPINCTRL, [=](wxSpinEvent&) { caveEntrances->Enable(depth->GetValue() > 0); });
	depth->Bind(wxEVT_TEXT, [=](wxCommandEvent& event) { caveEntrances->Enable(depth->GetValue() > 0); event.Skip(); });
	auto* chambers = spin("Additional cave chambers:",0,64,settings.caveChambers);
	grid->Add(new wxStaticText(content,wxID_ANY,"First cave entrance:"),0,wxALIGN_CENTER_VERTICAL);
	auto* wildEntry=new wxCheckBox(content,wxID_ANY,"Prefer wilderness outside towns");
	wildEntry->SetValue(settings.wildernessCaveEntry);grid->Add(wildEntry,0,wxEXPAND);
	auto* fill = spin("Cave initial rock density %:", 20, 65, settings.caveFill);
	auto* travel = spin("Travel teleport server ID (0 = auto):", 0, 65535, worldSettings.connectionItemId);
	travel->Enable(!settings.physicalStairs);
	physicalStairs->Bind(wxEVT_CHECKBOX,[=](wxCommandEvent&) { travel->Enable(!physicalStairs->GetValue()); });

	page("PNG and materials", "Match catalog and brushes to the loaded client. For local nature, use the original world and paint white only where ground and objects may be replaced.");
	grid->Add(new wxStaticText(content, wxID_ANY, "Building wall brush:"), 0, wxALIGN_CENTER_VERTICAL);
	auto* wall = new wxTextCtrl(content, wxID_ANY, worldSettings.wallBrushName);
	grid->Add(wall, 1, wxEXPAND);
	grid->Add(new wxStaticText(content, wxID_ANY, "Construction catalog (blank = default):"), 0, wxALIGN_CENTER_VERTICAL);
	// A single-line edit scrolls back to its directory prefix on Windows.
	// Keep its full, editable value and show the filename independently.
	auto fileField = [content](wxTextCtrl* field) {
		auto* stack = new wxBoxSizer(wxVERTICAL);
		auto* name = new wxStaticText(content, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
			wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
		name->SetMinSize(wxSize(1, name->GetCharHeight() + 3));
		name->SetName("Filename");
		auto update = [field, name]() {
			const auto value = field->GetValue();
			name->SetLabelText(value.empty() ? wxString("No file selected") : wxFileName(value).GetFullName());
			field->SetToolTip(value);
			name->SetToolTip(value);
		};
		update();
		field->Bind(wxEVT_TEXT, [update](wxCommandEvent& event) { update(); event.Skip(); });
		stack->Add(field, 0, wxEXPAND);
		stack->Add(name, 0, wxEXPAND | wxTOP, 1);
		return stack;
	};
	auto* catalogRow = new wxBoxSizer(wxHORIZONTAL);
	auto* catalog = new wxTextCtrl(content, wxID_ANY, worldSettings.catalogPath);
	catalog->SetName("Construction catalog");
	auto* browseCatalog = new wxButton(content, wxID_ANY, "Browse...");
	catalogRow->Add(fileField(catalog), 1, wxRIGHT, 4);
	catalogRow->Add(browseCatalog, 0);
	grid->Add(catalogRow, 1, wxEXPAND);
	browseCatalog->Bind(wxEVT_BUTTON, [content, catalog](wxCommandEvent&) {
		wxFileDialog picker(content, "Choose construction catalog", "", "", "JSON (*.json)|*.json", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		if (picker.ShowModal() == wxID_OK) {
			catalog->SetValue(picker.GetPath());
			catalog->SetInsertionPointEnd();
		}
	});
	auto assetPath = [&](const wxString& label, const wxString& initial, const wxString& filter) {
		grid->Add(new wxStaticText(content, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
		auto* row = new wxBoxSizer(wxHORIZONTAL);
		auto* path = new wxTextCtrl(content, wxID_ANY, initial);
		path->SetName(label);
		auto* browse = new wxButton(content, wxID_ANY, "Browse...");
		row->Add(fileField(path), 1, wxRIGHT, 4);
		row->Add(browse, 0);
		grid->Add(row, 1, wxEXPAND);
		browse->Bind(wxEVT_BUTTON, [content, path, label, filter](wxCommandEvent&) {
			wxFileDialog picker(content, label, "", "", filter, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
			if (picker.ShowModal() == wxID_OK) {
				path->SetValue(picker.GetPath());
				path->SetInsertionPointEnd();
			}
		});
		return path;
	};
	auto* heightmap = assetPath("Heightmap PNG (optional grayscale):", worldSettings.heightmapPath, "PNG (*.png)|*.png");
	auto* biomeHints = assetPath("Biome hints PNG (optional palette):", worldSettings.biomeHintsPath, "PNG (*.png)|*.png");
	auto* landMask = assetPath("Land mask PNG (black ocean / white land):", worldSettings.landMaskPath, "PNG (*.png)|*.png");
	auto* natureMask = assetPath("Local nature mask PNG (white = replace):",worldSettings.natureMaskPath,"PNG (*.png)|*.png");
	auto* natureFloor = spin("Nature mask floor offset (surface = 0):",-4,8,worldSettings.natureFloor);
	auto* objects = assetPath("Biome object profile (optional):", worldSettings.objectProfilePath, "JSON (*.json)|*.json");

	page("Seeds", "Leave a field blank to follow the master seed. Enter a number from 0 to 4294967295 to keep that input fixed when trying new worlds.");
	auto seedInput = [&](const wxString& label, const std::optional<uint32_t>& value) {
		grid->Add(new wxStaticText(content, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
		auto* control = new wxTextCtrl(content, wxID_ANY, value ? wxString::Format("%u", *value) : wxString());
		control->SetHint("Blank = master seed");
		grid->Add(control, 1, wxEXPAND);
		return control;
	};
	auto* caveSeed = seedInput("Cave seed (optional):", settings.caveSeed);
	auto* objectSeed = seedInput("Object / furniture seed (optional):", worldSettings.objectSeed);
	caveSeed->SetName("Cave seed");
	objectSeed->SetName("Object seed");
	auto* follow = new wxButton(content, wxID_ANY, "Use master seed for both");
	content->GetSizer()->Add(follow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);
	follow->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { caveSeed->Clear(); objectSeed->Clear(); });
	auto* issue = new wxStaticText(content, wxID_ANY, "");
	content->GetSizer()->Add(issue, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);
	auto* outer = new wxBoxSizer(wxVERTICAL);
	outer->Add(pages, 1, wxEXPAND | wxALL, 8);
	outer->Add(dialog.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 12);
	dialog.SetSizer(outer);
	dialog.SetMinSize(DialogSize(this, FromDIP(540), FromDIP(390)));
	dialog.SetSize(DialogSize(this, FromDIP(700), FromDIP(580)));
	dialog.CentreOnParent();
	GenerationWorld candidate = worldSettings;
	dialog.Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		auto readSeed = [&](wxTextCtrl* field, std::optional<uint32_t>& value) {
			const auto text = field->GetValue();
			if (text.empty()) { value.reset(); return true; }
			unsigned long long number;
			if (text.find_first_not_of("0123456789") != wxString::npos || !text.ToULongLong(&number) || number > UINT32_MAX) {
				pages->SetSelection(pages->FindPage(content));
				issue->SetLabel("Invalid seed. Enter 0 to 4294967295 or leave this field blank.");
				content->Layout();
				field->SetFocus();
				field->SelectAll();
				return false;
			}
			value = uint32_t(number);
			return true;
		};
		if (readSeed(caveSeed, candidate.settings.caveSeed) && readSeed(objectSeed, candidate.objectSeed)) {
			dialog.EndModal(wxID_OK);
		}
	}, wxID_OK);
	if (dialog.ShowModal() != wxID_OK) return;
	candidate.settings.staggeredLots = settlementLayout->GetSelection() == 2;
	candidate.settings.settlementLayout = settlementLayout->GetSelection() == 1 ? WorldGen::SettlementLayout::Blocks : WorldGen::SettlementLayout::Organic;
	candidate.settings.shape = shape->GetSelection() == 1 ? WorldGen::LandShape::Archipelago : WorldGen::LandShape::Continent;
	candidate.settings.seaLevel = sea->GetValue();
	candidate.settings.coastRoughness = roughness->GetValue();
	candidate.settings.relief = relief->GetSelection() == 1 ? WorldGen::ReliefStyle::Ridges : WorldGen::ReliefStyle::Smooth;
	candidate.settings.biomeDetail = biomeDetail->GetValue();
	candidate.settings.temperatureBias = temperature->GetValue();
	candidate.settings.moistureBias = moisture->GetValue();
	candidate.settings.riverWidth = 1 + 2 * riverWidth->GetSelection();
	candidate.settings.riverCount = rivers->GetValue();
	candidate.settings.settlementCount = towns->GetValue();
	if (!fixedCenters->GetValue()) candidate.settings.settlementAnchors.clear();
	candidate.settings.diverseSettlements = diverseSettlements->GetValue();
	candidate.settings.buildingsPerSettlement = buildings->GetValue();
	candidate.settings.buildingLevels = floors->GetValue();
	candidate.settings.mountainLevels = mountainLevels->GetValue();
	candidate.settings.streetVariation = streetVariation->GetValue();
	candidate.settings.mountainPasses = passes->GetValue();
    candidate.settings.terrainAwareLots=terrainLots->GetValue();
	candidate.settings.physicalStairs = physicalStairs->GetValue();
	candidate.settings.caveDepth = depth->GetValue();
	candidate.settings.caveEntrances = caveEntrances->GetValue();
	candidate.settings.caveChambers = chambers->GetValue();
	candidate.settings.wildernessCaveEntry = wildEntry->GetValue();
	candidate.settings.caveFill = fill->GetValue();
	candidate.settings.roadWidth = road->GetValue();
	candidate.settings.maxBridgeSpan = span->GetValue();
	candidate.connectionItemId = travel->GetValue();
	candidate.wallBrushName = wall->GetValue();
	candidate.catalogPath = catalog->GetValue();
	candidate.heightmapPath = heightmap->GetValue();
	candidate.biomeHintsPath = biomeHints->GetValue();
	candidate.landMaskPath = landMask->GetValue();
	candidate.natureMaskPath = natureMask->GetValue();
	candidate.natureFloor = natureFloor->GetValue();
	candidate.natureMask.clear();
	candidate.objectProfilePath = objects->GetValue();
	if (!worldSettings.natureMaskPath.empty() && candidate.natureMaskPath.empty())
		chkProtectExisting->SetValue(true);
	worldSettings = std::move(candidate);
	SyncFromSelection();
}

void ProceduralDialog::OnPreviewWorld(wxCommandEvent& event) {
	GenerationSpec resolved;
	WorldGen::Plan plan;
	wxString error;
	bool planned = false;
	{
		wxProgressDialog progress("Planning world", "Preparing geography", 100, this, wxPD_APP_MODAL | wxPD_CAN_ABORT | wxPD_AUTO_HIDE | wxPD_ELAPSED_TIME);
		planned = WorldEditor::BuildPlan(editor, BuildSpecFromDialog(), resolved, plan, error, DialogProgress(progress));
	}
	if (!planned) {
		if (error != "World generation cancelled.") {
			g_gui.PopupDialog(this, "World preview failed", error, wxOK | wxICON_ERROR);
		}
		return;
	}
	wxDialog preview(this, wxID_ANY, "World preview", wxDefaultPosition, DialogSize(this, FromDIP(810), FromDIP(870)), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
	preview.SetMinSize(DialogSize(this, FromDIP(630), FromDIP(530)));
	wxBoxSizer* layout = new wxBoxSizer(wxVERTICAL);
	wxBoxSizer* controls = new wxBoxSizer(wxHORIZONTAL);
	auto* floors = new wxChoice(&preview, wxID_ANY);
	for (const auto& layer : plan.layers) {
		floors->Append(wxString::Format("Floor z=%d%s", resolved.region.z + layer.offsetZ, layer.offsetZ == 0 ? " (surface)" : ""));
	}
	floors->SetSelection(0);
	if (!resolved.world.natureMask.empty()) {
		for (size_t i = 0; i < plan.layers.size(); ++i)
			if (plan.layers[i].offsetZ == resolved.world.natureFloor) floors->SetSelection(int(i));
	}
	auto* views = new wxChoice(&preview, wxID_ANY);
	for (const auto* label : { "Terrain", "Elevation", "Moisture", "Temperature", "Construction roles", "Path distance (32 tiles)" }) {
		views->Append(label);
	}
	views->SetSelection(0);
	controls->Add(floors, 1, wxRIGHT, 8);
	controls->Add(views, 1, wxRIGHT, 8);
	auto* zoom = new wxChoice(&preview, wxID_ANY);
	for (const auto* label : { "Fit", "100%", "200%", "400%" }) {
		zoom->Append(label);
	}
	zoom->SetSelection(0);
	auto* town = new wxChoice(&preview, wxID_ANY);
	auto listTowns = [&]() {
		town->Clear();
		town->Append("Map overview");
		for (const auto& site : plan.settlements) {
			town->Append(wxString::Format("Town %u (%d, %d)", town->GetCount(), resolved.region.originX + site.center.x, resolved.region.originY + site.center.y));
		}
		town->SetSelection(0);
		town->Enable(!plan.settlements.empty());
	};
	listTowns();
	town->SetToolTip("Zoom to a town. Applying generates all floors and opens the editor at the town on the surface.");
	controls->Add(town, 1, wxRIGHT, 8);
	controls->Add(zoom, 0);
	layout->Add(controls, 0, wxEXPAND | wxALL, 8);
	auto* seedRow = new wxBoxSizer(wxHORIZONTAL);
	seedRow->Add(new wxStaticText(&preview, wxID_ANY, "Try seed:"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	auto* seed = new wxSpinCtrlDouble(&preview, wxID_ANY, std::to_string(plan.settings.seed), wxDefaultPosition, wxSize(150, -1), wxSP_ARROW_KEYS, 0, 4294967295.0, plan.settings.seed, 1);
	seed->SetDigits(0);
	seed->SetName("Preview seed input");
	town->SetName("Jump to town");
	floors->SetName("Preview floor");
	views->SetName("Preview layer");
	zoom->SetName("Preview zoom");
	seedRow->Add(seed, 1, wxRIGHT, 6);
	auto* previousSeed = new wxButton(&preview, wxID_ANY, "Previous seed");
	auto* nextSeed = new wxButton(&preview, wxID_ANY, "Next seed");
	auto* rebuild = new wxButton(&preview, wxID_ANY, "Preview seed");
	seedRow->Add(previousSeed, 0, wxRIGHT, 6);
	seedRow->Add(nextSeed, 0, wxRIGHT, 6);
	seedRow->Add(rebuild, 0);
	layout->Add(seedRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    auto* paintRow=new wxBoxSizer(wxHORIZONTAL);
    auto* paintMode=new wxChoice(&preview,wxID_ANY);
    for(const auto* label:{"Inspect", "Paint nature replacement", "Paint preservation"})paintMode->Append(label);
    paintMode->SetSelection(0);paintRow->Add(paintMode,1,wxRIGHT,6);
    paintRow->Add(new wxStaticText(&preview,wxID_ANY,"Radius:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,4);
    auto* paintRadius=new wxSpinCtrl(&preview,wxID_ANY,"6",wxDefaultPosition,wxSize(65,-1),wxSP_ARROW_KEYS,1,32,6);
    paintRow->Add(paintRadius,0,wxRIGHT,6);
    auto* saveMask=new wxButton(&preview,wxID_ANY,"Save mask + recipe...");paintRow->Add(saveMask,0);
    layout->Add(paintRow,0,wxEXPAND|wxLEFT|wxRIGHT|wxBOTTOM,8);
    paintMode->SetToolTip("Paint on the existing world plan. First stroke starts a black preservation mask on this floor. Only nature is replaced; buildings and travel stay protected. Save to reuse the selection.");
	WorldGen::Point lastPaint{-1,-1};
	auto* scope = new wxStaticText(&preview, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
	scope->SetFont(scope->GetFont().Bold());
	scope->SetMinSize(wxSize(1, scope->GetCharHeight() + 4));
	auto* scopeRow = new wxBoxSizer(wxHORIZONTAL);
	scopeRow->Add(scope, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
	auto* localWrite = new wxCheckBox(&preview, wxID_ANY, "Allow local replacement");
	localWrite->SetValue(!resolved.world.protectExisting);
	localWrite->SetToolTip("Allow replacing only the highlighted nature. You will still review the target before applying.");
	localWrite->Show(!resolved.world.natureMask.empty());
	scopeRow->Add(localWrite, 0, wxALIGN_CENTER_VERTICAL);
	layout->Add(scopeRow, 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	auto* canvas = new wxScrolledWindow(&preview, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL | wxVSCROLL | wxFULL_REPAINT_ON_RESIZE);
	canvas->SetMinSize(wxSize(120, 100));
	canvas->SetScrollRate(16, 16);
	canvas->SetBackgroundStyle(wxBG_STYLE_PAINT);
	canvas->SetToolTip("Choose a zoom level to inspect buildings; use the scroll bars to explore the plan.");
	layout->Add(canvas, 1, wxEXPAND | wxALL, 8);
	auto* inspection = new wxStaticText(&preview, wxID_ANY, "Point at a tile to inspect its coordinates, terrain and climate.", wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | wxST_ELLIPSIZE_END);
	inspection->SetToolTip("Elevation, moisture and temperature are normalized to 0..10000.");
	layout->Add(inspection, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
	auto* description = new wxTextCtrl(&preview, wxID_ANY, "", wxDefaultPosition, wxSize(-1, 95), wxTE_MULTILINE | wxTE_READONLY);
	layout->Add(description, 0, wxEXPAND | wxLEFT | wxRIGHT, 8);
	wxBoxSizer* buttons = new wxBoxSizer(wxHORIZONTAL);
	auto* apply = new wxButton(&preview, wxID_ANY, "Apply displayed world");
	buttons->Add(apply, 0, wxRIGHT, 8);
	auto* exportPlan = new wxButton(&preview, wxID_ANY, "Export plan / editable PNGs...");
	buttons->Add(exportPlan, 0, wxRIGHT, 8);
	buttons->Add(new wxButton(&preview, wxID_CANCEL, "Close"));
	layout->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 8);
	preview.SetSizer(layout);
	wxBitmap rendered;
	wxString cachedDescription;
	size_t completeTiles = 0, tiles = 0;
	auto enteredSeed = [&]() -> std::optional<uint32_t> {
		const auto text = seed->GetTextValue();
		unsigned long long number;
		if (text.empty() || text.find_first_not_of("0123456789") != wxString::npos ||
			!text.ToULongLong(&number) || number > UINT32_MAX) return std::nullopt;
		return uint32_t(number);
	};
	auto refreshActions = [&]() {
		const auto input = enteredSeed();
		const bool current = input && *input == plan.settings.seed;
		const bool local = !resolved.world.natureMask.empty();
		const bool fits = tiles && tiles <= WorldEditor::DefaultTileBudget;
		const bool locked = local && resolved.world.protectExisting;
		const bool visible = current && rendered.IsOk();
		apply->Enable(visible && fits && !locked);
		exportPlan->Enable(visible);
		saveMask->Enable(visible && local);
		paintMode->Enable(visible);
		paintRadius->Enable(visible && paintMode->GetSelection() != 0);
		seed->Enable(!local);
		previousSeed->Enable(!local && current);
		nextSeed->Enable(!local && current);
		rebuild->Enable(!local && input.has_value() && !current);
		wxString status = wxString::Format("Seed %u    |    ", plan.settings.seed);
		if (!input) status += "Enter a whole number between 0 and 4294967295.";
		else if (!current) status += wxString::Format("Preview seed %u before applying or exporting.", *input);
		else if (!rendered.IsOk()) status += "No preview image. Try another floor or a smaller region.";
		else if (!tiles) status += "No natural tiles selected. Paint on eligible land.";
		else if (!fits) status += "Tile limit exceeded. Reduce dimensions or floors, or export the plan.";
		else if (locked) status += wxString::Format("Protected    |    %u natural tiles on z=%d", unsigned(tiles), resolved.region.z + resolved.world.natureFloor);
		else if (local) status += wxString::Format("Replace nature on z=%d    |    %u tiles    |    Dimmed tiles stay intact",
			resolved.region.z + resolved.world.natureFloor, unsigned(tiles));
		else status += wxString::Format("%u tiles across %u floors    |    %s", unsigned(tiles), unsigned(plan.layers.size()),
			resolved.world.protectExisting ? "Existing tiles protected" : "Existing tiles may be replaced");
		scope->SetLabelText(status);
		scope->SetToolTip(status);
		apply->SetLabel(local ? "Apply local nature" : "Apply displayed world");
		if (localWrite->IsShown() != local) {
			localWrite->Show(local);
			preview.Layout();
		}
		apply->SetToolTip(apply->IsEnabled() ? wxString("Apply in one undo operation.") : status);
	};
	auto updateDescription = [&]() {
		if (cachedDescription.empty()) cachedDescription = WorldEditor::Describe(plan, &completeTiles);
		tiles = resolved.world.natureMask.empty() ? completeTiles : WorldEditor::ApplicationTileCount(resolved, plan);
		if (description->GetValue() != cachedDescription) description->ChangeValue(cachedDescription);
		refreshActions();
	};
	seed->Bind(wxEVT_TEXT, [&](wxCommandEvent& event) { refreshActions(); event.Skip(); });
	seed->Bind(wxEVT_SPINCTRLDOUBLE, [&](wxSpinDoubleEvent& event) { refreshActions(); event.Skip(); });
	paintMode->SetName("Nature brush");
	canvas->SetName("World plan canvas");
	paintMode->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { refreshActions(); });
	localWrite->Bind(wxEVT_CHECKBOX, [&](wxCommandEvent&) {
		if (!resolved.world.natureMask.empty()) resolved.world.protectExisting = !localWrite->GetValue();
		refreshActions();
	});
	int renderedFloor = -1, renderedView = -1;
	double previewScale = 1.0;
	wxPoint margin(0, 0);
	auto canvasPoint = [&](const wxMouseEvent& event) {
		const auto pixel = canvas->CalcUnscrolledPosition(event.GetPosition()) - margin;
		return WorldGen::Point { int(std::floor(pixel.x / previewScale)), int(std::floor(pixel.y / previewScale)) };
	};
	auto redraw = [&]() {
		const int index = floors->GetSelection();
		if (index < 0) {
			return;
		}
		const int view = views->GetSelection();
		if (!rendered.IsOk() || renderedFloor != index || renderedView != view) {
			inspection->SetLabelText("Point at a building to inspect its role, floor and furniture anchors.");
			const wxImage image = WorldEditor::Render(plan, plan.layers[index].offsetZ, static_cast<WorldEditor::PreviewLayer>(view), &resolved);
			rendered = image.IsOk() ? wxBitmap(image) : wxNullBitmap;
			renderedFloor = index;
			renderedView = view;
			refreshActions();
		}
		if (!rendered.IsOk()) {
			canvas->Refresh(false);
			inspection->SetLabel("Could not allocate the preview image. Reduce the region or floor count.");
			return;
		}
		const wxSize area = canvas->GetClientSize();
		previewScale = zoom->GetSelection() == 0 ? std::min(std::max(1, area.x) / double(rendered.GetWidth()), std::max(1, area.y) / double(rendered.GetHeight())) : double(1 << (zoom->GetSelection() - 1));
		const wxSize scaled(std::max(1, int(rendered.GetWidth() * previewScale)), std::max(1, int(rendered.GetHeight() * previewScale)));
		canvas->SetVirtualSize(scaled);
		const auto client = canvas->GetClientSize();
		margin = wxPoint(std::max(0, (client.x - scaled.x) / 2), std::max(0, (client.y - scaled.y) / 2));
		if (zoom->GetSelection() == 0) {
			canvas->Scroll(0, 0);
		}
		canvas->Refresh(false);
	};
	canvas->Bind(wxEVT_PAINT, [&](wxPaintEvent&) {
		wxPaintDC dc(canvas);
		dc.SetBackground(wxBrush(canvas->GetBackgroundColour()));
		dc.Clear();
		canvas->PrepareDC(dc);
		// Scale at drawing time: even 4096-square plans avoid a 16384-square bitmap.
		const auto origin = dc.GetDeviceOrigin() + margin;
		dc.SetDeviceOrigin(origin.x, origin.y);
		dc.SetUserScale(previewScale, previewScale);
		if (rendered.IsOk()) {
			dc.DrawBitmap(rendered, 0, 0, true);
		}
	});
    auto paintAt=[&](wxMouseEvent& event) {
        if (!paintMode->IsEnabled() || paintMode->GetSelection() == 0 || floors->GetSelection() < 0 || enteredSeed() != plan.settings.seed) return;
        const auto point = canvasPoint(event);
        if(!plan.Contains(point)){lastPaint={-1,-1};return;}
        const int floor=plan.layers[floors->GetSelection()].offsetZ;
        if(!resolved.world.natureMask.empty() && resolved.world.natureFloor!=floor){inspection->SetLabel("The current mask belongs to another floor. Return to that floor or close and load a different local recipe.");return;}
        if(resolved.world.natureMask.empty())resolved.world.natureMask.assign(size_t(plan.settings.width)*plan.settings.height,0);
        resolved.world.natureFloor=floor;
        resolved.world.natureMaskPath.clear(); // In-memory preview snapshot; save writes a portable mask reference.
        WorldGen::PaintNatureMask(resolved.world.natureMask,plan.settings.width,plan.settings.height,lastPaint.x<0?point:lastPaint,point,paintRadius->GetValue(),paintMode->GetSelection()==1);
        lastPaint=point;rendered=wxNullBitmap;updateDescription();redraw();
    };
    canvas->Bind(wxEVT_LEFT_DOWN,[&](wxMouseEvent& event){lastPaint={-1,-1};paintAt(event);if(paintMode->GetSelection()!=0 && !canvas->HasCapture())canvas->CaptureMouse();event.Skip();});
    canvas->Bind(wxEVT_LEFT_UP,[&](wxMouseEvent& event){lastPaint={-1,-1};if(canvas->HasCapture())canvas->ReleaseMouse();event.Skip();});
    canvas->Bind(wxEVT_MOUSE_CAPTURE_LOST,[&](wxMouseCaptureLostEvent&){lastPaint={-1,-1};});
	const auto dataDirectory = g_gui.GetProceduralDataDirectory();
	auto protectsInputs = [&](const wxString& output) {
		if (ProceduralRecipe::CheckEditorOutput(output, dataDirectory, resolved,
				activeRecipe ? recipeFiles[activeRecipe - 1] : wxString(), worldSettings.natureMaskPath, error)) return true;
		g_gui.PopupDialog(&preview, "Choose another export name", error, wxOK | wxICON_ERROR);
		return false;
	};
    saveMask->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){
        if (!rendered.IsOk() || enteredSeed() != plan.settings.seed || resolved.world.natureMask.empty()) return;
        wxFileDialog picker(&preview,"Save local nature recipe","","local-nature.json","JSON recipe (*.json)|*.json",wxFD_SAVE|wxFD_OVERWRITE_PROMPT);
        if(picker.ShowModal()!=wxID_OK)return;
        wxFileName prefix(picker.GetPath());prefix.ClearExt();
        const auto maskPath=prefix.GetFullPath()+"_nature.png";
        if (!protectsInputs(picker.GetPath()) || !protectsInputs(maskPath)) return;
        if(wxFileExists(maskPath) && g_gui.PopupDialog(&preview,"Replace mask?","Replace the companion nature mask PNG?",wxYES_NO|wxNO_DEFAULT|wxICON_QUESTION)!=wxID_YES)return;
        if (!ProceduralRecipe::SaveLocalNature(picker.GetPath(), maskPath, resolved, plan, error)) {
            g_gui.PopupDialog(&preview, "Export failed", error, wxOK | wxICON_ERROR);
            return;
        }
        inspection->SetLabel("Saved local nature recipe and PNG. Reuse them with this complete existing world.");
    });
	canvas->Bind(wxEVT_MOTION, [&](wxMouseEvent& event) {
        if (event.LeftIsDown() && canvas->HasCapture()) paintAt(event);
        else lastPaint = {-1, -1};
		const auto point = canvasPoint(event);
		const int index = floors->GetSelection();
		if (index >= 0 && plan.Contains(point)) {
			const auto& layer = plan.layers[index];
			const auto& cell = layer.cells[plan.Index(point)];
			if (cell.terrain == WorldGen::Terrain::BuildingFloor) {
				for (const auto& building : plan.buildings) {
					if (point.x < building.origin.x || point.x >= building.origin.x + building.width ||
						point.y < building.origin.y || point.y >= building.origin.y + building.height) continue;
					const auto& blueprint = plan.catalog[building.blueprint];
					const int level = -layer.offsetZ;
					const auto anchors = std::count_if(blueprint.objects.begin(), blueprint.objects.end(),
						[level](const auto& object) { return object.floor == level; });
					const wxString detail = level == building.levels ? wxString("Roof") :
						wxString::Format("Floor %d/%d  |  %u furniture anchors", level + 1, building.levels, unsigned(anchors));
					inspection->SetLabelText(wxString::Format("(%d, %d, %d)  Town %d  |  %s  |  %s  |  %s",
						resolved.region.originX + point.x, resolved.region.originY + point.y, resolved.region.z + layer.offsetZ,
						building.settlement + 1, wxString::FromUTF8(blueprint.id),
						wxString::FromUTF8(WorldGen::BlueprintRole(blueprint)), detail));
					event.Skip();
					return;
				}
			}
			inspection->SetLabel(wxString::Format("(%d, %d, %d)  %s  |  elevation %u  moisture %u  temperature %u", resolved.region.originX + point.x, resolved.region.originY + point.y, resolved.region.z + layer.offsetZ, wxString::FromUTF8(WorldGen::TerrainName(cell.terrain)), unsigned(cell.elevation), unsigned(cell.moisture), unsigned(cell.temperature)));
		}
		event.Skip();
	});
	auto regenerate = [&](uint32_t requestedSeed) {
        if(!resolved.world.natureMask.empty()){seed->SetValue(double(plan.settings.seed));inspection->SetLabel("Local nature editing requires the same world plan. Close this preview to generate a different geography seed.");return;}
		GenerationSpec candidate = resolved, candidateResolved;
		candidate.seed = requestedSeed;
		WorldGen::Plan candidatePlan;
		bool generated = false;
		{
			wxProgressDialog progress("Planning world", "Preparing geography", 100, &preview, wxPD_APP_MODAL | wxPD_CAN_ABORT | wxPD_AUTO_HIDE | wxPD_ELAPSED_TIME);
			generated = WorldEditor::BuildPlan(editor, candidate, candidateResolved, candidatePlan, error, DialogProgress(progress));
		}
		if (!generated) {
			seed->SetValue(double(plan.settings.seed));
			refreshActions();
			if (error != "World generation cancelled.") {
				g_gui.PopupDialog(&preview, "World preview failed", error, wxOK | wxICON_ERROR);
			}
			return;
		}
		const int selected = floors->GetSelection();
		const int oldFloor = selected >= 0 ? plan.layers[selected].offsetZ : 0;
		plan = std::move(candidatePlan);
        cachedDescription.clear();
		resolved = std::move(candidateResolved);
		rendered = wxNullBitmap;
		floors->Clear();
		int selectedFloor = 0;
		for (const auto& layer : plan.layers) {
			if (layer.offsetZ == oldFloor) {
				selectedFloor = int(floors->GetCount());
			}
			floors->Append(wxString::Format("Floor z=%d%s", resolved.region.z + layer.offsetZ, layer.offsetZ == 0 ? " (surface)" : ""));
		}
		floors->SetSelection(selectedFloor);
		listTowns();
		zoom->SetSelection(0);
		seed->SetValue(double(plan.settings.seed));
		spnSeed->SetValue(double(plan.settings.seed));
		updateDescription();
		redraw();
	};
	previousSeed->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { regenerate(plan.settings.seed - uint32_t(1)); });
	nextSeed->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { regenerate(plan.settings.seed + uint32_t(1)); });
	rebuild->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		if (auto requested = enteredSeed()) regenerate(*requested);
	});
	town->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) {
		const int index = town->GetSelection() - 1;
		inspection->SetLabelText("Point at a building to inspect its role, floor and furniture anchors.");
		zoom->SetSelection(index < 0 ? 0 : 3);
		redraw();
		if (index < 0) return;
		const auto center = plan.settlements[index].center;
		const auto area = canvas->GetClientSize();
		canvas->Scroll(std::max(0, int(center.x * previewScale) - area.x / 2) / 16,
			std::max(0, int(center.y * previewScale) - area.y / 2) / 16);
	});
	canvas->Bind(wxEVT_SIZE, [&](wxSizeEvent& event) {redraw();event.Skip(); });
	zoom->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { if (zoom->GetSelection() == 0) town->SetSelection(0); redraw(); });
	floors->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { redraw(); });
	views->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { redraw(); });
	exportPlan->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		if (!rendered.IsOk() || enteredSeed() != plan.settings.seed) return;
		wxFileDialog picker(&preview, "Export plan diagnostics", "", "world-plan.json", "JSON manifest (*.json)|*.json", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
		if (picker.ShowModal() != wxID_OK) {
			return;
		}
		wxFileName prefix(picker.GetPath());
		prefix.ClearExt();
		const auto base = prefix.GetFullPath();
		const char* names[] = { "terrain", "elevation", "moisture", "temperature", "roles", "path-distance" };
		wxArrayString outputs;
		outputs.Add(base + "_editable-recipe.json");
		outputs.Add(base + "_nature.png");
		if (resolved.world.natureMask.empty()) {
			for (const auto* suffix : { "_heightmap.png", "_biomes.png", "_land.png" }) outputs.Add(base + suffix);
		}
		for (const auto& layer : plan.layers) {
			outputs.Add(base + wxString::Format("_z%d.ppm", layer.offsetZ));
			for (const auto* name : names) outputs.Add(base + wxString::Format("_z%d_%s.png", layer.offsetZ, wxString::FromUTF8(name)));
		}
		const auto manifest = base + ".json";
		outputs.Add(manifest);
		size_t existing = 0;
		wxString example;
		for (const auto& output : outputs) {
			if (wxFileExists(output)) {
				if (!protectsInputs(output)) return;
				if (output == manifest && wxFileName(output).SameAs(picker.GetPath())) continue;
				if (!existing) example = wxFileName(output).GetFullName();
				++existing;
			}
		}
		if (existing && g_gui.PopupDialog(&preview, "Replace companion files?",
			wxString::Format("This export will replace %u companion file(s), including %s.\nChoose a new name to keep them. Continue?", unsigned(existing), example),
			wxYES_NO | wxNO_DEFAULT | wxICON_WARNING) != wxID_YES) return;
		std::string exportError;
		wxBusyCursor busy;
		if (!WorldGen::ExportDiagnostics(plan, nstr(prefix.GetFullPath()), exportError)) {
			g_gui.PopupDialog(&preview, "Export failed", wxstr(exportError), wxOK | wxICON_ERROR);
			return;
		}
		if (!ProceduralRecipe::ExportEditableWorld(base + "_editable-recipe.json", base, resolved, plan, error)) {
			g_gui.PopupDialog(&preview, "Export failed", error, wxOK | wxICON_ERROR);
			return;
		}
		wxPNGHandler encoder;
		for (const auto& layer : plan.layers) {
			for (int view = 0; view < 6; ++view) {
				const wxString filename = prefix.GetFullPath() + wxString::Format("_z%d_%s.png", layer.offsetZ, wxString::FromUTF8(names[view]));
				wxImage image = WorldEditor::Render(plan, layer.offsetZ, static_cast<WorldEditor::PreviewLayer>(view), &resolved);
				wxFileOutputStream stream(filename);
				if (!image.IsOk() || !stream.IsOk() || !encoder.SaveFile(&image, stream, false) || !stream.Close()) {
					g_gui.PopupDialog(&preview, "Export failed", "Could not write " + filename, wxOK | wxICON_ERROR);
					return;
				}
			}
		}
		inspection->SetLabel("Saved " + base + "_editable-recipe.json");
		g_gui.SetStatusText(inspection->GetLabel());
	});
	apply->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
		refreshActions();
		if (!apply->IsEnabled()) return;
		if (!resolved.world.protectExisting) {
			const auto& area = resolved.region;
			const bool local = !resolved.world.natureMask.empty();
			const wxString scopeText = local
				? wxString::Format("Masked nature only on z=%d", area.z + resolved.world.natureFloor)
				: wxString::Format("Entire plan across %u floors", unsigned(plan.layers.size()));
			const wxString question = wxString::Format(
				"%s\nSeed %u, %u target tiles\nX %d..%d, Y %d..%d, surface z=%d\n\nExisting ground and ordinary objects in this target can be replaced. Continue?",
				scopeText, plan.settings.seed, unsigned(tiles), area.originX, area.originX + area.width - 1, area.originY, area.originY + area.height - 1, area.z);
			if (g_gui.PopupDialog(&preview, "Confirm replacement", question, wxYES_NO | wxNO_DEFAULT | wxICON_WARNING) != wxID_YES) return;
		}
		bool applied = false;
		{
			wxProgressDialog progress("Applying world", "Checking target", 100, &preview, wxPD_APP_MODAL | wxPD_CAN_ABORT | wxPD_AUTO_HIDE | wxPD_ELAPSED_TIME);
			applied = WorldEditor::ApplyPlan(editor, resolved, plan, error, nullptr, DialogProgress(progress));
			if (applied) {
				progress.Update(100, "World applied");
			}
		}
		if (!applied) {
			if (error != "World generation cancelled.") {
				g_gui.PopupDialog(&preview, "World application failed", error, wxOK | wxICON_ERROR);
			}
			return;
		}
		if (resolved.world.natureMask.empty() && town->GetSelection() > 0) {
			const auto center = plan.settlements[town->GetSelection() - 1].center;
			g_gui.SetScreenCenterPosition(Position(resolved.region.originX + center.x, resolved.region.originY + center.y, resolved.region.z));
		}
		preview.EndModal(wxID_OK);
	});
	updateDescription();
	preview.Layout();
	redraw();
	preview.CentreOnParent();
	if (preview.ShowModal() == wxID_OK) EndModal(wxID_OK);
}


void ProceduralDialog::OnImproveExisting(wxCommandEvent&) {
    wxDialog dialog(this,wxID_ANY,"Improve existing map",wxDefaultPosition,DialogSize(this,790,850),wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER);
    auto* layout=new wxBoxSizer(wxVERTICAL);
    auto* intro=new wxStaticText(&dialog,wxID_ANY,"Analyze the selected tiles or configured region on one floor. Existing objects and buildings are preserved.\nUnknown materials stay protected. Review the proposed changes before applying.");
    layout->Add(intro,0,wxEXPAND|wxALL,8);
    auto* profileRow=new wxBoxSizer(wxHORIZONTAL);
    profileRow->Add(new wxStaticText(&dialog,wxID_ANY,"Analysis profile:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,6);
    auto* profile=new wxTextCtrl(&dialog,wxID_ANY,g_gui.GetProceduralDataDirectory()+"profiles/1098/existing_map.json");profileRow->Add(profile,1,wxRIGHT,6);
    auto* browse=new wxButton(&dialog,wxID_ANY,"Browse...");profileRow->Add(browse,0);layout->Add(profileRow,0,wxEXPAND|wxLEFT|wxRIGHT|wxBOTTOM,8);
    auto* objectsRow=new wxBoxSizer(wxHORIZONTAL);objectsRow->Add(new wxStaticText(&dialog,wxID_ANY,"Object profile:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,6);
    auto* objects=new wxTextCtrl(&dialog,wxID_ANY,worldSettings.objectProfilePath);objects->SetHint("Blank uses the analysis profile's object palette");objectsRow->Add(objects,1,wxRIGHT,6);auto* browseObjects=new wxButton(&dialog,wxID_ANY,"Browse...");objectsRow->Add(browseObjects,0);layout->Add(objectsRow,0,wxEXPAND|wxLEFT|wxRIGHT|wxBOTTOM,8);
    auto* variation=new wxBoxSizer(wxHORIZONTAL);variation->Add(new wxStaticText(&dialog,wxID_ANY,"Seed:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,6);
    auto* objectSeed=new wxSpinCtrlDouble(&dialog,wxID_ANY,std::to_string(uint32_t(spnSeed->GetValue())),wxDefaultPosition,wxSize(160,-1),wxSP_ARROW_KEYS,0,4294967295.0,spnSeed->GetValue(),1);objectSeed->SetDigits(0);variation->Add(objectSeed,0,wxRIGHT,10);
    variation->Add(new wxStaticText(&dialog,wxID_ANY,"Density %:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,6);auto* density=new wxSpinCtrl(&dialog,wxID_ANY,std::to_string(spnDoodadDensity->GetValue()),wxDefaultPosition,wxSize(70,-1),wxSP_ARROW_KEYS,0,100,spnDoodadDensity->GetValue());variation->Add(density,0);layout->Add(variation,0,wxEXPAND|wxLEFT|wxRIGHT|wxBOTTOM,8);
    auto* settings=new wxBoxSizer(wxHORIZONTAL);
    auto* nature=new wxCheckBox(&dialog,wxID_ANY,"Add nature");nature->SetValue(true);settings->Add(nature,0,wxALIGN_CENTER_VERTICAL|wxRIGHT,8);
    auto* paths=new wxCheckBox(&dialog,wxID_ANY,"Join short path gaps");paths->SetValue(true);settings->Add(paths,0,wxALIGN_CENTER_VERTICAL|wxRIGHT,8);
    settings->Add(new wxStaticText(&dialog,wxID_ANY,"Max gap:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,4);
    auto* gap=new wxSpinCtrl(&dialog,wxID_ANY,"8",wxDefaultPosition,wxSize(60,-1),wxSP_ARROW_KEYS,1,12,8);settings->Add(gap,0,wxRIGHT,6);
    settings->Add(new wxStaticText(&dialog,wxID_ANY,"Buffer:"),0,wxALIGN_CENTER_VERTICAL|wxRIGHT,4);
    auto* buffer=new wxSpinCtrl(&dialog,wxID_ANY,"2",wxDefaultPosition,wxSize(60,-1),wxSP_ARROW_KEYS,1,8,2);settings->Add(buffer,0);layout->Add(settings,0,wxEXPAND|wxLEFT|wxRIGHT|wxBOTTOM,8);
    auto* analysisRow=new wxBoxSizer(wxHORIZONTAL);
    auto* analyze=new wxButton(&dialog,wxID_ANY,"Analyze current map");analysisRow->Add(analyze,0,wxRIGHT,8);
    auto* views=new wxChoice(&dialog,wxID_ANY);for(const auto* label:{"Recognized terrain","Proposed changes","Eligible / protected"})views->Append(label);views->SetSelection(1);analysisRow->Add(views,1);
    layout->Add(analysisRow,0,wxEXPAND|wxLEFT|wxRIGHT|wxBOTTOM,8);
    auto* image=new wxStaticBitmap(&dialog,wxID_ANY,wxBitmap(1,1));layout->Add(image,1,wxALIGN_CENTER|wxALL,8);
    auto* description=new wxTextCtrl(&dialog,wxID_ANY,"Choose an analysis profile, then analyze the map. The existing generation seed and density control the proposed nature. The loaded world's object profile is reused when available.",wxDefaultPosition,wxSize(-1,125),wxTE_READONLY|wxTE_MULTILINE);layout->Add(description,0,wxEXPAND|wxALL,8);
    auto* buttons=new wxBoxSizer(wxHORIZONTAL);auto* exportReport=new wxButton(&dialog,wxID_ANY,"Export analysis + PNGs...");auto* apply=new wxButton(&dialog,wxID_ANY,"Apply proposed improvements");
    apply->Enable(false);exportReport->Enable(false);buttons->Add(exportReport,0,wxRIGHT,8);buttons->Add(apply,0,wxRIGHT,8);buttons->Add(new wxButton(&dialog,wxID_CANCEL,"Close"),0);layout->Add(buttons,0,wxALIGN_RIGHT|wxALL,8);dialog.SetSizer(layout);
    WorldEditor::ExistingPreview prepared;
    auto invalidate=[&](){prepared=WorldEditor::ExistingPreview();image->SetBitmap(wxNullBitmap);apply->Enable(false);exportReport->Enable(false);description->SetValue("Settings changed. Analyze again to review the new proposal.");};
    auto redraw=[&](){if(!prepared.ready())return;auto bitmap=WorldEditor::RenderExisting(prepared,views->GetSelection());if(!bitmap.IsOk())return;const int maxWidth=std::max(100,dialog.GetClientSize().x-30),maxHeight=std::max(80,dialog.GetClientSize().y-435);const double scale=std::min(double(maxWidth)/bitmap.GetWidth(),double(maxHeight)/bitmap.GetHeight());image->SetBitmap(wxBitmap(bitmap.Scale(std::max(1,int(bitmap.GetWidth()*scale)),std::max(1,int(bitmap.GetHeight()*scale)),wxIMAGE_QUALITY_NEAREST)));dialog.Layout();};
    browse->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){wxFileDialog picker(&dialog,"Choose existing-map analysis profile","","","JSON (*.json)|*.json",wxFD_OPEN|wxFD_FILE_MUST_EXIST);if(picker.ShowModal()==wxID_OK)profile->SetValue(picker.GetPath());});
    browseObjects->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){wxFileDialog picker(&dialog,"Choose object profile","","","JSON (*.json)|*.json",wxFD_OPEN|wxFD_FILE_MUST_EXIST);if(picker.ShowModal()==wxID_OK)objects->SetValue(picker.GetPath());});
    objects->Bind(wxEVT_TEXT,[&](wxCommandEvent&){invalidate();});objectSeed->Bind(wxEVT_SPINCTRLDOUBLE,[&](wxSpinDoubleEvent&){invalidate();});objectSeed->Bind(wxEVT_TEXT,[&](wxCommandEvent&){invalidate();});density->Bind(wxEVT_SPINCTRL,[&](wxSpinEvent&){invalidate();});density->Bind(wxEVT_TEXT,[&](wxCommandEvent&){invalidate();});
    profile->Bind(wxEVT_TEXT,[&](wxCommandEvent&){invalidate();});nature->Bind(wxEVT_CHECKBOX,[&](wxCommandEvent&){invalidate();});paths->Bind(wxEVT_CHECKBOX,[&](wxCommandEvent&){invalidate();});gap->Bind(wxEVT_SPINCTRL,[&](wxSpinEvent&){invalidate();});buffer->Bind(wxEVT_SPINCTRL,[&](wxSpinEvent&){invalidate();});gap->Bind(wxEVT_TEXT,[&](wxCommandEvent&){invalidate();});buffer->Bind(wxEVT_TEXT,[&](wxCommandEvent&){invalidate();});
    analyze->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){
        WorldEditor::ExistingOptions options;options.spec=BuildSpecFromDialog();options.spec.seed=uint32_t(objectSeed->GetValue());options.spec.world.objectSeed=options.spec.seed;options.spec.doodads.density=density->GetValue();options.spec.world.objectProfilePath=objects->GetValue();options.profilePath=profile->GetValue();options.addNature=nature->GetValue();options.connectPaths=paths->GetValue();options.maxGap=gap->GetValue();options.protectionRadius=buffer->GetValue();
        WorldEditor::ExistingPreview candidate;wxString error;bool success;
        {wxProgressDialog progress("Analyzing existing map","Reading materials",100,&dialog,wxPD_APP_MODAL|wxPD_CAN_ABORT|wxPD_AUTO_HIDE);success=WorldEditor::PrepareExisting(editor,options,candidate,error,DialogProgress(progress));}
        if(!success){invalidate();if(error!="World generation cancelled.")g_gui.PopupDialog(&dialog,"Analysis failed",error,wxOK|wxICON_ERROR);return;}
        prepared=std::move(candidate);description->SetValue(WorldEditor::DescribeExisting(prepared));apply->Enable(prepared.changedTiles()>0);exportReport->Enable(true);redraw();
    });
    views->Bind(wxEVT_CHOICE,[&](wxCommandEvent&){redraw();});dialog.Bind(wxEVT_SIZE,[&](wxSizeEvent& event){redraw();event.Skip();});
    exportReport->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){
        if(!prepared.ready())return;wxFileDialog picker(&dialog,"Export existing-map analysis","","existing-map-analysis.json","JSON (*.json)|*.json",wxFD_SAVE|wxFD_OVERWRITE_PROMPT);if(picker.ShowModal()!=wxID_OK)return;
        wxFileName prefix(picker.GetPath());
        prefix.ClearExt();
        wxString error, existing;
        const auto recipe = activeRecipe ? recipeFiles[activeRecipe - 1] : wxString();
        wxString viewsByPath[3];
        for (int view = 0; view < 3; ++view) {
            auto& path = viewsByPath[view];
            path = prefix.GetFullPath() + wxString::Format("_view%d.png", view);
            if (!prepared.checkExportPath(path, recipe, error)) {
                g_gui.PopupDialog(&dialog, "Choose another export name", error, wxOK | wxICON_ERROR);
                return;
            }
            if (wxFileExists(path)) existing += "\n" + wxFileName(path).GetFullName();
        }
        if (!prepared.checkExportPath(picker.GetPath(), recipe, error)) {
            g_gui.PopupDialog(&dialog, "Choose another export name", error, wxOK | wxICON_ERROR);
            return;
        }
        if (!existing.empty() && g_gui.PopupDialog(&dialog, "Replace analysis images?",
                "The following images already exist. Replace them?" + existing,
                wxYES_NO | wxNO_DEFAULT | wxICON_WARNING) != wxID_YES) return;
        if (!WorldEditor::ExportExisting(prepared, picker.GetPath(), error)) {
            g_gui.PopupDialog(&dialog, "Export failed", error, wxOK | wxICON_ERROR);
            return;
        }
        wxPNGHandler encoder;
        for (int view = 0; view < 3; ++view) {
            auto bitmap = WorldEditor::RenderExisting(prepared, view);
            wxTempFileOutputStream file(viewsByPath[view]);
            if (!bitmap.IsOk() || !file.IsOk() || !encoder.SaveFile(&bitmap, file, false) || !file.Commit()) {
                g_gui.PopupDialog(&dialog, "Export failed", "Could not write " + viewsByPath[view], wxOK | wxICON_ERROR);
                return;
            }
        }
        g_gui.SetStatusText("Existing-map analysis and proposal PNGs exported.");
    });
    apply->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){if(!prepared.ready())return;wxString error;bool success;{wxProgressDialog progress("Improving existing map","Checking preview",100,&dialog,wxPD_APP_MODAL|wxPD_CAN_ABORT|wxPD_AUTO_HIDE);success=WorldEditor::ApplyExisting(editor,prepared,error,nullptr,DialogProgress(progress));}if(!success){g_gui.PopupDialog(&dialog,"Improvements not applied",error,wxOK|wxICON_ERROR);return;}dialog.EndModal(wxID_OK);});
    dialog.CentreOnParent();
    if (dialog.ShowModal() == wxID_OK) EndModal(wxID_OK);
}
