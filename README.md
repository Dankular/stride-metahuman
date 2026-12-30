# stride-metahuman: build plan

This repo holds the Stride side of a character: look, hair and asset mapping.

## Where it sits

| Piece | Job | State |
|---|---|---|
| OpenRigLogic.NET (`main`) | Reads DNA, evaluates the rig, drives joints and morph targets | Built on Stride 4.5.12-beta; tested headlessly only |
| This repo | DNA-to-model loading, skin, eye and hair shaders, texture and material mapping, hair cards | `DnaModel` works headlessly; no shaders yet |
| StrideGameEngineMcpPlugin | Lets an agent import assets and set up materials in Game Studio | Builds on 4.5.12-beta; not yet loaded in Game Studio |

This repo depends on the binding. The binding does not depend on it.

## Flow

1. Get the character's DNA, FBX (with morph targets) and texture maps.
2. Import the FBX and textures into Stride, by hand or through the plugin.
3. Apply this repo's materials and shaders to the imported meshes.
4. Add `RigDriver` to the character, point it at the DNA, and map any shape names that differ.
5. Attach hair cards to the head.

Morph target linking already lives in the binding (`MorphPoser`), so it is not repeated here.

## DNA to Stride, without FBX

`DnaModel.Create(device, rig, material)` builds a skinned Stride `Model` with morph targets straight from a DNA file.
Add `RigDriver` to the same entity and set raw controls to pose it.

    using var rig = Rig.Load("head.dna", quaternionJoints: true);
    var model = DnaModel.Create(GraphicsDevice, rig, meshName => materialFor(meshName));
    var head = new Entity("head") { new ModelComponent(model), new RigDriver { DnaPath = "head.dna" } };

Return `null` from the material callback to skip a mesh.

### Test data

Epic's sample DNA files in MetaHuman-DNA-Calibration are licensed for Unreal Engine use only, so they are not used here.
`tools/ict2dna` converts the MIT-licensed [ICT-FaceKit](https://github.com/USC-ICT/ICT-FaceKit) light model
(Copyright (c) 2020 USC Institute for Creative Technologies) into a DNA file:

    git clone https://github.com/USC-ICT/ICT-FaceKit
    cmake -S tools/ict2dna -B build/ict2dna -DCMAKE_BUILD_TYPE=Release
    cmake --build build/ict2dna
    build/ict2dna/ict2dna ICT-FaceKit/FaceXModel ict.dna

### The test rig

The converter builds a joint rig, with blend shapes only as correctives, derived from the expression meshes:

- 205 joints: root, head, jaw, two eyes and 200 face joints. 601 joint attributes are driven by the 57 controls.
- The jaw pivot and angle (25.3 degrees) are fitted to the lower teeth; `eyeLook*` controls rotate the eye joints.
- Each vertex has up to four weights. Face joint translations are a least-squares fit to each expression.
- Blend shapes hold the remainder, worked back through the jaw and eye rotations because Stride applies them before skinning.

Checked in a headless Stride 4.5.12-beta game (Vulkan on lavapipe):

- All 205 joints and 57 morph targets matched.
- Skinning on the CPU from the live Stride skeleton and morph weights, each control at 1 is within 0.06 mm of its
  source mesh over the eight loaded surfaces.
- Joints alone reproduce 55% of all movement (rms error measure): jaw open 93%, smile 61%, blink only 20%.
- Halfway jaw open differs by up to 2.4 mm from a straight blend of the two meshes, because the joint swings on an arc.

Limits:

- This is not a MetaHuman rig and has no PSD (combination) correctives, twist or swing joints, or animated maps.
- `DnaModel` loads LOD 0 only, writes no tangents and keeps four weights per vertex. A MetaHuman DNA with more will lose some.
- Joint rotations assume the xyz sequence; the binding does not expose the DNA's rotation sequence or signs.
- Eyes render blank: the iris mesh covers the whole eyeball inside the sclera, and no textures are loaded.

## Checking a DNA header

`tools/dnaheader` prints a file's descriptor and definition tables without reading geometry or rig behaviour:

    cmake -S tools/dnaheader -B build/dnaheader -DCMAKE_BUILD_TYPE=Release
    cmake --build build/dnaheader
    build/dnaheader/dnaheader character.dna

## Build order

1. **Prove the data.** Done for a test joint rig (above). Still to do with a real MetaHuman DNA.
2. **Load the plugin** in Game Studio 4.5.12-beta and check its tools against a real project.
3. **Basic look.** Base colour and normal maps with a simple skin material.
4. **Hair cards.**
5. **Better skin and eyes,** then wrinkle maps from the rig's animated map outputs.

## Not yet verified

- That the FBX shape names match the DNA channel names.
- The exact set of texture maps in a current MetaHuman export.
- Whether an FBX generated from DNA alone is good enough (normals would need generating).
- How grooms get from Alembic to cards.
- Licence terms for using MetaHuman assets outside Unreal: read the current licence before shipping.

## Getting the code

    git clone --recurse-submodules https://github.com/Dankular/stride-metahuman
    dotnet build src/Stride.MetaHuman

The native `openriglogic_c` library is built from the submodule: see `external/OpenRigLogic.NET/dotnet/README.md`.
Keep DNA and FBX files out of the repo (they are in `.gitignore`).
