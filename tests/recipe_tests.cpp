#include "procedural_recipe.h"
#include "mt_rand.h"
#include "world_catalog.h"
#include "world_inputs.h"
#include "world_export.h"
#include "json.h"

#include <wx/filename.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

static void Check(bool condition, const char* message) {
	if (!condition) {
		throw std::runtime_error(message);
	}
}

static void TestRecipes() {
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "rme-world-recipe-test.json";
	const wxString file = wxString::FromUTF8(path.string());
	GenerationSpec original;
	original.source = GenerationSource::WorldPlan;
	original.seed = 0xFFFFFFFFu;
	original.region.originX = 200;
	original.region.originY = 300;
	original.region.width = 128;
	original.region.height = 96;
	original.world.settings.shape = WorldGen::LandShape::Archipelago;
	original.world.settings.seaLevel = 4000;
	original.world.settings.coastRoughness = 80;
	original.world.settings.relief = WorldGen::ReliefStyle::Ridges;
	original.world.settings.biomeDetail = 67;
	original.world.settings.temperatureBias = -3200;
	original.world.settings.moistureBias = 2100;
	original.world.settings.riverWidth = 5;
	original.world.settings.riverCount = 6;
	original.world.settings.settlementCount = 4;
	original.world.settings.settlementAnchors = {{20,20},{80,20},{20,70},{80,70}};
	original.world.settings.diverseSettlements = true;
	original.world.settings.buildingsPerSettlement = 5;
	original.world.settings.buildingLevels = 3;
	original.world.settings.mountainLevels = 3;
	original.world.settings.streetVariation = 37;
	original.world.settings.physicalStairs = true;
	original.world.stairItems = {410,1385,1388,1392,1390};
	original.world.settings.caveDepth = 2;
	original.world.settings.caveEntrances = 5;
	original.world.settings.caveChambers = 12;
	original.world.settings.wildernessCaveEntry = true;
	original.world.settings.mountainPasses = true;
    original.world.settings.terrainAwareLots=true;
	original.world.natureMaskPath = "edit.png";
	original.world.natureFloor = -2;
	original.world.settings.caveFill = 40;
	original.world.settings.roadWidth = 3;
	original.world.settings.maxBridgeSpan = 38;
	original.world.settings.settlementLayout = WorldGen::SettlementLayout::Blocks;
	original.world.connectionItemId = 1387;
	original.world.wallBrushName = "Stone walls";
	original.world.catalogPath = "custom-buildings.json";
	original.world.heightmapPath = "height.png";
	original.world.landMaskPath = "shape.png";
	original.world.objectProfilePath = "objects.json";
	original.world.objectSeed = UINT32_MAX;
	original.world.settings.caveSeed = 0;
	original.world.biomeHintsPath = "biomes.png";
	original.world.protectExisting = false;
	original.imageMask.legendPath = "custom-world.json";
	wxString error;
	auto staggered = original;
	staggered.world.settings.settlementLayout = WorldGen::SettlementLayout::Organic;
	staggered.world.settings.staggeredLots = true;
	GenerationSpec restored;
	Check(ProceduralRecipe::Save(file, staggered, error) && ProceduralRecipe::Load(file, restored, error) &&
		restored.world.settings.staggeredLots && restored.world.settings.settlementLayout == WorldGen::SettlementLayout::Organic,
		"Staggered lots must survive recipe export and reload");
	Check(ProceduralRecipe::Save(file, original, error), "World recipe must save");
	{
		std::ifstream input(path);
		json::mValue root;
		Check(json::read(input, root) && root.get_obj().at("version").get_int() == 5,
			"Older readers must reject bridge recipes instead of replaying them without crossings");
	}
	auto invalidSize = original;
	invalidSize.region.width = 16;
	Check(!ProceduralRecipe::Save(file, invalidSize, error) && !error.empty(),
		"Invalid dimensions must not overwrite a working recipe");
	GenerationSpec loaded;
	Check(ProceduralRecipe::Load(file, loaded, error), "World recipe must load");
	Check(loaded.world.settings.caveChambers==12 && loaded.world.settings.wildernessCaveEntry && loaded.world.settings.mountainPasses && loaded.world.settings.terrainAwareLots && loaded.world.natureMaskPath=="edit.png" && loaded.world.natureFloor==-2,"Place composition and local nature paths round-trip");
	Check(loaded.world.settings.settlementAnchors == original.world.settings.settlementAnchors, "Authored city anchors must round-trip in order");
	Check(loaded.source == original.source && loaded.seed == original.seed, "Full uint32 seed and world source must round-trip");
	Check(loaded.region.originX == 200 && loaded.region.originY == 300 && loaded.region.width == 128 && loaded.region.height == 96, "Target origin and dimensions must round-trip");
	Check(loaded.world.settings.shape == original.world.settings.shape && loaded.world.settings.seaLevel == 4000 && loaded.world.settings.riverCount == 6, "World geography must round-trip");
	Check(loaded.world.settings.coastRoughness == 80 && loaded.world.settings.temperatureBias == -3200 && loaded.world.settings.moistureBias == 2100 && loaded.world.settings.riverWidth == 5, "Coast, climate and river width must round-trip");
	Check(loaded.world.settings.settlementCount == 4 && loaded.world.settings.buildingsPerSettlement == 5 && loaded.world.settings.buildingLevels == 3, "World settlement settings must round-trip");
	Check(loaded.world.settings.diverseSettlements, "Settlement habitat preference must round-trip");
	Check(loaded.world.settings.mountainLevels==3 && loaded.world.settings.streetVariation==37 && loaded.world.settings.physicalStairs && loaded.world.stairItems==original.world.stairItems,"Mountain layers, irregular streets and exact physical stair items must round-trip");
	Check(loaded.world.settings.caveDepth == 2 && loaded.world.settings.caveFill == 40 && loaded.world.settings.roadWidth == 3 && loaded.world.settings.maxBridgeSpan == 38, "Caves and road settings must round-trip");
	Check(loaded.world.settings.settlementLayout == WorldGen::SettlementLayout::Blocks, "City street layout must round-trip");
	Check(loaded.world.settings.caveEntrances == 5, "Surface cave entrance count must round-trip");
	Check(loaded.world.settings.relief == WorldGen::ReliefStyle::Ridges && loaded.world.settings.biomeDetail == 67, "Relief and local biome variation must round-trip");
	Check(loaded.world.connectionItemId == 1387 && loaded.world.wallBrushName == "Stone walls" && !loaded.world.protectExisting, "Client/protection settings must round-trip");
	Check(loaded.world.catalogPath == original.world.catalogPath, "Construction catalog path must round-trip");
	Check(loaded.world.landMaskPath == original.world.landMaskPath && loaded.world.objectProfilePath == original.world.objectProfilePath && loaded.world.objectSeed == original.world.objectSeed && loaded.world.settings.caveSeed == original.world.settings.caveSeed, "Shape, object profiles and independent seeds must round-trip");
	Check(loaded.world.heightmapPath == original.world.heightmapPath && loaded.world.biomeHintsPath == original.world.biomeHintsPath, "World raster paths must round-trip");
	{
		std::ifstream input(path, std::ios::binary);
		const std::string saved((std::istreambuf_iterator<char>(input)), {});
		input.close();
		std::ofstream(path, std::ios::binary) << "\xef\xbb\xbf" << saved;
		Check(ProceduralRecipe::Load(file, loaded, error) && loaded.seed == original.seed, "UTF-8 BOM recipes must preserve their settings");
		auto invalidWall = original;
		invalidWall.world.wallBrushName = wxString::FromUTF8(std::string("stone\0other", 11));
		Check(!ProceduralRecipe::Save(file, invalidWall, error), "Saving a NUL wall binding must fail before truncating its name");
		Check(ProceduralRecipe::Load(file, loaded, error) && loaded.world.wallBrushName == original.world.wallBrushName, "Invalid wall binding must preserve the existing recipe file");
		std::ofstream(path, std::ios::binary) << "{\"legend\":\"" << char(255) << "\"}";
		Check(!ProceduralRecipe::Load(file, loaded, error), "Invalid UTF-8 paths must not silently become blank defaults");
	}
	const auto unicodePath = std::filesystem::temp_directory_path() / std::filesystem::path(u8"rme-world-\u00E7-\u6D4B\u8BD5.json");
	const auto encodedPath = unicodePath.u8string();
	const wxString unicodeFile = wxString::FromUTF8(std::string(encodedPath.begin(), encodedPath.end()));
	Check(ProceduralRecipe::Save(unicodeFile, original, error) && ProceduralRecipe::Load(unicodeFile, loaded, error), "Recipe paths must support Unicode on Windows and Linux");
	std::filesystem::remove(unicodePath);
	for (const char* malformed : {
			 R"({"version":6})", R"({"source":"world","world":{"caveEntrances":17}})", R"({"source":"world","world":{"relief":"unknown"}})", R"({"source":"world","world":{"biomeDetail":101}})", R"({"world":{"wallBrush":"stone\u0000other"}})", "{} trailing", "{} {}", R"({"pathBase":"unknown"})", R"({"legend":"bad\u0000path"})", R"({"world":{"heightmap":"bad\u0000path"}})", R"({"source":false})", R"({"preset":"typo"})", R"({"region":[]})", R"({"seed":1,"useSelection":0})", R"({"referenceWeight":101})", R"({"doodads":{"density":4294967296}})", R"({"doodads":{"enabled":1}})", R"({"pipeline":{"borderize":"yes"}})", R"({"seed":4294967296})", R"({"seed":1.5})",
			 R"({"source":"world","world":{"caveDepth":9}})",
			 R"({"source":"world","world":{"seaLevel":4294967296}})",
			 R"({"source":"world","world":{"shape":"typo"}})",
			 R"({"source":"world","world":{"protectExisting":0}})",
			 R"({"source":"world","world":{"diverseSettlements":1}})",
			 R"({"source":"world","world":{"wallBrush":false}})",
			 R"({"region":{"width":4294967296}})", R"({"world":null})", R"({"world":{"algorithmVersion":99}})", R"({"world":{"heightmap":42}})", R"({"world":{"objectSeed":-1}})", R"({"world":{"caveSeed":4294967296}})", R"({"world":{"caveSeed":1.5}})", R"({"world":{"landMask":42}})", R"({"world":{"objectProfile":false}})", R"({"world":{"settlementAnchors":{}}})", R"({"world":{"settlements":1,"settlementAnchors":[{"x":1.5,"y":12}]}})", R"({"source":"world","world":{"settlements":1,"settlementAnchors":[{"x":5000,"y":12}]}})", R"({"world":{"settlementAnchors":[{"x":12}]}})" }) {
		std::ofstream output(path);
		output << malformed;
		output.close();
		GenerationSpec before;
		before.seed = 12345;
		Check(!ProceduralRecipe::Load(file, before, error), "Malformed recipe must fail");
		Check(before.seed == 12345, "Failed load must leave caller configuration intact");
	}
	{
		std::ofstream output(path);
		output << R"({"version":3,"seed":-1})";
		output.close();
		Check(ProceduralRecipe::Load(file, loaded, error) && loaded.seed == 0xFFFFFFFFu, "Legacy signed uint32 seeds must stay compatible");
	}
	for (const char* example : { "example_forest.json", "example_village_forest.json", "example_desert_village.json", "example_training_ground.json" }) {
		Check(ProceduralRecipe::Load("data/procedural/recipes/" + wxString::FromUTF8(example), loaded, error), "Existing v3 recipes must remain loadable");
	}
	for (const char* example : { "example_continent.json", "example_world_layers.json", "example_city_blocks.json", "example_ridged_continent.json", "example_large_continent_1098.json", "example_balanced_city.json", "example_layered_town.json" }) {
		Check(ProceduralRecipe::Load("data/procedural/recipes/" + wxString::FromUTF8(example), loaded, error) && loaded.source == GenerationSource::WorldPlan, "Bundled world recipes must load");
	}
	std::filesystem::remove(path);
}

