<!-- motech:generated, do not edit by hand -->
[Prev](character_doll.md) | [Up](../../Home.md) | [Next](character_pack.md)

# character_model

The mesh of a pack character or of its prop, read from a glTF binary file. It reads the core of the format: triangles, bones, nodes and the picture of each material. What a game keeps in the member extras is its own, and the reader passes over it. Places are as in the file, in metres, right handed with y up.

- Module: `pack`
- Header: `include/motech/character_model.h`
- Source: `src/pack/character_model.c`

## Types

- `MoTechModelVertex`: Holds the place, the normal, the place in the picture and the bone it follows.
- `MoTechModelWrap`: Names the three ways of glTF.
- `MoTechModelMaterial`: Names the picture by its pack path and says how it is drawn.
- `MoTechModelPart`: Names a run of the indices, three for each triangle.
- `MoTechModelNode`: Holds its name and where it stands in the space of its parent.
- `MoTechModelBone`: Names the node that moves it and the matrix from the model into its space.
- `MoTechModel`: Holds everything that was read.

## Functions

- `motech_model_read`: Fills the model from the bytes of a glb file.
- `motech_model_free`: Frees every list and empties the struct.
- `motech_model_node`: Returns the index of the first node with the name.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [vfs](vfs.md)
- Used By: none
