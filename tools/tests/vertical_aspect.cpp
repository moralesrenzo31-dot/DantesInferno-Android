// Run with a C++17 compiler, e.g. clang++ -std=c++17 tools/tests/vertical_aspect.cpp
#include "../../src/android_vertical_aspect.h"

int main() {
  using namespace dantes::vertical;
  constexpr double wide = 16.0 / 9.0;
  constexpr double screens[] = {wide, 20.0 / 9.0, 3200.0 / 1440.0};
  for (double aspect : screens) {
    Configure(aspect, true, true);
    if (FullFrame() || FlatContentScale() != 1.0f || ProjectionAspect(wide) != wide) return 1;
  }
  Configure(4.0 / 3.0, true, true);
  if (!FullFrame() || FlatContentScale() != 1.0f) return 2;
  Configure(4.0 / 3.0, true);
  const float scale = FlatContentScale();
  if (scale != 0.75f) return 3;
  FlatMaskState state;
  auto world = [&] {
    state.has_centered_layer = state.has_world_geometry = true;
    state.world_depth_draws = 300;
  };
  for (unsigned episode = 0; episode < 2; ++episode) {
    world();
    state.ObserveBackdrop(false, true, false, true, false, 6);
    if (state.Consume(scale) != 1.0f) return 4;
    world();
    // First frame of a movie and a single texture menu over a still-live world.
    state.ObserveBackdrop(episode == 0, episode != 0, episode != 0, true, episode == 0, 6);
    if (state.Consume(scale) != scale) return 5;
    for (int swap = 0; swap < 10; ++swap)
      if (state.Consume(scale, true) != scale) return 6;
    // A translucent transition can finish over a small number of depth draws.
    for (int fade = 0; fade < 2; ++fade) {
      world();
      state.world_depth_draws = 2;
      if (state.Consume(scale) != scale) return 7;
    }
    world();
    if (state.Consume(scale) != 1.0f || state.Consume(scale, true) != 1.0f) return 8;
  }
  world();
  state.ObserveBackdrop(false, true, true, false, false, 6);
  state.ObserveBackdrop(false, true, true, true, true, 6);
  state.ObserveBackdrop(false, true, true, true, false, 60);
  if (state.Consume(scale) != 1.0f) return 9;
  Configure(4.0 / 3.0, false);
  return FlatContentScale() == 1.0f && ProjectionAspect(wide) == wide ? 0 : 10;
}