static void TestRelativeRecipes() {
	const auto root = std::filesystem::temp_directory_path() / ("rme-recipe-paths-" + std::to_string(wxGetProcessId()));
	const auto source = root / "source", moved = root / "moved";
	std::filesystem::create_directories(source / "assets");
	std::filesystem::create_directories(moved / "assets");
	auto wxPath = [](const std::filesystem::path& path) {const auto text=path.u8string();return wxString::FromUTF8(std::string(text.begin(),text.end())); };
	GenerationSpec spec;
	spec.source = GenerationSource::WorldPlan;
	spec.world.heightmapPath = wxPath(source / "assets" / "height.png");
	spec.world.landMaskPath = wxPath(source / "assets" / "shape.png");
	spec.world.objectProfilePath = wxPath(source / "assets" / "objects.json");
	spec.world.biomeHintsPath = wxPath(source / "assets" / "biomes.png");
	spec.world.catalogPath = wxPath(source / "assets" / "buildings.json");
	spec.imageMask.legendPath = wxPath(source / "assets" / "legend.json");
	spec.imageMask.imagePath = wxPath(source / "assets" / "reference.png");
	wxString error;
	const auto recipe = source / "recipe.json";
	Check(ProceduralRecipe::Save(wxPath(recipe), spec, error, ProceduralRecipe::PathMode::RelativeToRecipe), "Recipe-relative save must succeed");
	{
		std::ifstream file(recipe);
		json::mValue root;
		Check(json::read(file, root) && root.get_obj().at("version").get_int() == 4,
			"Recipes without bridges must stay compatible with version 4 readers");
		Check(root.get_obj().at("pathBase").get_str() == "recipe" && root.get_obj().at("world").get_obj().at("heightmap").get_str() == "assets/height.png", "Relative saves must mark their base and avoid machine-specific absolute paths for neighboring assets");
	}
	std::filesystem::copy_file(recipe, moved / "recipe.json", std::filesystem::copy_options::overwrite_existing);
	GenerationSpec loaded;
	Check(ProceduralRecipe::Load(wxPath(moved / "recipe.json"), loaded, error), "Moved recipe must load independently of process working directory");
	Check(loaded.world.landMaskPath == wxPath(moved / "assets" / "shape.png") && loaded.world.objectProfilePath == wxPath(moved / "assets" / "objects.json") && loaded.world.heightmapPath == wxPath(moved / "assets" / "height.png") && loaded.world.biomeHintsPath == wxPath(moved / "assets" / "biomes.png") && loaded.world.catalogPath == wxPath(moved / "assets" / "buildings.json") && loaded.imageMask.legendPath == wxPath(moved / "assets" / "legend.json") && loaded.imageMask.imagePath == wxPath(moved / "assets" / "reference.png"), "Every asset path must resolve against the moved recipe directory");
	std::ifstream beforeFile(recipe);
	const std::string before((std::istreambuf_iterator<char>(beforeFile)), {});
	beforeFile.close();
	spec.world.heightmapPath = wxString::FromUTF8(std::string("bad\0path", 8));
	Check(!ProceduralRecipe::Save(wxPath(recipe), spec, error, ProceduralRecipe::PathMode::RelativeToRecipe), "Embedded NUL paths must fail before replacing an existing recipe");
	std::ifstream afterFile(recipe);
	const std::string after((std::istreambuf_iterator<char>(afterFile)), {});
	afterFile.close();
	Check(before == after, "Failed recipe validation must preserve the original file");
	std::filesystem::remove(recipe);
	std::filesystem::remove(moved / "recipe.json");
	std::filesystem::remove(source / "assets");
	std::filesystem::remove(moved / "assets");
	std::filesystem::remove(source);
	std::filesystem::remove(moved);
	std::filesystem::remove(root);
}

