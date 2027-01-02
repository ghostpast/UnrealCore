/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

// Распаковка zlib-кадров CascLib через libdeflate. Функция подменяет собой
// CascDecompress из подмодуля: исходная реализация на zlib при сборке
// переименована в CascDecompressZlib (см. CMakeLists.txt) и остаётся запасной.

// Стандартные заголовки подключаются первыми: CascPort.h при __CASCLIB_SELF__
// переопределяет strcpy, strcat и sprintf, и после него они не компилируются.
#include <libdeflate.h>

#include <memory>

#define __CASCLIB_SELF__
#include "CascLib.h"
#include "CascCommon.h"

DWORD CascDecompressZlib(LPBYTE pbOutBuffer, PDWORD pcbOutBuffer, LPBYTE pbInBuffer, DWORD cbInBuffer);

namespace
{
    struct DecompressorDeleter
    {
        void operator()(libdeflate_decompressor* decompressor) const
        {
            libdeflate_free_decompressor(decompressor);
        }
    };

    // Распаковщик нельзя использовать из нескольких потоков одновременно,
    // поэтому у каждого потока свой; он создаётся при первом обращении.
    libdeflate_decompressor* ThreadDecompressor()
    {
        thread_local const std::unique_ptr<libdeflate_decompressor, DecompressorDeleter>
            decompressor(libdeflate_alloc_decompressor());
        return decompressor.get();
    }
}

DWORD CascDecompress(LPBYTE pbOutBuffer, PDWORD pcbOutBuffer, LPBYTE pbInBuffer, DWORD cbInBuffer)
{
    if (libdeflate_decompressor* decompressor = ThreadDecompressor())
    {
        size_t cbWritten = 0;
        const libdeflate_result result = libdeflate_zlib_decompress(decompressor,
            pbInBuffer, cbInBuffer, pbOutBuffer, *pcbOutBuffer, &cbWritten);
        if (result == LIBDEFLATE_SUCCESS)
        {
            *pcbOutBuffer = static_cast<DWORD>(cbWritten);
            return ERROR_SUCCESS;
        }
    }

    // libdeflate принимает только целый поток, помещающийся в буфер. Обрезанные
    // и прочие нестандартные кадры разбирает zlib, как и до подмены.
    return CascDecompressZlib(pbOutBuffer, pcbOutBuffer, pbInBuffer, cbInBuffer);
}
