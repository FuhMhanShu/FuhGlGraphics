# Working rules

- C++17 stays the language standard (do not raise it to C++20).
- Characters are built in this order, and every change starts at the earliest layer it
  touches:
  1. **Joints / bones for animation** (rig joints in `buildHumanSkeleton`: positions, lengths,
     bind pose) - proportions come from here first.
  2. **Skeleton** (bone tissue, `addHumanAnatomy`: skull, spine, ribs, pelvis, limb bones).
  3. **Muscles** (muscle layer on the bones).
  4. **Skin** (fat + skin hull, face features, paint).
  5. **Hair** last.
  A shape problem is fixed on the layer that causes it (e.g. a wrong limb length in the
  joints, not by padding the skin).
