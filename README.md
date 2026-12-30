# stride-metahuman: build plan

This repo holds the Stride side of a character: look, hair and asset mapping.

## Where it sits

| Piece | Job | State |
|---|---|---|
| OpenRigLogic.NET (`main`) | Reads DNA, evaluates the rig, drives joints and morph targets | Built on Stride 4.5.12-beta; tested headlessly only |
| This repo | Skin, eye and hair shaders, texture and material mapping, hair cards | Scaffold only |
| StrideGameEngineMcpPlugin | Lets an agent import assets and set up materials in Game Studio | Builds on 4.5.12-beta; not yet loaded in Game Studio |

This repo depends on the binding. The binding does not depend on it.

## Flow

1. Get the character's DNA, FBX (with morph targets) and texture maps.
2. Import the FBX and textures into Stride, by hand or through the plugin.
3. Apply this repo's materials and shaders to the imported meshes.
4. Add `RigDriver` to the character, point it at the DNA, and map any shape names that differ.
5. Attach hair cards to the head.

Morph target linking already lives in the binding (`MorphPoser`), so it is not repeated here.

## Build order

1. **Prove the data.** One real character: DNA plus FBX. Check joint fit error and unmatched morph names in the log.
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
