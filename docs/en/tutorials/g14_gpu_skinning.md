# Tutorial G14 — GPU skinning (matrix palette in a uniform buffer)

> 🇩🇪 **Deutsche Version:** [docs/de/tutorials/g14_gpu_skinning.md](../../de/tutorials/g14_gpu_skinning.md)

**Goal:** the G6 "future work" — skeletal skinning **on the GPU** instead of the CPU.
`anim::GpuSkinner` owns one skinned mesh's GPU side (VAO with the bind-pose vertices +
`JOINTS_0`/`WEIGHTS_0` at locations 5/6, plus a uniform buffer with the joint matrix palette,
`anim::kPaletteBinding`). When `render::Effect::GpuSkinning` is enabled, the G3 G-buffer pass draws the
skinner with `shaders/deferred/gbuffer_skin.vert`, which computes `skin = Σ wᵢ · uPalette[jᵢ]` per vertex.
The palette has 256 matrices: exactly the 16 KB every driver guarantees for a uniform block, so OpenGL 3.1,
GLES 3.0 and macOS (GL 4.1) skin on the GPU too. With the effect off the renderer draws the plain mesh.

Forward pictures (OpenGL 3.1, Raspberry Pi 5) draw the same skinner with `render::SkinnedForwardPass`
(`render/skinned_forward.hpp`), see [Base human](../../world/human-base.md).

## Wiring

```cpp
anim::SkinWeights skin;              // JOINTS_0 / WEIGHTS_0 (4+4 per vertex)
fuhgl::render::MeshData base = ...;  // bind pose
fuhgl::render::Mesh mesh;  mesh.create(); mesh.setMeshData(base); // fallback mesh
anim::GpuSkinner skinner;
skinner.create(base, skin);          // needs a current context

scene::MeshEntry& e = node.attach<scene::MeshComponent>().addMesh(&mesh);
e.gpuSkin = &skinner;                // Scene::fillFrame -> FrameData::skins (parallel to items)
e.meshData = &base;                  // CPU copy, e.g. for G18 picking

// per frame, after Skeleton::updatePalette(jointNodePtrs):
skinner.uploadPalette(skeleton.palette);            // palette -> uniform buffer
renderer.render(frame.view, &frame.materialIds, &frame.castShadow,
                &frame.particleSystems, frame.lightProbes, &frame.decals,
                frame.water, &frame.skins);          // G14: skins forwarded to the G-buffer pass
```

`Effect::GpuSkinning` runs wherever the deferred renderer does (GL ≥ 3.3). glTF assets get skinners automatically:
`io::instantiateGltf()` creates one `GpuSkinner` per skinned primitive and sets
`MeshEntry::gpuSkin` (+ `meshData` for every primitive).

```cpp
scene.root().effects.enable(fuhglgraphics::render::Effect::GpuSkinning); // default on
// renderer.setEffectEnabled(render::Effect::GpuSkinning, false);       // -> plain mesh
```

## Demo + result

`examples/gpu_skinning_screenshot` — the G6 robot arm, bent via the joint palette on the
GPU (no per-frame CPU skinning):

```bash
cmake --build build --target fuhglgraphics_gpu_skinning_screenshot
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_gpu_skinning_screenshot \
    --out g14_on.png --width 1280 --height 720 --frames 16 --bend 1.05
FUHGL_BACKEND=surfaceless ./build/examples/fuhglgraphics_gpu_skinning_screenshot \
    --out g14_off.png --width 1280 --height 720 --frames 16 --bend 1.05 --cpu
```

GPU skinning on — the upper arm segment is bent by the palette:

![G14 GPU skinning: bent arm](../../images/g14_gpu_skinning_on.png)

Same scene with `--cpu` (`Effect::GpuSkinning` off — plain bind-pose mesh, the G6 fallback):

![G14 fallback: straight bind-pose arm](../../images/g14_gpu_skinning_off.png)

## Tests

- `tests/test_render.cpp` (unit): `kEffectCount = 16`, `effectName(Effect::GpuSkinning)`,
  `effectFromName()` round-trip for every effect, `effectSupported(GpuSkinning, 3, 3) = true`.
- `tests/gl_smoke_gpu_skin.cpp` (label `gl_context`, skips with 77 without a context): a 2-joint
  skinned ribbon rendered with `Effect::GpuSkinning` at two palettes — frames differ; with
  the effect off both frames are identical (fallback draws the bind-pose mesh); no GL error.
- CI: `docs-screenshots` renders `docs/images/ci/g14_gpu_skinning_{on,off}.png`.
