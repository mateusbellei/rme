//////////////////////////////////////////////////////////////////////
// This file is part of Remere's Map Editor
//////////////////////////////////////////////////////////////////////

#ifndef RME_PROCEDURAL_RECIPE_H_
#define RME_PROCEDURAL_RECIPE_H_

#include "main.h"
#include "procedural_generator.h"

namespace ProceduralRecipe {
	enum class PathMode { Preserve,
						  RelativeToRecipe };
	bool Save(const wxString& path, const GenerationSpec& spec, wxString& error, PathMode paths = PathMode::Preserve);
	// Local edits must replay the original geography at the resolved origin.
	bool SaveLocalNature(const wxString& path, const wxString& maskPath, const GenerationSpec& resolved, const WorldGen::Plan& plan, wxString& error);
	bool ExportEditableWorld(const wxString& path, const wxString& prefix, const GenerationSpec& resolved, const WorldGen::Plan& plan, wxString& error);
	bool Load(const wxString& path, GenerationSpec& spec, wxString& error);
}

#endif
