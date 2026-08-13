#include <exec/types.h>
#include <graphics/gfx.h>

/* Correct portable fallback. The MAME106 assembly path is the default. */
void psrgb_c2p5_c(unsigned int width, unsigned int height,
                  unsigned int dest_x, unsigned int dest_y,
                  unsigned int src_pitch, const UBYTE *src,
                  struct BitMap *bitmap)
{
    unsigned int y, x, bitplane;
    const unsigned int byte_x = dest_x >> 3;

    if (!src || !bitmap || bitmap->Depth < 5 || (dest_x & 7)) return;

    for (y = 0; y < height; ++y)
    {
        const UBYTE *s = src + y * src_pitch;
        const unsigned int row = (dest_y + y) * bitmap->BytesPerRow + byte_x;
        for (x = 0; x < width; x += 8)
        {
            UBYTE out[5] = { 0, 0, 0, 0, 0 };
            unsigned int i;
            for (i = 0; i < 8; ++i)
            {
                const UBYTE pen = s[x + i];
                const UBYTE mask = (UBYTE)(0x80U >> i);
                for (bitplane = 0; bitplane < 5; ++bitplane)
                    if (pen & (1U << bitplane)) out[bitplane] |= mask;
            }
            for (bitplane = 0; bitplane < 5; ++bitplane)
                ((UBYTE *)bitmap->Planes[bitplane])[row + (x >> 3)] = out[bitplane];
        }
    }
}
