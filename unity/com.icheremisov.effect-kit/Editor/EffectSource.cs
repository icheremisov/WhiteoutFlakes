using System;
using System.IO;
using System.Text;

namespace EffectKit.Editor
{
    // Older Effect Kit exports stored a single raw property on a top-level node in binary FBX 7400.
    // Jump by absolute node offsets without decoding meshes, skinning or vertex arrays.
    internal static class EffectSource
    {
        internal static bool IsModel(string path) => path.EndsWith(".fbx", StringComparison.OrdinalIgnoreCase);

        internal static bool HasData(string path) => ReadEmbedded(path, false) != null;

        internal static string Read(string path) => IsModel(path)
            ? ReadEmbedded(path, true) ?? throw new InvalidDataException($"Missing effect data in {path}")
            : File.ReadAllText(path);

        static string ReadEmbedded(string path, bool load)
        {
            if (!IsModel(path) || !File.Exists(path))
                return null;
            using var stream = File.OpenRead(path);
            using var reader = new BinaryReader(stream);
            if (stream.Length < 27 || Encoding.ASCII.GetString(reader.ReadBytes(23)) != "Kaydara FBX Binary  \0\x1a\0" ||
                reader.ReadUInt32() != 7400)
                return null;
            while (stream.Position + 13 <= stream.Length)
            {
                var end = reader.ReadUInt32();
                var count = reader.ReadUInt32();
                var size = reader.ReadUInt32();
                var nameLength = reader.ReadByte();
                if (end > stream.Length || end < stream.Position + nameLength + size || end <= stream.Position)
                    return null;
                if (nameLength == 9 && Encoding.ASCII.GetString(reader.ReadBytes(nameLength)) == "EffectKit")
                {
                    if (count != 1 || size < 5 || size > 64 * 1024 * 1024 ||
                        reader.ReadByte() != 'R' || reader.ReadUInt32() != size - 5)
                        throw new InvalidDataException($"Invalid EffectKit section in {path}");
                    return load ? Encoding.UTF8.GetString(reader.ReadBytes((int)size - 5)) : string.Empty;
                }
                stream.Position = end;
            }
            return null;
        }

        // The private ekFX chunk follows IHDR. Only tagged PNGs use the effect sampler.
        internal static bool TrySampler(string path, out byte wrap)
        {
            wrap = 0;
            if (!File.Exists(path))
                return false;
            using var stream = File.OpenRead(path);
            if (stream.Length < 47)
                return false;
            using var reader = new BinaryReader(stream);
            if (reader.ReadUInt64() != 0x0a1a0a0d474e5089UL)
                return false;
            stream.Position = 33;
            if (reader.ReadUInt32() != 0x02000000 || Encoding.ASCII.GetString(reader.ReadBytes(4)) != "ekFX" ||
                reader.ReadByte() != 1)
                return false;
            wrap = reader.ReadByte();
            return wrap <= 3;
        }
    }
}
