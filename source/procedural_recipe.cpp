//////////////////////////////////////////////////////////////////////
// This file is part of Remere's Map Editor
//////////////////////////////////////////////////////////////////////

#include "main.h"

#include "procedural_recipe.h"
#include "json.h"
#include "procedural_json.h"
#include "world_inputs.h"

#include <fstream>
#include <filesystem>
#include <functional>
#include <sstream>
#include <wx/file.h>
#include <wx/filename.h>

namespace {
	static std::string PresetToString(GenerationPreset preset) {
		switch (preset) {
			case GenerationPreset::Forest:
				return "forest";
			case GenerationPreset::Desert:
				return "desert";
			case GenerationPreset::Cave:
				return "cave";
			case GenerationPreset::City:
				return "city";
			case GenerationPreset::Coast:
				return "coast";
			case GenerationPreset::Mountain:
				return "mountain";
			case GenerationPreset::Ice:
				return "ice";
			default:
				return "auto";
		}
	}

	static GenerationPreset PresetFromString(const std::string& value) {
		const std::string lower = as_lower_str(value);
		if (lower == "forest") {
			return GenerationPreset::Forest;
		}
		if (lower == "desert") {
			return GenerationPreset::Desert;
		}
		if (lower == "cave") {
			return GenerationPreset::Cave;
		}
		if (lower == "city") {
			return GenerationPreset::City;
		}
		if (lower == "coast") {
			return GenerationPreset::Coast;
		}
		if (lower == "mountain") {
			return GenerationPreset::Mountain;
		}
		if (lower == "ice") {
			return GenerationPreset::Ice;
		}
		return GenerationPreset::Auto;
	}

	static std::string SourceToString(GenerationSource source) {
		switch (source) {
			case GenerationSource::WorldPlan:
				return "world";
			case GenerationSource::ImageMask:
				return "image";
			case GenerationSource::PromptWithImage:
				return "prompt_with_image";
			default:
				return "prompt";
		}
	}

	static GenerationSource SourceFromString(const std::string& value) {
		const std::string lower = as_lower_str(value);
		if (lower == "world") {
			return GenerationSource::WorldPlan;
		}
		if (lower == "image" || lower == "image_mask") {
			return GenerationSource::ImageMask;
		}
		if (lower == "prompt_with_image" || lower == "combined") {
			return GenerationSource::PromptWithImage;
		}
		return GenerationSource::TextPrompt;
	}

	static json::mObject MakeObject() {
		return json::mObject();
	}
}

static bool ValidateWorldRecipe(const GenerationSpec& spec, wxString& error) {
	if (spec.source == GenerationSource::WorldPlan) {
		auto settings = spec.world.settings;
		settings.width = spec.region.width;
		settings.height = spec.region.height;
		std::string problem;
		if (spec.world.natureFloor < -4 || spec.world.natureFloor > 8) { error="natureFloor must be a relative floor offset in -4..8."; return false; }
		if (!WorldGen::ValidateSettings(settings, problem)) {
			error = wxstr(problem);
			return false;
		}
	}
	return true;
}

static bool SameExportFile(const wxString& first, const wxString& second) {
	std::error_code ec;
	return wxFileName(first).SameAs(wxFileName(second)) ||
		std::filesystem::equivalent(std::filesystem::u8path(nstr(first)), std::filesystem::u8path(nstr(second)), ec);
}

static bool CheckExportPaths(const GenerationSpec& spec, const wxString& path, std::vector<wxString> outputs, wxString& error) {
	outputs.push_back(path);
	for (size_t i = 0; i < outputs.size(); ++i) {
		const auto& output = outputs[i];
		if (output.empty() || output.find(wxUniChar(0)) != wxString::npos || wxDirExists(output)) {
			error = "Choose a valid output filename for the recipe and each PNG.";
			return false;
		}
		for (size_t j = 0; j < i; ++j) {
			if (SameExportFile(output, outputs[j])) {
				error = "Choose distinct output filenames for the recipe and its PNGs.";
				return false;
			}
		}
		for (const wxString* input : { &spec.world.heightmapPath, &spec.world.biomeHintsPath, &spec.world.landMaskPath,
				&spec.world.catalogPath, &spec.world.objectProfilePath, &spec.imageMask.legendPath, &spec.imageMask.imagePath,
				&spec.world.natureMaskPath }) {
			if (input->find(wxUniChar(0)) != wxString::npos) {
				error = "Recipe paths cannot contain embedded NUL.";
				return false;
			}
			if (!input->empty() && SameExportFile(output, *input)) {
				error = "Choose a different export name to preserve the original input: " + *input;
				return false;
			}
		}
	}
	return true;
}