static void TestScopedRandom() {
	mt_seed(42);
	const auto state = mt_capture_state();
	unsigned long first = 0;
	{
		ScopedMTRandom outer(1337);
		first = mt_randi();
		const auto outerState = mt_capture_state();
		{
			ScopedMTRandom inner(7);
			for (int i = 0; i < 1000; ++i) {
				mt_randi();
			}
		}
		const auto restored = mt_capture_state();
		Check(outerState.values == restored.values && outerState.index == restored.index, "Nested random scopes must restore state");
	}
	const auto restored = mt_capture_state();
	Check(state.values == restored.values && state.index == restored.index, "Brush scope must preserve editor global RNG");
	{
		ScopedMTRandom repeat(1337);
		Check(mt_randi() == first, "Scoped brush seed must reproduce selection");
	}
}

static void TestCatalogJson() {
	WorldGen::BlueprintCatalog catalog;
	std::string error;
	Check(WorldGen::LoadBlueprintCatalog("data/procedural/buildings.json", catalog, error), "Bundled construction catalog must load");
	Check(catalog.size() == WorldGen::DefaultBlueprints().size(), "Bundled and built-in catalogs must contain the same templates");
	for (size_t i = 0; i < catalog.size(); ++i) {
		Check(catalog[i].id == WorldGen::DefaultBlueprints()[i].id && catalog[i].rows == WorldGen::DefaultBlueprints()[i].rows && catalog[i].upperRows == WorldGen::DefaultBlueprints()[i].upperRows, "Data catalog must match the fallback used without client files");
	}
	const auto path = std::filesystem::temp_directory_path() / ("rme-world-catalog-" + std::to_string(wxGetProcessId()) + ".json");
	Check(WorldGen::LoadBlueprintCatalog("data/procedural/layered_buildings.json", catalog, error) && catalog[0].upperFloors.size() == 2, "Explicit upper floor arrays must parse from the bundled layered catalog");
	for (const char* floors : { "false", "[]", "[[]]", "[[1,2,3,4,5]]", "[null]", "[[\"#####\",\"#a.b#\",\"#...#\",\"#####\"]]" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"layered\",\"maxLevels\":2,\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"upperFloors\":" << floors << "}]}";
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error) && catalog[0].upperFloors.size() == 2, "Malformed upper floor arrays must fail without replacing the previous catalog");
	}
	{
		std::ifstream input("data/procedural/buildings.json", std::ios::binary);
		const std::string saved((std::istreambuf_iterator<char>(input)), {});
		std::ofstream(path, std::ios::binary) << "\xef\xbb\xbf" << saved;
		Check(WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "UTF-8 BOM construction catalogs must load");
		std::ofstream(path, std::ios::binary) << saved << "{}";
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "A second JSON document must not be silently ignored");
	}
	for (const char* invalid : {
			 R"({"version":2,"templates":[]})", R"({"version":1,"templates":[false]})",
			 R"({"version":1,"templates":[{"id":"bad","rows":"not an array"}]})",
			 R"({"version":1,"templates":[{"id":"bad","weight":4294967296,"rows":[]}]})",
			 R"({"version":1,"templates":[{"id":"bad","rotate":1,"rows":[]}]})" }) {
		std::ofstream file(path);
		file << invalid;
		file.close();
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Malformed construction catalog must fail");
		Check(catalog.size() == WorldGen::DefaultBlueprints().size(), "Failed catalog load must preserve the caller catalog");
	}
	for (const char* objects : { R"([{"x":2,"y":2,"brush":"table","placementRadius":2}])", R"([{"x":2,"y":2,"floor":1,"required":true,"brushes":["n","e","s","w"]}])" }) {
		std::ofstream file(path);
		file << "{\"version\":1,\"templates\":[{\"id\":\"furnished\",\"maxLevels\":2,\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"objects\":" << objects << "}]}";
		file.close();
		Check(WorldGen::LoadBlueprintCatalog(path.string(), catalog, error) && catalog[0].objects.size() == 1, "Furniture JSON must load both singular and orientation brush forms");
	}
	for (const char* objects : { R"([{"x":2,"y":2}])", R"([{"x":2,"y":2,"brush":7}])", R"([{"x":4294967296,"y":2,"brush":"table"}])", R"([{"x":2,"y":2,"required":1,"brush":"table"}])", R"([{"x":2,"y":2,"brush":"table","brushes":["n","e","s","w"]}])", R"([{"x":2,"y":2,"brushes":["n","e"]}])" }) {
		std::ofstream file(path);
		file << "{\"version\":1,\"templates\":[{\"id\":\"furnished\",\"maxLevels\":2,\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"objects\":" << objects << "}]}";
		file.close();
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Malformed furniture data must fail atomically");
	}
	for (const char* materials : { R"({"floor":"wooden floor","wall":"stone"})", R"({"floor":"wooden floor"})", R"({"wall":"stone"})" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"styled\",\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"materials\":" << materials << "}]}";
		Check(WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Partial/exact template materials must parse");
	}
	for (const char* materials : { "false", R"({"floor":0})", R"({"floor":""})", R"({"wall":[]})" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"styled\",\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"materials\":" << materials << "}]}";
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Malformed template material bindings must fail atomically");
	}

	for (const char* materials : { R"([{}])", R"([{}, {"floor":"wooden floor","wall":"stone wall"}])" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"styled\",\"maxLevels\":2,\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"floorMaterials\":" << materials << "}]}";
		Check(WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Partial per-floor material arrays must parse");
	}
	for (const char* materials : { "false", "[]", "[7]", R"([{"floor":0}])", R"([{"wall":""}])", "[{},{},{}]" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"styled\",\"maxLevels\":2,\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"],\"floorMaterials\":" << materials << "}]}";
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Malformed per-floor materials must fail");
	}

	for (const char* metadata : { R"("role":"civic","maxPerSettlement":1)", R"("role":"residential","maxPerSettlement":0)", R"("minPerSettlement":2,"maxPerSettlement":2)" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"role\",\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"]," << metadata << "}]}";
		Check(WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Role and per-town template caps must parse");
	}
	for (const char* metadata : { R"("role":4)", R"("role":"")", R"("maxPerSettlement":-1)", R"("maxPerSettlement":65)", R"("maxPerSettlement":true)", R"("minPerSettlement":-1)", R"("minPerSettlement":65)", R"("minPerSettlement":true)", R"("minPerSettlement":1.5)", R"("minPerSettlement":2,"maxPerSettlement":1)" }) {
		std::ofstream(path) << "{\"version\":1,\"templates\":[{\"id\":\"role\",\"rows\":[\"#####\",\"#a.b#\",\"#...#\",\"#...#\",\"##+##\"]," << metadata << "}]}";
		Check(!WorldGen::LoadBlueprintCatalog(path.string(), catalog, error), "Malformed role/quota metadata must fail atomically");
	}

	std::filesystem::remove(path);
}

static void TestDiagnostics() {
	WorldGen::Settings settings;
	settings.width = settings.height = 64;
	settings.caveDepth = 1;
	WorldGen::Plan plan;
	std::string error;
	Check(WorldGen::Build(settings, plan, error), "Diagnostic fixture must build");
	plan.warnings.push_back("Quote \" and slash \\ and newline\n and tab\t");
	const auto prefix = std::filesystem::temp_directory_path() / std::filesystem::path(u8"rme-world-export-\u00E7");
	const auto encoded = prefix.u8string();
	const std::string path(encoded.begin(), encoded.end());
	Check(WorldGen::ExportDiagnostics(plan, path, error), "Diagnostics must support Unicode filenames");
	std::ifstream file(std::filesystem::u8path(path + ".json"));
	json::mValue root;
	Check(json::read(file, root) && root.type() == json::obj_type, "Diagnostic manifest must be valid JSON, including escaped warnings");
	Check(root.get_obj().at("algorithmVersion").get_int() == WorldGen::AlgorithmVersion, "Manifest must identify the planner algorithm");
	Check(root.get_obj().at("fingerprint").get_str() == std::to_string(WorldGen::Fingerprint(plan)), "Manifest must preserve the complete 64-bit plan fingerprint without JSON rounding");
	Check(root.get_obj().at("warnings").get_array().back().get_str() == plan.warnings.back(), "Diagnostic strings must round-trip control characters");
	Check(root.get_obj().at("layers").get_array().size() == plan.layers.size() && root.get_obj().at("verticalLinks").get_array().size() == plan.links.size(), "Manifest must describe every floor and travel edge");
	for (const auto& layer : plan.layers) {
		const auto pathLayer = std::filesystem::u8path(path + "_z" + std::to_string(layer.offsetZ) + ".ppm");
		Check(std::filesystem::file_size(pathLayer) > layer.cells.size() * 3, "Each terrain diagnostic must include all raster cells");
		std::filesystem::remove(pathLayer);
	}
	file.close();
	std::filesystem::remove(std::filesystem::u8path(path + ".json"));
	plan.layers.clear();
	Check(!WorldGen::ExportDiagnostics(plan, path, error), "Invalid plans must fail before diagnostic output");
}

static void TestWorldInputs() {
	WorldGen::GeographyInput input;
	wxString error;
	wxImage image(2, 2);
	image.InitAlpha();
	image.SetAlpha(0, 0, 255);
	image.SetAlpha(1, 0, 255);
	image.SetAlpha(0, 1, 255);
	image.SetAlpha(1, 1, 0);
	image.SetRGB(0, 0, 0, 0, 0);
	image.SetRGB(1, 0, 255, 255, 255);
	image.SetRGB(0, 1, 128, 128, 128);
	image.SetRGB(1, 1, 43, 200, 99);
	Check(WorldGen::DecodeHeightmap(image, 4, 4, input, error), "Grayscale source with transparent procedural holes must load");
	Check(input.elevation[0] == 0 && input.elevation[3] == 10000 && input.elevation[12] == 5020 && input.elevation[15] == 65535, "Raster sampling must preserve endpoints and transparent holes");
	const auto before = input.elevation;
	image.SetAlpha(0, 0, 128);
	Check(!WorldGen::DecodeHeightmap(image, 1, 1, input, error) && input.elevation == before, "Partial alpha must fail without changing input");
	image.SetAlpha(0, 0, 255);
	image.SetRGB(0, 0, 0, 1, 0);
	Check(!WorldGen::DecodeHeightmap(image, 1, 1, input, error), "Colored heightmaps must fail");
	for (int y = 0; y < 2; ++y) {
		for (int x = 0; x < 2; ++x) {
			uint32_t color = WorldGen::TerrainColor(WorldGen::Terrain::Forest);
			image.SetRGB(x, y, color >> 16, (color >> 8) & 255, color & 255);
		}
	}
	Check(WorldGen::DecodeBiomeHints(image, 4, 4, input, error) && input.biomes[0] == WorldGen::Terrain::Forest && input.biomes[15] == WorldGen::Terrain::Void, "Biome palette must preserve categories and alpha");
	image.SetRGB(1, 0, 1, 2, 3);
	Check(!WorldGen::DecodeBiomeHints(image, 1, 1, input, error), "Downsampling cannot conceal unknown source colors");
	image.SetRGB(0, 0, 0, 0, 0);
	image.SetRGB(1, 0, 255, 255, 255);
	image.SetRGB(0, 1, 0, 0, 0);
	Check(WorldGen::DecodeLandMask(image, 4, 4, input, error), "Black/white mask with transparent procedural pixels must decode");
	Check(input.landMask[0] == 0 && input.landMask[3] == 1 && input.landMask[15] == -1, "Categorical mask resampling must preserve ocean, land and procedural holes");
	const auto savedMask = input.landMask;
	image.SetRGB(0, 0, 128, 128, 128);
	Check(!WorldGen::DecodeLandMask(image, 1, 1, input, error) && input.landMask == savedMask, "Gray mask pixels must fail even when downsampled away");
	input.landMask.clear();
	WorldGen::Settings settings;
	settings.width = settings.height = 32;
	settings.riverCount = 0;
	settings.settlementCount = 0;
	input.elevation.assign(1024, 6000);
	input.biomes.assign(1024, WorldGen::Terrain::Desert);
	WorldGen::Plan plan;
	std::string message;
	Check(WorldGen::Build(settings, plan, message, nullptr, &input), "Raster constrained plan must build");
	Check(plan.FindLayer(0)->cells[16 * 32 + 16].terrain == WorldGen::Terrain::Desert, "Dry biome hints must override procedural climate");
	Check(plan.FindLayer(0)->cells[0].terrain == WorldGen::Terrain::Ocean, "Ocean boundary must survive dry input pixels");
	Check(WorldGen::Validate(plan).valid, "Raster constrained plan must preserve world invariants");
	input.elevation[500] = 12000;
	Check(!WorldGen::Build(settings, plan, message, nullptr, &input), "Out of range elevations must fail");
	input.elevation.clear();
	input.biomes.assign(1024, WorldGen::Terrain::Road);
	Check(!WorldGen::Build(settings, plan, message, nullptr, &input), "Infrastructure cannot masquerade as a natural biome hint");
	const auto path = std::filesystem::temp_directory_path() / "rme-world-invalid.png";
	{
		std::ofstream file(path, std::ios::binary);
		file << "not a PNG";
	}
	wxImage loaded;
	Check(!WorldGen::LoadWorldPNG(wxString::FromUTF8(path.string()), loaded, error), "Invalid PNG signature must fail before decode");
	std::filesystem::remove(path);
}

static void TestEditableInputs() {
	WorldGen::Settings settings;
	settings.width = settings.height = 32;
	settings.settlementCount = settings.buildingsPerSettlement = settings.riverCount = 0;
	WorldGen::Plan plan;
	std::string message;
	Check(WorldGen::Build(settings, plan, message), "Editable-input fixture must build");
	auto& cells = plan.FindLayer(0)->cells;
	for (size_t i = 0; i < cells.size(); ++i) cells[i].elevation = uint16_t((i * 73) % 10001);
	for (int i = int(WorldGen::Terrain::Beach); i <= int(WorldGen::Terrain::Mountain); ++i) cells[size_t(i)].terrain = WorldGen::Terrain(i);
	wxImage heightmap, hints;
	wxString error;
	Check(WorldGen::EncodeGeographyInputs(plan, heightmap, hints, error), "Editable PNG images must encode");
	WorldGen::GeographyInput decoded;
	Check(WorldGen::DecodeHeightmap(heightmap, 32, 32, decoded, error) && WorldGen::DecodeBiomeHints(hints, 32, 32, decoded, error), "Encoded images must pass the strict production decoders");
	for (size_t i = 0; i < cells.size(); ++i) {
		const auto& cell = cells[i];
		Check(std::abs(int(decoded.elevation[i]) - int(cell.elevation)) <= 20, "8-bit elevation quantization must remain within 20 normalized units");
		const bool natural = cell.terrain >= WorldGen::Terrain::Beach && cell.terrain <= WorldGen::Terrain::Mountain;
		Check(decoded.biomes[i] == (natural ? cell.terrain : WorldGen::Terrain::Void), "Only natural terrain belongs in editable biome hints; water and infrastructure must remain transparent");
	}
	const auto prefix = std::filesystem::temp_directory_path() / (std::filesystem::path(u8"rme-editable-\u00e7-").native() + std::filesystem::path(std::to_string(wxGetProcessId())).native());
	const auto utf8 = prefix.u8string();
	wxString heightPath, biomePath, maskPath, naturePath;
	Check(WorldGen::ExportGeographyInputs(plan, wxString::FromUTF8(std::string(utf8.begin(), utf8.end())), heightPath, biomePath, error, &maskPath, &naturePath), "Editable PNG files must save to Unicode paths");
	wxImage reopened;
	WorldGen::GeographyInput replay;
	Check(WorldGen::LoadWorldPNG(heightPath, reopened, error) && WorldGen::DecodeHeightmap(reopened, 32, 32, replay, error), "Saved editable heightmap must reload");
	Check(WorldGen::LoadWorldPNG(biomePath, reopened, error) && WorldGen::DecodeBiomeHints(reopened, 32, 32, replay, error), "Saved biome alpha/palette must reload");
	Check(WorldGen::LoadWorldPNG(maskPath, reopened, error) && WorldGen::DecodeLandMask(reopened, 32, 32, replay, error), "Exported coastline PNG must pass strict input decoding");
	for (size_t i = 0; i < cells.size(); ++i) Check(replay.landMask[i] == (cells[i].terrain == WorldGen::Terrain::Ocean ? 0 : 1), "Exported mask must preserve the planned ocean outline");
	std::vector<uint8_t> nature;
	Check(WorldGen::LoadWorldPNG(naturePath,reopened,error) && WorldGen::DecodeNatureMask(reopened,32,32,nature,error) && std::count(nature.begin(),nature.end(),uint8_t(1))==0,"Exported nature authoring template preserves every tile until painted");
	std::filesystem::remove(std::filesystem::u8path(nstr(naturePath)));
	std::filesystem::remove(std::filesystem::u8path(nstr(maskPath)));
	Check(decoded.elevation == replay.elevation && decoded.biomes == replay.biomes, "PNG encoding must preserve every editable sample and transparent hole");
	std::filesystem::remove(std::filesystem::u8path(nstr(heightPath)));
	std::filesystem::remove(std::filesystem::u8path(nstr(biomePath)));
	auto invalid = plan;
	invalid.FindLayer(0)->cells[0].elevation = 10001;
	const auto before = heightmap.GetRed(0, 0);
	Check(!WorldGen::EncodeGeographyInputs(invalid, heightmap, hints, error) && heightmap.GetWidth() == 32 && heightmap.GetRed(0, 0) == before, "Failed encoding must preserve the caller's images");
}


static void TestAuthoredPlazaExport() {
	using namespace WorldGen;
	WorldGen::Settings settings;
	settings.width = settings.height = 64;
	settings.riverCount = settings.buildingsPerSettlement = 0;
	settings.settlementCount = 1;
	settings.settlementAnchors = {{32, 32}};
	GeographyInput source, decoded;
	source.elevation.assign(64 * 64, 8000);
	source.biomes.assign(64 * 64, Terrain::Void);
	for (int y = 28; y <= 36; ++y)
		for (int x = 28; x <= 36; ++x) source.biomes[y * 64 + x] = Terrain::Forest;
	source.biomes[0] = Terrain::Forest; // The ocean boundary takes precedence.
	std::string problem;
	Plan plan, replay;
	Check(Build(settings, plan, problem, nullptr, &source) && plan.FindLayer(0)->cells[32 * 64 + 32].terrain == Terrain::Plaza,
		"The forest hint must support an anchored plaza above the mountain threshold");
	wxImage height, biomes;
	wxString error;
	Check(EncodeGeographyInputs(plan, height, biomes, error) &&
		DecodeHeightmap(height, 64, 64, decoded, error) && DecodeBiomeHints(biomes, 64, 64, decoded, error),
		"Reopen the editable highland images");
	Check(decoded.biomes[0] == Terrain::Void && decoded.biomes[32 * 64 + 32] == Terrain::Forest,
		"Keep the authored ground beneath the plaza and ignore hints over open water");
	Check(Build(settings, replay, problem, nullptr, &decoded) && Fingerprint(replay) == Fingerprint(plan),
		"Rebuilding the highland plaza from editable PNGs must preserve its footprint");
	auto invalid = plan;
	invalid.appliedBiomeHints[0] = Terrain::Plaza;
	Check(!EncodeGeographyInputs(invalid, height, biomes, error), "Reject invalid authored categories");
	invalid.appliedBiomeHints.pop_back();
	Check(!EncodeGeographyInputs(invalid, height, biomes, error), "Reject truncated authored categories");
	const auto fingerprint = Fingerprint(plan);
	plan.appliedBiomeHints.clear();
	Check(Fingerprint(plan) == fingerprint && EncodeGeographyInputs(plan, height, biomes, error) &&
		biomes.GetAlpha(32, 32) == 0, "Without authored hints, infrastructure stays transparent and fingerprints are unchanged");
	decoded.biomes[32 * 64 + 32] = Terrain::Void;
	Check(!Build(settings, replay, problem, nullptr, &decoded), "Removing the hint must restore the unbuildable mountain");
}

static void TestIslandExport() {
	WorldGen::Settings settings;
	settings.width = settings.height = 128;
	settings.riverCount = settings.buildingsPerSettlement = 0;
	settings.settlementCount = 2;
	settings.settlementAnchors = {{32, 64}, {96, 64}};
	settings.maxBridgeSpan = 9;
	WorldGen::GeographyInput source, input;
	source.elevation.assign(128 * 128, 6000);
	source.biomes.assign(128 * 128, WorldGen::Terrain::Grass);
	for (int y = 0; y < 128; ++y) for (int x = 60; x <= 68; ++x) source.elevation[y * 128 + x] = 1000;
	WorldGen::Plan plan;
	std::string problem;
	Check(WorldGen::Build(settings, plan, problem, nullptr, &source) && WorldGen::Validate(plan).settlementRoadNetworks == 1,
		"Plan a single crossing over the ocean strip");
	const auto prefix = wxFileName(wxFileName::GetTempDir(), "rme-shores-" + std::to_string(wxGetProcessId())).GetFullPath();
	wxString height, biomes, land, error;
	wxImage mask;
	Check(WorldGen::ExportGeographyInputs(plan, prefix, height, biomes, error, &land) &&
		WorldGen::LoadWorldPNG(land, mask, error) && WorldGen::DecodeLandMask(mask, 128, 128, input, error), "Reopen editable island mask");
	wxImage raster;
	Check(WorldGen::LoadWorldPNG(height, raster, error) && WorldGen::DecodeHeightmap(raster, 128, 128, input, error) &&
		WorldGen::LoadWorldPNG(biomes, raster, error) && WorldGen::DecodeBiomeHints(raster, 128, 128, input, error),
		"Replay the exported elevation and biome hints together with the mask");
	for (const auto& file : { height, biomes, land }) wxRemoveFile(file);
	for (int y = 0; y < 128; ++y) {
		Check(input.landMask[y * 128 + 64] == 0, "Water under a deck must remain ocean in the land PNG");
		Check(input.biomes[y * 128 + 64] == WorldGen::Terrain::Void, "A deck must not expose a dry hint over water");
	}
	Check(WorldGen::Build(settings, plan, problem, nullptr, &input) && WorldGen::Validate(plan).settlementRoadNetworks == 1,
		"The bridge is repeatable after export");
	settings.maxBridgeSpan = 0;
	Check(WorldGen::Build(settings, plan, problem, nullptr, &input) && WorldGen::Validate(plan).settlementRoadNetworks == 2,
		"Disabling bridges after PNG export must restore the channel");
}

static void TestLocalNatureRecipe() {
	const auto root = std::filesystem::temp_directory_path() / ("rme-local-mask-" + std::to_string(wxGetProcessId()));
	const auto assets = root / "assets";
	std::filesystem::create_directories(assets);
	auto wxPath = [](const std::filesystem::path& path) {
		const auto utf8 = path.u8string();
		return wxString::FromUTF8(std::string(utf8.begin(), utf8.end()));
	};
	const auto prefix = wxPath(root / std::filesystem::path(u8"edi\u00e7\u00e3o"));
	const auto output = prefix + "_editable-recipe.json";
	const auto mask = prefix + "_nature.png";
	GenerationSpec spec;
	spec.source = GenerationSource::WorldPlan;
	spec.useSelection = true;
	spec.region.originX = 42;
	spec.region.originY = 98;
	auto& settings = spec.world.settings;
	settings.width = spec.region.width = 64;
	settings.height = spec.region.height = 48;
	settings.seed = spec.seed = 0xFFFFFFFFu;
	settings.settlementCount = settings.buildingsPerSettlement = settings.riverCount = 0;
	settings.caveDepth = 1;
	WorldGen::Plan plan;
	std::string problem;
	Check(WorldGen::Build(settings, plan, problem), "Local mask fixture must build with a cave layer");
	wxString error;
	GenerationSpec loaded;
	Check(ProceduralRecipe::ExportEditableWorld(output, prefix, spec, plan, error) && ProceduralRecipe::Load(output, loaded, error),
		"World export must still provide an editable recipe without a painted mask");
	Check(!loaded.useSelection && loaded.world.natureMaskPath.empty() && loaded.world.protectExisting && loaded.world.heightmapPath == prefix + "_heightmap.png",
		"A new world's blank mask template must remain unbound");
	Check(!ProceduralRecipe::ExportEditableWorld(output, prefix, loaded, plan, error),
		"A full export must not replace its own geography inputs");
	Check(!ProceduralRecipe::ExportEditableWorld(mask, prefix, spec, plan, error),
		"The recipe and its blank nature template need distinct destinations");
	const auto directory = wxPath(assets);
	for (const auto* name : { "world_legend.json", "buildings.json", "biome_doodads.json", "default_legend.json", "ice_legend.json", "sidecar.json" }) {
		Check(!ProceduralRecipe::CheckEditorOutput(wxPath(assets / name), directory, spec, {}, {}, error) && !error.empty(),
			"Editor defaults must be protected even with blank input paths");
	}
	Check(ProceduralRecipe::CheckEditorOutput(wxPath(root / "buildings.json"), directory, spec, {}, {}, error),
		"An unrelated directory may use the same filename");
	Check(ProceduralRecipe::CheckEditorOutput(output, directory, spec, {}, {}, error) &&
		!ProceduralRecipe::CheckEditorOutput(output, directory, spec, output, mask, error) &&
		!ProceduralRecipe::CheckEditorOutput(mask, directory, spec, output, mask, error),
		"Save may update a recipe, but preview exports must preserve it and the original mask");
	auto collisions = spec;
	collisions.world.catalogPath = output;
	Check(!ProceduralRecipe::Save(output, collisions, error), "Saving a recipe must not replace a source catalog");

	spec.world.heightmapPath = wxPath(assets / "height.png");
	spec.world.biomeHintsPath = wxPath(assets / "biomes.png");
	spec.world.landMaskPath = wxPath(assets / "shape.png");
	spec.world.natureFloor = 1;
	spec.world.objectSeed = 701u;
	spec.world.protectExisting = false;
	spec.world.natureMask.assign(size_t(settings.width) * settings.height, 0);
	spec.world.natureMask[17] = spec.world.natureMask.back() = 1;
	Check(!ProceduralRecipe::Save(output, spec, error) && !error.empty() && ProceduralRecipe::Load(output, loaded, error) && loaded.world.protectExisting,
		"Ordinary saving must reject a volatile mask before replacing the old recipe");
	Check(ProceduralRecipe::ExportEditableWorld(output, prefix, spec, plan, error) && ProceduralRecipe::Load(output, loaded, error),
		"A painted local scope must survive editable export and reload");
	Check(loaded.world.natureMaskPath == mask && loaded.world.natureFloor == 1 && loaded.seed == spec.seed &&
		loaded.world.objectSeed == spec.world.objectSeed && !loaded.world.protectExisting &&
		!loaded.useSelection && loaded.region.originX == 42 && loaded.region.originY == 98 &&
		loaded.region.width == 64 && loaded.region.height == 48 && loaded.region.z == spec.region.z,
		"The local snapshot must freeze its original bounds, floor, protection and seeds");
	Check(loaded.world.heightmapPath == spec.world.heightmapPath && loaded.world.biomeHintsPath == spec.world.biomeHintsPath &&
		loaded.world.landMaskPath == spec.world.landMaskPath, "Local replay must not switch to rasterized plan outputs");
	wxImage image;
	std::vector<uint8_t> decoded;
	auto checkMask = [&]() {
		Check(WorldGen::LoadWorldPNG(mask, image, error) && WorldGen::DecodeNatureMask(image, settings.width, settings.height, decoded, error) &&
			decoded == spec.world.natureMask, "Every painted and preserved pixel must survive export");
	};
	checkMask();
	auto bad = spec;
	bad.world.natureMask.pop_back();
	Check(!ProceduralRecipe::SaveLocalNature(output, mask, bad, plan, error), "A wrong-sized local mask must not replace the PNG");
	bad.world.natureMask.clear();
	bad.world.natureMaskPath = mask;
	Check(!ProceduralRecipe::ExportEditableWorld(output, prefix, bad, plan, error), "An unresolved mask must never fall back to whole-world export");
	bad = spec;
	bad.world.natureFloor = 5;
	Check(!ProceduralRecipe::SaveLocalNature(output, mask, bad, plan, error), "A missing local floor must be rejected");
	bad = spec;
	bad.world.heightmapPath = mask;
	Check(!ProceduralRecipe::SaveLocalNature(output, mask, bad, plan, error), "The local mask must not overwrite an original geography input");
	bad = spec;
	bad.world.natureMaskPath = mask;
	bad.world.natureMask[100] = 1;
	Check(!ProceduralRecipe::SaveLocalNature(output, mask, bad, plan, error), "Local export must not replace its original nature mask");
	Check(!ProceduralRecipe::Save(output, bad, error), "A selection must not move a saved mask to different bounds");
#ifdef _WIN32
	// Deny deletion of the JSON, while allowing sibling temp files and PNGs.
	// Publication has to restore an existing mask and remove a new orphan.
	{
		const auto fresh = prefix + "_new.png";
		bad.world.natureMaskPath.clear();
		auto locked = CreateFileW(output.wc_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		Check(locked != INVALID_HANDLE_VALUE, "Lock the old recipe for the PNG rollback test");
		wxLogNull quiet;
		const bool replaced = ProceduralRecipe::SaveLocalNature(output, mask, bad, plan, error);
		const bool created = ProceduralRecipe::SaveLocalNature(output, fresh, bad, plan, error);
		CloseHandle(locked);
		Check(!replaced && !created && !wxFileExists(fresh), "A locked JSON must not publish a new companion PNG");
		Check(ProceduralRecipe::Load(output, loaded, error) && loaded.world.natureMaskPath == mask, "A locked recipe must remain readable");
	}
#endif
	checkMask();
	spec.world.natureMaskPath = wxPath(assets / "old-mask.png");
	spec.world.protectExisting = true;
	spec.world.natureMask[100] = 1;
	Check(ProceduralRecipe::SaveLocalNature(output, mask, spec, plan, error) && ProceduralRecipe::Load(output, loaded, error) &&
		loaded.world.protectExisting && loaded.world.natureMaskPath == mask, "Save local recipe must snapshot a loaded mask and preserve protection");
	checkMask();
	for (const auto& file : { output, mask, prefix + "_heightmap.png", prefix + "_biomes.png", prefix + "_land.png" }) {
		std::filesystem::remove(std::filesystem::u8path(nstr(file)));
	}
	std::filesystem::remove(assets);
	std::filesystem::remove(root);
}

static void TestNatureMask() {
	wxImage image(32,32);image.SetRGB(wxRect(0,0,32,32),0,0,0);image.InitAlpha();
	image.SetRGB(4,5,255,255,255);image.SetRGB(6,7,255,255,255);image.SetAlpha(6,7,0);
	std::vector<uint8_t> mask;wxString error;
	Check(WorldGen::DecodeNatureMask(image,32,32,mask,error) && mask[5*32+4]==1 && mask[7*32+6]==0,"White selects; black and transparent preserve");
	const auto before=mask;image.SetAlpha(4,5,128);
	Check(!WorldGen::DecodeNatureMask(image,32,32,mask,error) && mask==before,"Partial mask alpha fails without mutating the caller");
	image.SetAlpha(4,5,255);image.SetRGB(4,5,255,0,0);
	Check(!WorldGen::DecodeNatureMask(image,32,32,mask,error) && mask==before,"Unrecognized selection colors fail atomically");
	Check(!WorldGen::DecodeNatureMask(image,64,64,mask,error),"Nature masks cannot be resized and accidentally affect another area");
}

int main() {
	try {
		TestNatureMask();
		TestLocalNatureRecipe();
		TestAuthoredPlazaExport();
		TestIslandExport();
		TestDiagnostics();
		TestWorldInputs();
		TestEditableInputs();
		TestRelativeRecipes();
		TestRecipes();
		TestScopedRandom();
		TestCatalogJson();
		std::cout << "PASS: v3/v4/v5 recipes, uint32 seeds, target origins, malformed inputs and scoped brush RNG\n";
		return 0;
	} catch (const std::exception& e) {
		std::cerr << "FAIL: " << e.what() << '\n';
		return 1;
	}
}
