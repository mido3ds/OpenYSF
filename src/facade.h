#pragma once

#include "dat.h"
#include "model.h"

// Files have most buildings as plain blocks. This finds the walls of those that somebody lives or works in, and where windows, doors and
// the gates of hangars fit on them. facade.glsl draws them there. Only the picture knows of them.

// Can people be inside, by the .dat and the shape? Ships, tanks, bridges, radars, targets, rocks and walls that stand alone aren't.
bool facade_is_building(const Model& model, const DATMap& dat);

// The opaque faces of a building, which has one mesh only, and rectangles on its walls. uv: see FACADE_CELL in uniforms.h, 0 where nothing is
mu::Vec<MeshVertex> facade_vertices(const Mesh& mesh);

// to Mesh::facade
void facade_load_to_gpu(Mesh& mesh);