bool ProceduralRecipe::CheckEditorOutput(const wxString& path, const wxString& dataDirectory, const GenerationSpec& spec,
		const wxString& activeRecipe, const wxString& originalMask, wxString& error) {
	error.clear();
	if (!CheckExportPaths(spec, path, {}, error)) return false;
	// Keep the original mask protected even after painting clears its path.
	for (const auto& input : { activeRecipe, originalMask }) {
		if (!input.empty() && SameExportFile(path, input)) {
			error = "Choose another output name to preserve " + input;
			return false;
		}
	}
	for (const auto* name : { "buildings.json", "world_legend.json", "default_legend.json", "ice_legend.json",
			"biome_doodads.json", "sidecar.json" }) {
		const auto input = wxFileName(dataDirectory, name).GetFullPath();
		if (SameExportFile(path, input)) {
			error = "Choose another output name to preserve the editor data file " + input;
			return false;
		}
	}
	return true;
}

// wxTempFile::Commit removes the previous JSON before renaming on Windows.
// Use a sibling temporary file and one replacing rename, with explicit cleanup
// even after a sharing violation has closed the temporary file.
struct StagedRecipe {
	wxString temporary;
	~StagedRecipe() {
		if (!temporary.empty()) wxRemoveFile(temporary);
	}
	bool Write(const wxString& path, const std::string& bytes) {
		wxFile file;
		temporary = wxFileName::CreateTempFileName(path, &file);
		return !temporary.empty() && file.IsOpened() && file.Write(bytes.data(), bytes.size()) == bytes.size() && file.Flush() && file.Close();
	}
	bool Commit(const wxString& path) {
		std::error_code ec;
		std::filesystem::rename(std::filesystem::u8path(nstr(temporary)), std::filesystem::u8path(nstr(path)), ec);
		if (ec) return false;
		temporary.clear();
		return true;
	}
};

