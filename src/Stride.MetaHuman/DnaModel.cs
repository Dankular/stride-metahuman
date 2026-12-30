using OpenRigLogic;
using Stride.Core.Mathematics;
using Stride.Engine;
using Stride.Graphics;
using Stride.Rendering;
using Stride.Rendering.Materials;
using Buffer = Stride.Graphics.Buffer;

namespace Stride.MetaHuman;

/// <summary>
/// Builds a Stride model (skeleton, skinned meshes and morph targets) straight from DNA geometry, in metres.
/// Tangents are not generated, skin weights are cut to four per vertex, and joint rotations assume XYZ order.
/// </summary>
public static class DnaModel
{

    /// <param name="material">Material for a mesh name; return null to leave that mesh out.</param>
    public static Model Create(GraphicsDevice device, Rig rig, Func<string, Material?> material, int lod = 0)
    {
        if (lod != 0)
            throw new NotSupportedException("Only LOD 0 is built: the binding does not expose which meshes belong to a LOD.");
        var descriptor = rig.Descriptor;
        float scale = descriptor.Translation == TranslationUnit.Centimetres ? 0.01f : 1f;
        float toRadians = descriptor.Rotation == RotationUnit.Degrees ? MathF.PI / 180 : 1f;

        var joints = rig.Names(NameKind.Joint);
        // Stride needs parents before children; DNA does not promise that order.
        var order = new List<int>(joints.Count);
        var node = new int[joints.Count]; // joint index to skeleton node; 0 is the added root.
        void Place(int j, int depth)
        {
            if (node[j] != 0) return;
            if (depth > joints.Count) throw new InvalidDataException("The joint hierarchy has a cycle.");
            var parent = rig.JointParent(j);
            if (parent != j) Place(parent, depth + 1);
            order.Add(j);
            node[j] = order.Count;
        }
        for (var j = 0; j < joints.Count; j++)
            Place(j, 0);

        // Node 0 is replaced by the entity transform at run time, so joints sit under an added root.
        var skeletonNodes = new ModelNodeDefinition[joints.Count + 1];
        skeletonNodes[0] = new ModelNodeDefinition
        {
            Name = "dna_model", ParentIndex = -1, Flags = ModelNodeFlags.Default,
            Transform = { Rotation = Quaternion.Identity, Scale = Vector3.One },
        };
        var world = new Matrix[joints.Count];
        foreach (var j in order)
        {
            var t = rig.NeutralTranslation(j);
            var r = rig.NeutralRotation(j) * toRadians;
            var parent = rig.JointParent(j);
            // Row-vector matrices apply left to right: X, then Y, then Z, matching RigLogic's xyz sequence.
            var rotation = Quaternion.RotationMatrix(Matrix.RotationX(r.X) * Matrix.RotationY(r.Y) * Matrix.RotationZ(r.Z));
            var position = new Vector3(t.X, t.Y, t.Z) * scale;
            skeletonNodes[node[j]] = new ModelNodeDefinition
            {
                Name = joints[j],
                ParentIndex = parent == j ? 0 : node[parent],
                Flags = ModelNodeFlags.Default,
                Transform = { Position = position, Rotation = rotation, Scale = Vector3.One },
            };
            var local = Matrix.RotationQuaternion(rotation) * Matrix.Translation(position);
            world[j] = parent == j ? local : local * world[parent];
        }

        var model = new Model { Skeleton = new Skeleton { Nodes = skeletonNodes } };
        var names = rig.Names(NameKind.Mesh);
        var shapeNames = rig.Names(NameKind.BlendShape);
        var bounds = BoundingBox.Empty;
        for (var m = 0; m < names.Count; m++)
        {
            var surface = material(names[m]);
            if (surface == null)
                continue;
            var mesh = BuildMesh(device, rig.LoadMesh(m), names[m], scale,
                descriptor.Winding == FaceWinding.CounterClockwise, shapeNames, world, node);
            mesh.MaterialIndex = model.Materials.Count;
            model.Materials.Add(new MaterialInstance(surface));
            model.Meshes.Add(mesh);
            bounds = BoundingBox.Merge(bounds, mesh.BoundingBox);
        }
        model.BoundingBox = bounds;
        model.BoundingSphere = BoundingSphere.FromBox(bounds);
        return model;
    }

