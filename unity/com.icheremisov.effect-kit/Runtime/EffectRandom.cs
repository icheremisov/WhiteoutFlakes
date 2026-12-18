namespace EffectKit
{
    /// <summary>
    /// The renderer's particle stream (<c>RndSeed</c> / <c>CRandom</c>, rnd_seed.h): xorshift32, so a
    /// spawner draws the same numbers the viewer's emitter draws for the same seed (stage 4, R23).
    /// </summary>
    public struct EffectRandom
    {
        uint state;

        public EffectRandom(uint seed) => state = seed == 0 ? 0x9E3779B9u : seed;

        public uint State => state;

        public uint NextU32()
        {
            unchecked
            {
                var x = state;
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                state = x;
                return x;
            }
        }

        /// <summary><c>real_</c>: [0, 1) in steps of 2^-24.</summary>
        public float Real() => (NextU32() >> 8) * (1.0f / 16777216.0f);

        /// <summary><c>reals_</c>: [-1, 1).</summary>
        public float Reals() => Real() * 2.0f - 1.0f;

        /// <summary><c>dice_</c>: [0, n), 0 when n is 0.</summary>
        public uint Dice(uint n) => n == 0 ? 0 : NextU32() % n;

        /// <summary>The renderer's <c>MixSeed(x)</c>: a pure hash, no clock.</summary>
        public static uint MixSeed(uint x)
        {
            unchecked
            {
                x += 0x9E3779B9u;
                x = (x ^ (x >> 16)) * 0x7FEB352Du;
                x = (x ^ (x >> 15)) * 0x846CA68Bu;
                return x ^ (x >> 16);
            }
        }

        /// <summary>The renderer's <c>MixSeed(a, b)</c>: emitter <paramref name="b"/> of actor <paramref name="a"/>.</summary>
        public static uint MixSeed(uint a, uint b)
        {
            unchecked
            {
                return MixSeed((a * 0x9E3779B9u) ^ (b + 0x85EBCA6Bu));
            }
        }
    }
}