static bool StageRecipe(const wxString& path, const GenerationSpec& spec, wxString& error, ProceduralRecipe::PathMode paths, StagedRecipe& output) {
	using ProceduralRecipe::PathMode;
	error.clear();
	if (spec.source == GenerationSource::WorldPlan && spec.useSelection && !spec.world.natureMaskPath.empty()) {
		error = "Uncheck selection to save a local mask at its original bounds.";
		return false;
	}
	if (!ValidateWorldRecipe(spec, error)) return false;
	if (!spec.world.natureMask.empty() && spec.world.natureMaskPath.empty()) {
		error = "Save the painted nature mask with the local recipe. Saving without its PNG would target the entire world.";
		return false;
	}
	wxFileName recipe(path);
	if (!recipe.MakeAbsolute()) {
		error = "Could not resolve the recipe output path.";
		return false;
	}
	bool validPaths = true;
	auto filename = [&](const wxString& value) {
		if (value.empty()) {
			return std::string();
		}
		const auto utf8 = nstr(value);
		if (value.find(wxUniChar(0)) != wxString::npos || utf8.size() > 32768 || utf8.find('\0') != std::string::npos) {
			validPaths = false;
			return std::string();
		}
		if (paths == PathMode::Preserve) {
			return utf8;
		}
		wxFileName file(value);
		if (!file.MakeAbsolute()) {
			validPaths = false;
			return std::string();
		}
		file.MakeRelativeTo(recipe.GetPath()); // Different volumes retain their absolute path.
		return nstr(file.GetFullPath(wxPATH_UNIX));
	};
	if (spec.world.wallBrushName.find(wxUniChar(0)) != wxString::npos || spec.world.wallBrushName.utf8_string().size() > 128) {
		error = "World wall brush must be at most 128 bytes without embedded NUL.";
		return false;
	}

	json::mObject root = MakeObject();
	if (spec.world.highlandBrushName.find(wxUniChar(0)) != wxString::npos || spec.world.highlandBrushName.utf8_string().size() > 128 || std::any_of(spec.world.stairItems.begin(),spec.world.stairItems.end(),[](int id){return id<0 || id>65535;})) { error="Invalid highland brush or physical stair IDs."; return false; }
	// Older editors silently ignore maxBridgeSpan. Refuse that lossy replay.
	root["version"] = json::mValue(spec.world.settings.maxBridgeSpan > 0 ? 5 : 4);
	if (paths == PathMode::RelativeToRecipe) {
		root["pathBase"] = json::mValue("recipe");
	}
	root["source"] = json::mValue(SourceToString(spec.source));
	root["prompt"] = json::mValue(nstr(spec.textPrompt.prompt));
	root["referenceImage"] = json::mValue(filename(spec.imageMask.imagePath));
	root["referenceWeight"] = json::mValue(spec.reference.blendWeight);
	root["preset"] = json::mValue(PresetToString(spec.preset));
	root["seed"] = json::mValue(static_cast<int64_t>(spec.seed));
	root["useSelection"] = json::mValue(spec.useSelection);
	root["useSidecar"] = json::mValue(spec.useSidecar);
	root["elevation"] = json::mValue(spec.elevation.maxLevels);
	root["legend"] = json::mValue(filename(spec.imageMask.legendPath));

	json::mObject region = MakeObject();
	region["originX"] = json::mValue(spec.region.originX);
	region["originY"] = json::mValue(spec.region.originY);
	region["width"] = json::mValue(spec.region.width);
	region["height"] = json::mValue(spec.region.height);
	region["z"] = json::mValue(spec.region.z);
	root["region"] = region;

	json::mObject doodads = MakeObject();
	doodads["enabled"] = json::mValue(spec.doodads.enabled);
	doodads["density"] = json::mValue(spec.doodads.density);
	root["doodads"] = doodads;

	json::mObject pipeline = MakeObject();
	pipeline["borderize"] = json::mValue(spec.pipeline.borderizeAfter);
	pipeline["randomize"] = json::mValue(spec.pipeline.randomizeGround);
	pipeline["walls"] = json::mValue(spec.pipeline.placeWalls);
	root["pipeline"] = pipeline;

	json::mObject world;
	world["algorithmVersion"] = json::mValue(int(WorldGen::AlgorithmVersion));
	world["shape"] = json::mValue(spec.world.settings.shape == WorldGen::LandShape::Archipelago ? "archipelago" : "continent");
	world["seaLevel"] = json::mValue(spec.world.settings.seaLevel);
	world["coastRoughness"] = json::mValue(spec.world.settings.coastRoughness);
	world["relief"] = spec.world.settings.relief == WorldGen::ReliefStyle::Ridges ? "ridges" : "smooth";
	world["biomeDetail"] = spec.world.settings.biomeDetail;
	world["temperatureBias"] = json::mValue(spec.world.settings.temperatureBias);
	world["moistureBias"] = json::mValue(spec.world.settings.moistureBias);
	world["riverWidth"] = json::mValue(spec.world.settings.riverWidth);
	world["rivers"] = json::mValue(spec.world.settings.riverCount);
	world["settlements"] = json::mValue(spec.world.settings.settlementCount);
	world["diverseSettlements"] = spec.world.settings.diverseSettlements;
	world["buildings"] = json::mValue(spec.world.settings.buildingsPerSettlement);
	world["buildingLevels"] = json::mValue(spec.world.settings.buildingLevels);
	world["mountainLevels"] = json::mValue(spec.world.settings.mountainLevels);
	world["streetVariation"] = json::mValue(spec.world.settings.streetVariation);
	world["physicalStairs"] = json::mValue(spec.world.settings.physicalStairs);
	json::mArray stairs; for (int id : spec.world.stairItems) stairs.emplace_back(id); world["stairItems"] = json::mValue(stairs);
	world["caveDepth"] = json::mValue(spec.world.settings.caveDepth);
	world["caveEntrances"] = spec.world.settings.caveEntrances;
	world["caveChambers"] = spec.world.settings.caveChambers;
	world["staggeredLots"] = spec.world.settings.staggeredLots;
	world["terrainAwareLots"] = spec.world.settings.terrainAwareLots;
	world["mountainPasses"] = spec.world.settings.mountainPasses;
	world["wildernessCaveEntry"] = spec.world.settings.wildernessCaveEntry;
	world["caveFill"] = json::mValue(spec.world.settings.caveFill);
	world["roadWidth"] = json::mValue(spec.world.settings.roadWidth);
	world["maxBridgeSpan"] = spec.world.settings.maxBridgeSpan;
	world["layout"] = json::mValue(spec.world.settings.settlementLayout == WorldGen::SettlementLayout::Blocks ? "blocks" : "organic");
	world["protectExisting"] = json::mValue(spec.world.protectExisting);
	world["connectionItemId"] = json::mValue(spec.world.connectionItemId);
	world["wallBrush"] = json::mValue(nstr(spec.world.wallBrushName));
	world["highlandBrush"] = json::mValue(nstr(spec.world.highlandBrushName));
	world["catalog"] = json::mValue(filename(spec.world.catalogPath));
	world["heightmap"] = json::mValue(filename(spec.world.heightmapPath));
	world["biomeHints"] = json::mValue(filename(spec.world.biomeHintsPath));
	world["landMask"] = json::mValue(filename(spec.world.landMaskPath));
	world["natureMask"] = json::mValue(filename(spec.world.natureMaskPath));
	world["natureFloor"] = spec.world.natureFloor;
	world["objectProfile"] = json::mValue(filename(spec.world.objectProfilePath));
	if (spec.world.objectSeed) world["objectSeed"] = json::mValue(uint64_t(*spec.world.objectSeed));
	if (spec.world.settings.caveSeed) world["caveSeed"] = json::mValue(uint64_t(*spec.world.settings.caveSeed));
	if (!spec.world.settings.settlementAnchors.empty()) {
		json::mArray anchors;
		for (auto p : spec.world.settings.settlementAnchors) {
			json::mObject point; point["x"] = p.x; point["y"] = p.y; anchors.push_back(point);
		}
		world["settlementAnchors"] = anchors;
	}
	root["world"] = world;

	if (!validPaths) {
		error = "Recipe paths must be valid strings of at most 32768 bytes.";
		return false;
	}
	std::ostringstream serialized;
	json::write(json::mValue(root), serialized);
	const std::string contents = serialized.str();
	if (contents.size() > 4 * 1024 * 1024) {
		error = "Recipe exceeds the 4 MiB input limit.";
		return false;
	}
	if (!output.Write(recipe.GetFullPath(), contents)) {
		error = "Could not finish writing recipe: " + path;
		return false;
	}
	return true;
}