    private static Stride.Rendering.Mesh BuildMesh(GraphicsDevice device, OpenRigLogic.Mesh source, string name, float scale,
        bool counterClockwise, IReadOnlyList<string> shapeNames, Matrix[] jointWorld, int[] jointNode)
    {
        var count = source.Layouts.Length;
        const int stride = (3 + 3 + 2) * 4 + 4 * 2 + 4 * 4;
        var bytes = new byte[count * stride];
        var writer = new BinaryWriter(new MemoryStream(bytes));
        var bounds = BoundingBox.Empty;
        var used = new SortedSet<int>();
        foreach (var skin in source.Skin)
            foreach (var joint in skin.Joints)
                used.Add(joint);
        var bone = used.Select((joint, index) => (joint, index)).ToDictionary(p => p.joint, p => p.index);

        foreach (var layout in source.Layouts)
        {
            var p = source.Positions[layout.Position] * scale;
            var n = source.Normals[layout.Normal];
            var uv = source.TextureCoordinates[layout.TextureCoordinate];
            foreach (var value in new[] { p.X, p.Y, p.Z, n.X, n.Y, n.Z, uv.X, 1 - uv.Y })
                writer.Write(value);
            var skin = source.Skin.Length > layout.Position ? source.Skin[layout.Position] : null;
            var top = skin == null
                ? Enumerable.Empty<(int Joint, float Weight)>().ToList()
                : skin.Joints.Zip(skin.Weights).OrderByDescending(w => w.Second).Take(4).Select(w => (Joint: w.First, Weight: w.Second)).ToList();
            var total = top.Sum(w => w.Weight);
            for (var i = 0; i < 4; i++)
                writer.Write((ushort)(i < top.Count ? bone[top[i].Joint] : 0));
            for (var i = 0; i < 4; i++)
                writer.Write(i < top.Count && total > 0 ? top[i].Weight / total : (i == 0 ? 1f : 0f));
            var point = new Vector3(p.X, p.Y, p.Z);
            BoundingBox.Merge(ref bounds, ref point, out bounds);
        }

        var indices = new List<int>();
        foreach (var face in source.Faces)
            for (var i = 2; i < face.Length; i++)
            {
                indices.Add(face[0]);
                // Stride treats clockwise triangles as front facing.
                indices.Add(face[counterClockwise ? i : i - 1]);
                indices.Add(face[counterClockwise ? i - 1 : i]);
            }

        var declaration = new VertexDeclaration(
            VertexElement.Position<Vector3>(), VertexElement.Normal<Vector3>(), VertexElement.TextureCoordinate<Vector2>(),
            new VertexElement("BLENDINDICES", 0, PixelFormat.R16G16B16A16_UInt),
            new VertexElement("BLENDWEIGHT", 0, PixelFormat.R32G32B32A32_Float));
        var vertexBuffer = Buffer.Vertex.New(device, bytes, GraphicsResourceUsage.Immutable);
        var indexBuffer = Buffer.Index.New(device, indices.ToArray());

        var mesh = new Stride.Rendering.Mesh
        {
            Name = name,
            NodeIndex = 0,
            BoundingBox = bounds,
            BoundingSphere = BoundingSphere.FromBox(bounds),
            Draw = new MeshDraw
            {
                PrimitiveType = PrimitiveType.TriangleList,
                DrawCount = indices.Count,
                IndexBuffer = new IndexBufferBinding(indexBuffer, true, indices.Count),
                VertexBuffers = new[] { new VertexBufferBinding(vertexBuffer, declaration, count) },
            },
            Skinning = new MeshSkinningDefinition
            {
                Bones = used.Select(joint => new MeshBoneDefinition
                {
                    NodeIndex = jointNode[joint],
                    LinkToMeshMatrix = Matrix.Invert(jointWorld[joint]),
                }).ToArray(),
            },
        };
        mesh.Parameters.Set(MaterialKeys.HasSkinningPosition, true);
        mesh.Parameters.Set(MaterialKeys.HasSkinningNormal, true);
        mesh.MorphTargets = Morphs(source, count, scale, shapeNames);
        return mesh;
    }

    private static MeshMorphData? Morphs(OpenRigLogic.Mesh source, int vertexCount, float scale, IReadOnlyList<string> shapeNames)
    {
        if (source.BlendShapes.Length == 0)
            return null;
        // DNA deltas are per position; a position can appear in several vertices.
        var vertices = new List<int>[source.Positions.Length];
        for (var v = 0; v < source.Layouts.Length; v++)
            (vertices[source.Layouts[v].Position] ??= new List<int>()).Add(v);

        var targets = new string[source.BlendShapes.Length];
        var entries = new List<MeshMorphEntry>();
        for (var t = 0; t < source.BlendShapes.Length; t++)
        {
            var shape = source.BlendShapes[t];
            targets[t] = shapeNames[shape.Channel];
            for (var i = 0; i < shape.VertexIndices.Length; i++)
            {
                var d = shape.Deltas[i] * scale;
                foreach (var v in vertices[shape.VertexIndices[i]] ?? Enumerable.Empty<int>())
                    entries.Add(MeshMorphEntry.Create((uint)v, (ushort)t, new Vector3(d.X, d.Y, d.Z), Vector3.Zero, Vector3.Zero));
            }
        }
        return MeshMorphData.Create(vertexCount, targets, entries);
    }
}
