#pragma once

#include "model.h"

// Files were made for computers that drew few faces, so what is round in the real aircraft has corners in the picture. Where faces are lit as
// one round surface already their shape gets round too, by more triangles (PN triangles, Vlachos 2001). Only for the picture: boxes, collision
// models and whoever else wants to know how big something is take Mesh::vertices, which stay as they are.

// Set Mesh::round_buf of all meshes that have something round, the first time that somebody asks. It takes some milliseconds,
// so whoever never comes near or has Detail on Low doesn't wait for it.
void model_load_round_to_gpu(Model& self);

// Triangles for that, for each mesh of a whole model in the order of meshes_foreach(). None for a mesh that stays as it is.
mu::Vec<mu::Vec<MeshVertex>> meshes_round(mu::Vec<Mesh>& meshes);