bool ProceduralRecipe::Save(const wxString& path, const GenerationSpec& spec, wxString& error, PathMode paths) {
	StagedRecipe output;
	if (!CheckExportPaths(spec, path, {}, error) || !StageRecipe(path, spec, error, paths, output)) return false;
	if (!output.Commit(path)) {
		error = "Could not finish writing recipe: " + path;
		return false;
	}
	return true;
}

// Publish the recipe last. Stage its PNGs in the destination directory so each
// rename stays on one volume. Keep the previous PNGs until the JSON is in place.
static bool ExportBundle(const wxString& path, const GenerationSpec& spec, const std::vector<wxString>& outputs,
		const std::function<bool(const wxString&)>& encode, wxString& error) {
	StagedRecipe recipe;
	if (!StageRecipe(path, spec, error, ProceduralRecipe::PathMode::RelativeToRecipe, recipe)) return false;
	wxFileName destination(outputs.front());
	if (!destination.MakeAbsolute()) {
		error = "Could not resolve the PNG output path.";
		return false;
	}
	const auto folder = wxFileName::CreateTempFileName(destination.GetPathWithSep() + "rme");
	if (folder.empty() || !wxRemoveFile(folder) || !wxMkdir(folder, 0700)) {
		error = "Could not stage the PNGs in the export directory.";
		return false;
	}
	const wxString prefix = wxFileName(folder, "input").GetFullPath();
	// Both encoders use the same suffixes for a full export and a local mask.
	const char* suffixes[] = { "_nature.png", "_heightmap.png", "_biomes.png", "_land.png" };
	struct Image {
		std::filesystem::path target, staged, backup;
		bool saved = false, published = false;
	};
	std::vector<Image> images;
	for (size_t i = 0; i < outputs.size(); ++i) {
		const auto staged = prefix + suffixes[i];
		images.push_back({ std::filesystem::u8path(nstr(outputs[i])), std::filesystem::u8path(nstr(staged)),
			std::filesystem::u8path(nstr(staged) + ".bak") });
	}
	bool ok = encode(prefix);
	std::error_code ec;
	for (auto& image : images) {
		if (!ok) break;
		if (std::filesystem::exists(image.target, ec)) {
			std::filesystem::rename(image.target, image.backup, ec);
			image.saved = !ec;
		}
		if (!ec) {
			std::filesystem::rename(image.staged, image.target, ec);
			image.published = !ec;
		}
		if (ec) {
			error = "Could not replace a companion PNG for " + path;
			ok = false;
		}
	}
	if (ok && !recipe.Commit(path)) {
		error = "Could not replace the recipe: " + path;
		ok = false;
	}
	for (const auto& image : images) {
		if (!ok && image.saved) {
			std::filesystem::rename(image.backup, image.target, ec);
			if (ec) error += "\nCould not restore the previous PNG. Recovery files start with " + prefix;
		} else if (!ok && image.published) {
			std::filesystem::remove(image.target, ec);
			if (ec) error += "\nCould not remove a new companion PNG.";
		} else if (image.saved) {
			std::filesystem::remove(image.backup, ec);
		}
		if (!image.published) std::filesystem::remove(image.staged, ec);
	}
	wxRmdir(folder);
	return ok;
}

bool ProceduralRecipe::SaveLocalNature(const wxString& path, const wxString& maskPath, const GenerationSpec& resolved, const WorldGen::Plan& plan, wxString& error) {
	const auto& region = resolved.region;
	if (resolved.source != GenerationSource::WorldPlan || resolved.seed != plan.settings.seed ||
		region.width != plan.settings.width || region.height != plan.settings.height ||
		resolved.world.natureMask.empty() || !plan.FindLayer(resolved.world.natureFloor)) {
		error = "Rebuild the world preview and select a nature mask on an available floor before exporting.";
		return false;
	}
	if (!CheckExportPaths(resolved, path, { maskPath }, error)) return false;
	// Keep the exact original inputs. Reimporting the rendered surface as an
	// 8-bit heightmap can move roads and reserved tiles under the painted mask.
	auto local = resolved;
	local.world.settings = plan.settings;
	local.world.natureMaskPath = maskPath;
	local.useSelection = false; // A different selection must not move this mask.
	return ExportBundle(path, local, { maskPath }, [&](const wxString& temp) {
		return WorldGen::ExportNatureMask(temp + "_nature.png", region.width, region.height, local.world.natureMask, error);
	}, error);
}

