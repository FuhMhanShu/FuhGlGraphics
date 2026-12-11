# Cave fauna (PA-3e)

`fuhglgraphics/procedural/cave_fauna.hpp` generates the animals that live in a
cave and places them in a generated [cave level](cave-levels.md). There are
four kinds:

| Kind | Look | Where `populateCave()` puts it |
| --- | --- | --- |
| `Bat` | Brown fur, large ears, wing skin between five fingers per hand, clawed thumbs and toes, a tail membrane. Poses `Flying` (wings spread, flap phase) and `Roosting` (wings folded, hanging head down). | Colonies of 2–6 under a ceiling. Where no ceiling is above (cutaway levels), single bats fly 2–3.5 m above the floor. |
| `Spider` | Cephalothorax with eight eyes, a large abdomen with chevrons, chelicerae with dark fangs, palps, eight four-segment legs with dark joint bands, in a tetrapod gait. | Dry floor toward the walls, never in water. |
| `Olm` | Long, pale pink salamander, broad flat head, red feathery external gills, tiny three- and two-toed legs, a paddle tail, eyes as dim spots under the skin. Crawls in an S-curve. | Just under the surface of deep pools and the stream. |
| `CaveFish` | Blind, pale fish with dorsal, anal and pectoral fins, a forked tail fin, fine scales. Swims with a tail beat. | In the stream, facing upstream (not in cascades). |

![Cave dwellers](../images/pa3_fauna.png)

![Close-ups](../images/pa3_fauna_closeups.png)

## Built like the characters: joints first

The fauna reuses the creature pipeline (`creature.hpp`, `creaturegen.hpp`).
It follows the same layer order as the human characters: each shape problem is
fixed on the layer that causes it.

1. **Joints.** A rig `Skeleton` per kind holds every proportion:
   - the bat has a shoulder, elbow and wrist per arm, a thumb, four fingers
     with two segments each, and hip, knee, ankle and toes;
   - the spider has cephalothorax, pedicel, abdomen, eyes, chelicerae, palps
     and coxa, knee, tibia and tarsus per leg;
   - the olm and the fish have a spine chain plus limbs, gills and fins.

   A wing length or a leg length is changed here, never in the skin.
2. **Bones, muscles, skin.** The layered anatomy SDF (`anatomySdf`) derives the
   bone anchors (small blend radius), the muscle strands and the soft skin hull
   from the joints. The blend radii are set per kind: tight for the spider's
   cuticle, soft for the olm. The bat wing skin is a `Skeleton::Membrane`: thin
   sheets spanned over the joints (a fan from the wrist over the finger tips,
   the ankle, the hip and the shoulder, plus a tail membrane between the
   ankles). Non-geometry rig points between the finger tips pull the trailing
   edge in, so it is scalloped like a real wing. Flat fins and the olm's paddle
   tail are laterally flat, unlinked ellipsoids. `extractSurface()` meshes the
   result with marching cubes.
3. **Color last.** Every vertex gets the role of its nearest joint (body,
   belly, head, ear, eye, claw, membrane, leg, abdomen, gill, fin, fang) and
   the kind's palette. On top come:
   - countershading (lighter underneath);
   - fur grain (bat);
   - joint bands and chevrons (spider);
   - pink vessels and eye spots (olm);
   - fine scales and translucent fin edges (fish).

   The curvature shade of `extractSurface()` darkens creases. It is softened on
   wet skin and switched off on the thin wing skin. Wing skin also gets the
   sheet's plane normal, so it shades cleanly.

The rig is built in decimeters and the mesh is scaled to meters. Very small
animals therefore still get enough marching-cubes cells.

## API

```cpp
#include <fuhglgraphics/procedural/cave_fauna.hpp>
namespace pg = fuhglgraphics::procedural;

// One creature.
pg::CaveCreatureParams cp;
cp.kind = pg::CaveCreatureKind::Bat;
cp.pose = pg::CaveCreaturePose::Roosting;   // Default = Flying for bats
cp.seed = 4;
cp.scale = 1;          // .25..6; 1 = natural size (bat span ~.36 m)
cp.phase = 0;          // 0..1 wing / gait / tail-beat phase
cp.resolution = 128;   // 32..320 marching-cubes cells on the longest side

pg::CaveCreature bat;
std::string error;
pg::generateCaveCreature(cp, bat, &error);
// bat.mesh: vertex-colored, origin = where it touches the world
//   (roosting bat: its feet; spider: the ground; olm: its belly; fish / flying bat: the body center)
// bat.skeleton: the rig (model units; mesh = rig * bat.modelScale)
// bat.roughness: suggested PBR roughness (wet olm and fish are glossy)

// A whole cave.
pg::CaveFaunaParams fp;
fp.seed = 11;
fp.density = .8f;      // 0..1 overall abundance
fp.bats = 1.5f;        // 0..2 multipliers per kind: bats, spiders, olms, fish
fp.scale = 2.5f;       // .25..6, bigger for game readability

std::vector<pg::CaveCreaturePlacement> fauna;
pg::populateCave(cave, fp, fauna, &error);
for (const auto& f : fauna) {
    pg::CaveCreature c;
    pg::generatePlacedCreature(f, 96, c);    // kind, pose, seed, scale and phase of the placement
    // draw c.mesh at translate(f.position) * rotate(f.yaw, {0, 1, 0})
}
```

Every placement keeps clear of the level's props and of other creatures.
Spiders avoid water, roosting bats hang at least 0.8 m above the floor, and
fish stay within the stream. Each creature has a `chamber` index, so you can
stream creatures per chamber. The results are deterministic.

## Performance

At resolution 128, one creature takes about 60–250 ms and 10–30 k triangles.
The bat is the slowest because of its wing skin. For many creatures, generate
each `(kind, pose, seed)` once and instance it, or use resolution 48–72 for
creatures far from the camera.

## Tests

`fuhglgraphics_test_grown_world` checks the following:

- every kind and pose gives a valid, closed, colored mesh with the right
  origin: a roosting bat hangs from y = 0, and a spider stands on y = 0;
- sizes are plausible;
- the olm has red gills and the bat has dark wing skin;
- the result is deterministic and seed-dependent;
- `scale` scales the mesh;
- invalid parameters are rejected;
- `populateCave()` on a closed cave with a stream gives roosting bats above the
  floor, spiders and fish in the stream, all clear of props;
- density 0 gives nothing.
