# Animation

Keyframe clips that drive scene nodes, and skeletal skinning for imported models. *(History: G6, G14.)*

## Why does it exist?

Imported glTF models carry animation clips and skins; procedural characters need a skeleton. Both
share one small model: clips sample node transforms, skeletons turn them into joint matrices.

## How it works

- **Clips** (`anim::AnimationClip`): named TRS channels, one per target node (matched by
  `scene::Node::name`), sampled with lerp / slerp and clamped at the ends.
- **Player** (`anim::AnimationPlayer`): holds clips and plays one at a time with a loop mode
  (`Once`, `Loop`, `PingPong`). `update(dt)` advances time without touching the scene;
  the apply step writes the sampled pose into the named nodes of a `Scene` (call it before
  `fillFrame()`). Pure CPU, unit-testable.
- **Skinning**: `anim::Skeleton` (joint palette + inverse bind matrices) and weights
  (JOINTS_0 / WEIGHTS_0). The default path skins on the CPU (`skinMeshCpu`). With
  `Effect::GpuSkinning`, `anim::GpuSkinner` keeps the bind-pose mesh plus a joint-matrix uniform buffer and the
  G-buffer pass skins in the vertex shader; otherwise it draws the base mesh. Forward pictures
  (OpenGL 3.1) use `render::SkinnedForwardPass`, see [Base human](../world/human-base.md).
- **glTF**: `io::instantiateGltf()` parses clips and skins into `GltfGpuResources` (`player`,
  `skeletons`, `skinnedMeshes`).

## Usage

```cpp
io::GltfGpuResources gpu;
io::instantiateGltf(asset, scene, gpu, &modelNode, &err);
gpu.player.play("Walk");          // clip name from the asset; returns false when unknown
// per frame
gpu.player.update(dt);
```

Skinned meshes need their palette refreshed per frame; the editor does this in
`EditorDocument::tickAnimation` — copy that pattern for your own host.

## Example

[G6 animation](../en/tutorials/g6_animation.md) · [G14 GPU skinning](../en/tutorials/g14_gpu_skinning.md) ·
`fuhglgraphics_animation_screenshot`, `fuhglgraphics_gpu_skinning_screenshot`.
Procedural characters have their own rig: [Characters](../world/characters.md).

## Limitations

TRS clips only (no morph targets, no blend trees or state machines); one clip per player at a time.

## Related

[Scene system](scene-system.md) · [Asset pipeline](../developer/asset-pipeline.md)

## Source / Implementation

`include/fuhglgraphics/anim/animation.hpp`, `gpu_skinner.hpp`, `src/anim/`; tests `test_anim`, `gl_smoke_anim`, `gl_smoke_gpu_skin`.