bool ProceduralRecipe::ExportEditableWorld(const wxString& path, const wxString& prefix, const GenerationSpec& resolved, const WorldGen::Plan& plan, wxString& error) {
	if (prefix.empty() || prefix.find(wxUniChar(0)) != wxString::npos) {
		error = "Choose a nonempty editable-input filename prefix without NUL.";
		return false;
	}
	if (!resolved.world.natureMask.empty() || !resolved.world.natureMaskPath.empty()) {
		return SaveLocalNature(path, prefix + "_nature.png", resolved, plan, error);
	}
	auto editable = resolved;
	editable.world.settings = plan.settings;
	editable.useSelection = false;
	editable.world.heightmapPath = prefix + "_heightmap.png";
	editable.world.biomeHintsPath = prefix + "_biomes.png";
	editable.world.landMaskPath = prefix + "_land.png";
	const std::vector<wxString> outputs { prefix + "_nature.png", editable.world.heightmapPath, editable.world.biomeHintsPath, editable.world.landMaskPath };
	if (!CheckExportPaths(resolved, path, outputs, error)) return false;
	return ExportBundle(path, editable, outputs, [&](const wxString& temp) {
		wxString height, biomes, land, nature;
		return WorldGen::ExportGeographyInputs(plan, temp, height, biomes, error, &land, &nature);
	}, error);
}

