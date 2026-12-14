#pragma once

class Scene;

// Small particle-trail control window owned by member B. It edits the shared
// TrailConfig and can be used to test particle emission, motion presets and
// object dragging before C's unified Trail panel is merged.
void trail_particle_ui(Scene& scene);
