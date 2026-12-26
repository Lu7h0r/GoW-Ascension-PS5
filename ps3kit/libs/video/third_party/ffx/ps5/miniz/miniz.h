/* The PS5 build of AMD FidelityFX frame generation: <miniz.h> for ffx_blob_decompress.h. The title embeds plain SPIR-V,
 * never compressed blobs, so inflating is never needed: this stub refuses (ffxDecompressShaderBlob then passes the
 * blob through, as for an uncompressed one). Our own file, not miniz. */
#pragma once
typedef unsigned char mz_uint8;
typedef unsigned long mz_ulong;
#define MZ_OK 0
#define MZ_DATA_ERROR (-3)
static inline int mz_uncompress(unsigned char* d, mz_ulong* dl, const unsigned char* s, mz_ulong sl)
{
    (void)d; (void)dl; (void)s; (void)sl;
    return MZ_DATA_ERROR;
}