bool ProceduralRecipe::Load(const wxString& path, GenerationSpec& result, wxString& error) {
	if (path.find(wxUniChar(0)) != wxString::npos) {
		error = "Recipe filename contains an embedded NUL.";
		return false;
	}
	json::mValue root;
	std::string readError;
	if (!ProceduralJSON::ReadFile(nstr(path), 4 * 1024 * 1024, root, readError) || root.type() != json::obj_type) {
		error = readError.empty() ? wxString("Recipe JSON must be an object.") : wxString::FromUTF8(readError);
		return false;
	}

	const json::mObject& object = root.get_obj();
	GenerationSpec spec;
	error.clear();
	bool validNumbers = true;
	for (const char* key : { "region", "doodads", "pipeline", "world" }) {
		const auto value = object.find(key);
		if (value != object.end() && value->second.type() != json::obj_type) {
			error = "Recipe field '" + wxString::FromUTF8(key) + "' must be an object.";
			return false;
		}
	}

	auto readString = [&](const char* key, wxString& out) {
		json::mObject::const_iterator it = object.find(key);
		if (it != object.end() && it->second.type() != json::str_type) {
			validNumbers = false;
			return;
		}
		if (it != object.end() && it->second.type() == json::str_type) {
			out = wxString::FromUTF8(it->second.get_str());
		}
	};

	auto readInt = [&](const char* key, int& out) {
		json::mObject::const_iterator it = object.find(key);
		if (it != object.end() && it->second.type() != json::int_type) {
			validNumbers = false;
			return;
		}
		if (it != object.end() && it->second.type() == json::int_type) {
			const auto value = it->second.get_int64();
			if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
				validNumbers = false;
			} else {
				out = static_cast<int>(value);
			}
		}
	};

	auto readBool = [&](const char* key, bool& out) {
		json::mObject::const_iterator it = object.find(key);
		if (it != object.end() && it->second.type() != json::bool_type) {
			validNumbers = false;
			return;
		}
		if (it != object.end() && it->second.type() == json::bool_type) {
			out = it->second.get_bool();
		}
	};

	readString("prompt", spec.textPrompt.prompt);
	readString("referenceImage", spec.imageMask.imagePath);
	readString("legend", spec.imageMask.legendPath);
	readInt("referenceWeight", spec.reference.blendWeight);

	int recipeVersion = 3;
	const auto version = object.find("version");
	if (version != object.end()) {
		if (version->second.type() != json::int_type || version->second.get_int64() < 1 || version->second.get_int64() > 5) {
			error = "Unsupported recipe version.";
			return false;
		}
		recipeVersion = static_cast<int>(version->second.get_int64());
	}
	const auto seedIt = object.find("seed");
	if (seedIt != object.end()) {
		if (seedIt->second.type() != json::int_type || seedIt->second.get_int64() < (recipeVersion <= 3 ? -2147483648LL : 0LL) || seedIt->second.get_int64() > 0xFFFFFFFFLL) {
			error = "Recipe seed must be an unsigned 32-bit integer.";
			return false;
		}
		spec.seed = static_cast<uint32_t>(seedIt->second.get_int64());
	}

	readBool("useSelection", spec.useSelection);
	readBool("useSidecar", spec.useSidecar);
	readInt("elevation", spec.elevation.maxLevels);

	json::mObject::const_iterator sourceIt = object.find("source");
	if (sourceIt != object.end() && sourceIt->second.type() != json::str_type) {
		error = "Recipe source must be a string.";
		return false;
	}
	if (sourceIt != object.end() && sourceIt->second.type() == json::str_type) {
		const auto& source = sourceIt->second.get_str();
		if (source != "world" && source != "image" && source != "image_mask" && source != "prompt" && source != "text_prompt" && source != "prompt_with_image" && source != "combined") {
			error = "Unknown generation recipe source.";
			return false;
		}
		spec.source = SourceFromString(source);
	}

	json::mObject::const_iterator presetIt = object.find("preset");
	if (presetIt != object.end() && presetIt->second.type() != json::str_type) {
		error = "Recipe preset must be a string.";
		return false;
	}
	if (presetIt != object.end() && presetIt->second.type() == json::str_type) {
		const std::string value = as_lower_str(presetIt->second.get_str());
		if (value != "auto" && value != "forest" && value != "desert" && value != "cave" && value != "city" && value != "coast" && value != "mountain" && value != "ice") {
			error = "Unknown recipe preset.";
			return false;
		}
		spec.preset = PresetFromString(presetIt->second.get_str());
	}

	json::mObject::const_iterator regionIt = object.find("region");
	if (regionIt != object.end() && regionIt->second.type() == json::obj_type) {
		const json::mObject& region = regionIt->second.get_obj();

		auto regionInt = [&](const char* key, int& out) {
			const auto it = region.find(key);
			if (it == region.end()) {
				return;
			}
			if (it->second.type() != json::int_type || it->second.get_int64() < std::numeric_limits<int>::min() || it->second.get_int64() > std::numeric_limits<int>::max()) {
				validNumbers = false;
				return;
			}
			out = static_cast<int>(it->second.get_int64());
		};
		regionInt("width", spec.region.width);
		regionInt("height", spec.region.height);
		regionInt("z", spec.region.z);
		regionInt("originX", spec.region.originX);
		regionInt("originY", spec.region.originY);
	}

	json::mObject::const_iterator doodadsIt = object.find("doodads");
	if (doodadsIt != object.end() && doodadsIt->second.type() == json::obj_type) {
		const json::mObject& doodads = doodadsIt->second.get_obj();
		json::mObject::const_iterator enIt = doodads.find("enabled");
		json::mObject::const_iterator denIt = doodads.find("density");
		if (enIt != doodads.end() && enIt->second.type() != json::bool_type) {
			error = "Doodads enabled must be a boolean.";
			return false;
		}
		if (enIt != doodads.end() && enIt->second.type() == json::bool_type) {
			spec.doodads.enabled = enIt->second.get_bool();
		}
		if (denIt != doodads.end() && (denIt->second.type() != json::int_type || denIt->second.get_int64() < 0 || denIt->second.get_int64() > 100)) {
			error = "Doodad density must be an integer between 0 and 100.";
			return false;
		}
		if (denIt != doodads.end() && denIt->second.type() == json::int_type) {
			spec.doodads.density = int(denIt->second.get_int64());
		}
	}

	json::mObject::const_iterator pipelineIt = object.find("pipeline");
	if (pipelineIt != object.end() && pipelineIt->second.type() == json::obj_type) {
		const json::mObject& pipeline = pipelineIt->second.get_obj();
		for (const char* key : { "borderize", "randomize", "walls" }) {
			const auto value = pipeline.find(key);
			if (value != pipeline.end() && value->second.type() != json::bool_type) {
				error = "Recipe pipeline switches must be booleans.";
				return false;
			}
		}

		json::mObject::const_iterator bIt = pipeline.find("borderize");
		json::mObject::const_iterator rIt = pipeline.find("randomize");
		json::mObject::const_iterator wIt = pipeline.find("walls");
		if (bIt != pipeline.end() && bIt->second.type() == json::bool_type) {
			spec.pipeline.borderizeAfter = bIt->second.get_bool();
		}
		if (rIt != pipeline.end() && rIt->second.type() == json::bool_type) {
			spec.pipeline.randomizeGround = rIt->second.get_bool();
		}
		if (wIt != pipeline.end() && wIt->second.type() == json::bool_type) {
			spec.pipeline.placeWalls = wIt->second.get_bool();
		}
	}

	const auto versionIt = object.find("version");
	if (versionIt != object.end() && (versionIt->second.type() != json::int_type || versionIt->second.get_int64() < 1 || versionIt->second.get_int64() > 5)) {
		error = "Unsupported recipe version.";
		return false;
	}
	const auto worldIt = object.find("world");
	if (worldIt != object.end()) {
		if (worldIt->second.type() != json::obj_type) {
			error = "Recipe world must be an object.";
			return false;
		}
		const auto& world = worldIt->second.get_obj();
		const auto algorithm = world.find("algorithmVersion");
		if (algorithm != world.end() && (algorithm->second.type() != json::int_type || algorithm->second.get_int64() != WorldGen::AlgorithmVersion)) {
			error = "Unsupported world generation algorithm version.";
			return false;
		}

		auto integer = [&](const char* key, int& target) {
			const auto it = world.find(key);
			if (it == world.end()) {
				return;
			}
			if (it->second.type() != json::int_type || it->second.get_int64() < -5000 || it->second.get_int64() > 65535) {
				validNumbers = false;
				return;
			}
			target = static_cast<int>(it->second.get_int64());
		};
		integer("seaLevel", spec.world.settings.seaLevel);
		integer("coastRoughness", spec.world.settings.coastRoughness);
		integer("biomeDetail", spec.world.settings.biomeDetail);
		integer("temperatureBias", spec.world.settings.temperatureBias);
		integer("moistureBias", spec.world.settings.moistureBias);
		integer("riverWidth", spec.world.settings.riverWidth);
		integer("rivers", spec.world.settings.riverCount);
		integer("settlements", spec.world.settings.settlementCount);
		const auto diversity = world.find("diverseSettlements");
		if (diversity != world.end()) {
			if (diversity->second.type() != json::bool_type) {
				error = "World diverseSettlements must be a boolean.";
				return false;
			}
			spec.world.settings.diverseSettlements = diversity->second.get_bool();
		}
		integer("buildings", spec.world.settings.buildingsPerSettlement);
		integer("buildingLevels", spec.world.settings.buildingLevels);
		integer("mountainLevels", spec.world.settings.mountainLevels);
		integer("streetVariation", spec.world.settings.streetVariation);
		const auto stairItems = world.find("stairItems");
		if (stairItems != world.end()) {
			if (stairItems->second.type() != json::array_type || stairItems->second.get_array().size() != 5) { error = "stairItems requires [down,north,east,south,west]."; return false; }
			for (size_t i=0;i<5;++i) { const auto& v=stairItems->second.get_array()[i]; if(v.type()!=json::int_type || v.get_int64()<0 || v.get_int64()>65535) {error="Invalid physical stair item ID."; return false;} spec.world.stairItems[i]=int(v.get_int64()); }
		}
		const auto physical = world.find("physicalStairs");
		if (physical != world.end()) { if (physical->second.type() != json::bool_type) { error = "physicalStairs must be a boolean."; return false; } spec.world.settings.physicalStairs = physical->second.get_bool(); }
		integer("caveDepth", spec.world.settings.caveDepth);
		integer("caveEntrances", spec.world.settings.caveEntrances);
		integer("caveChambers", spec.world.settings.caveChambers);
        const auto staggered = world.find("staggeredLots");
		if (staggered != world.end()) {
			if (staggered->second.type() != json::bool_type) {
				error = "staggeredLots must be boolean.";
				return false;
			}
			spec.world.settings.staggeredLots = staggered->second.get_bool();
		}
		const auto terrainLots=world.find("terrainAwareLots");
        if(terrainLots!=world.end()){if(terrainLots->second.type()!=json::bool_type){error="terrainAwareLots must be boolean.";return false;}spec.world.settings.terrainAwareLots=terrainLots->second.get_bool();}
		const auto passes=world.find("mountainPasses");
		if(passes!=world.end()) {if(passes->second.type()!=json::bool_type){error="mountainPasses must be boolean.";return false;}spec.world.settings.mountainPasses=passes->second.get_bool();}
		const auto wildEntry=world.find("wildernessCaveEntry");
		if(wildEntry!=world.end()) { if(wildEntry->second.type()!=json::bool_type) {error="wildernessCaveEntry must be boolean.";return false;} spec.world.settings.wildernessCaveEntry=wildEntry->second.get_bool(); }
		integer("natureFloor", spec.world.natureFloor);
		integer("caveFill", spec.world.settings.caveFill);
		integer("roadWidth", spec.world.settings.roadWidth);
		integer("maxBridgeSpan", spec.world.settings.maxBridgeSpan);
		integer("connectionItemId", spec.world.connectionItemId);
		const auto relief = world.find("relief");
		if (relief != world.end()) {
			if (relief->second.type() != json::str_type || (relief->second.get_str() != "smooth" && relief->second.get_str() != "ridges")) {
				error = "World relief must be smooth or ridges.";
				return false;
			}
			spec.world.settings.relief = relief->second.get_str() == "ridges" ? WorldGen::ReliefStyle::Ridges : WorldGen::ReliefStyle::Smooth;
		}
		const auto layout = world.find("layout");
		if (layout != world.end()) {
			if (layout->second.type() != json::str_type || (layout->second.get_str() != "organic" && layout->second.get_str() != "blocks")) {
				error = "World layout must be organic or blocks.";
				return false;
			}
			spec.world.settings.settlementLayout = layout->second.get_str() == "blocks" ? WorldGen::SettlementLayout::Blocks : WorldGen::SettlementLayout::Organic;
		}
		const auto shape = world.find("shape");
		if (shape != world.end()) {
			if (shape->second.type() != json::str_type || (shape->second.get_str() != "continent" && shape->second.get_str() != "archipelago")) {
				error = "World shape must be continent or archipelago.";
				return false;
			}
			spec.world.settings.shape = shape->second.get_str() == "archipelago" ? WorldGen::LandShape::Archipelago : WorldGen::LandShape::Continent;
		}
		const auto anchors = world.find("settlementAnchors");
		if (anchors != world.end()) {
			if (anchors->second.type() != json::array_type || anchors->second.get_array().size() > 32) { error = "Settlement anchors must be an array of at most 32 centers."; return false; }
			for (const auto& anchor : anchors->second.get_array()) {
				if (anchor.type() != json::obj_type) { error = "Settlement anchor must be an x/y object."; return false; }
				WorldGen::Point p;
				for (auto field : { std::pair {"x", &p.x}, std::pair {"y", &p.y} }) {
					const auto value = anchor.get_obj().find(field.first);
					if (value == anchor.get_obj().end() || value->second.type() != json::int_type || value->second.get_int64() < 0 || value->second.get_int64() > 4095) { error = "Anchor coordinates must be integers 0..4095 local to the target region."; return false; }
					*field.second = int(value->second.get_int64());
				}
				spec.world.settings.settlementAnchors.push_back(p);
			}
		}
		const auto protect = world.find("protectExisting");
		if (protect != world.end()) {
			if (protect->second.type() != json::bool_type) {
				error = "World protectExisting must be a boolean.";
				return false;
			}
			spec.world.protectExisting = protect->second.get_bool();
		}
		const auto catalog = world.find("catalog");
		if (catalog != world.end()) {
			if (catalog->second.type() != json::str_type) {
				error = "World catalog must be a path string.";
				return false;
			}
			spec.world.catalogPath = wxString::FromUTF8(catalog->second.get_str());
		}
		for (const auto& field : { std::pair { "heightmap", &spec.world.heightmapPath }, std::pair { "biomeHints", &spec.world.biomeHintsPath }, std::pair { "landMask", &spec.world.landMaskPath }, std::pair { "objectProfile", &spec.world.objectProfilePath }, std::pair { "natureMask", &spec.world.natureMaskPath } }) {
			const auto value = world.find(field.first);
			if (value == world.end()) {
				continue;
			}
			if (value->second.type() != json::str_type) {
				error = "World PNG paths must be strings.";
				return false;
			}
			*field.second = wxString::FromUTF8(value->second.get_str());
		}
		const auto highland = world.find("highlandBrush");
		if (highland != world.end()) { if (highland->second.type()!=json::str_type || highland->second.get_str().size()>128 || highland->second.get_str().find('\0')!=std::string::npos) { error="Invalid highland ground brush name."; return false; } spec.world.highlandBrushName=wxString::FromUTF8(highland->second.get_str()); }
		const auto wall = world.find("wallBrush");
		for (const auto& field : { std::pair {"objectSeed", &spec.world.objectSeed}, std::pair {"caveSeed", &spec.world.settings.caveSeed} }) {
			const auto value = world.find(field.first);
			if (value == world.end()) continue;
			if (value->second.type() != json::int_type || value->second.get_int64() < 0 || value->second.get_int64() > UINT32_MAX) { error = "Layer seeds must be unsigned 32-bit integers."; return false; }
			*field.second = uint32_t(value->second.get_int64());
		}
		if (wall != world.end()) {
			if (wall->second.type() != json::str_type) {
				error = "World wallBrush must be a string.";
				return false;
			}
			spec.world.wallBrushName = wxString::FromUTF8(wall->second.get_str());
		}
	}
	if (!validNumbers || spec.reference.blendWeight < 0 || spec.reference.blendWeight > 100 || spec.elevation.maxLevels < 0 || spec.elevation.maxLevels > MAP_MAX_LAYER || spec.world.connectionItemId < 0 || spec.world.connectionItemId > 65535 || spec.region.width <= 0 || spec.region.height <= 0 || spec.region.z < 0 || spec.region.z > MAP_MAX_LAYER || spec.region.originX < 0 || spec.region.originY < 0) {
		error = "Recipe contains invalid field types, region or numeric settings.";
		return false;
	}
	if (!ValidateWorldRecipe(spec, error)) return false;
	if (spec.world.wallBrushName.find(wxUniChar(0)) != wxString::npos || spec.world.wallBrushName.utf8_string().size() > 128) {
		error = "World wall brush must be at most 128 bytes without embedded NUL.";
		return false;
	}

	const auto pathBase = object.find("pathBase");
	bool relative = false;
	if (pathBase != object.end()) {
		if (pathBase->second.type() != json::str_type || (pathBase->second.get_str() != "recipe" && pathBase->second.get_str() != "workingDirectory")) {
			error = "Recipe pathBase must be recipe or workingDirectory.";
			return false;
		}
		relative = pathBase->second.get_str() == "recipe";
	}
	wxFileName recipe(path);
	if (!recipe.MakeAbsolute()) {
		error = "Could not resolve recipe directory.";
		return false;
	}
	for (wxString* value : { &spec.imageMask.imagePath, &spec.imageMask.legendPath, &spec.world.catalogPath, &spec.world.heightmapPath, &spec.world.biomeHintsPath, &spec.world.landMaskPath, &spec.world.objectProfilePath, &spec.world.natureMaskPath }) {
		const std::string bytes = nstr((*value));
		if (value->find(wxUniChar(0)) != wxString::npos || bytes.size() > 32768 || bytes.find('\0') != std::string::npos) {
			error = "Recipe paths must be valid strings of at most 32768 bytes.";
			return false;
		}
		if (relative && !value->empty()) {
			wxFileName file(*value);
			if (!file.MakeAbsolute(recipe.GetPath())) {
				error = "Could not resolve recipe asset path.";
				return false;
			}
			*value = file.GetFullPath();
		}
	}
	result = spec;

	return true;
}
