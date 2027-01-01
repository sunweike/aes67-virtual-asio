#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

typedef LONG (NTAPI *PFN_RtlGetCompressionWorkSpaceSize)(USHORT, PULONG, PULONG);
typedef LONG (NTAPI *PFN_RtlCompressBuffer)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, ULONG, PULONG, PVOID);

#ifndef COMPRESSION_FORMAT_LZNT1
#define COMPRESSION_FORMAT_LZNT1   0x0002
#endif
#ifndef COMPRESSION_ENGINE_MAXIMUM
#define COMPRESSION_ENGINE_MAXIMUM 0x0100
#endif

static bool read_all(const char *path, std::vector<uint8_t> &out) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return false; }
    out.resize((size_t)sz);
    if (sz > 0 && fread(out.data(), 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        return false;
    }
    fclose(f);
    return true;
}

/* Usage: pack_payload.exe <output_bin> <rel_name1>=<src_path1> [<rel_name2>=<src_path2> ...] */
int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: pack_payload <out.bin> <name=path>...\n");
        return 1;
    }

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto pGetWs = (PFN_RtlGetCompressionWorkSpaceSize)(void *)GetProcAddress(ntdll, "RtlGetCompressionWorkSpaceSize");
    auto pComp  = (PFN_RtlCompressBuffer)(void *)GetProcAddress(ntdll, "RtlCompressBuffer");
    if (!pGetWs || !pComp) {
        fprintf(stderr, "RtlCompressBuffer unavailable\n");
        return 2;
    }

    USHORT fmt = COMPRESSION_FORMAT_LZNT1 | COMPRESSION_ENGINE_MAXIMUM;
    ULONG wsBufSz = 0, wsFragSz = 0;
    if (pGetWs(fmt, &wsBufSz, &wsFragSz) != 0) return 3;
    std::vector<uint8_t> ws(wsBufSz);

    FILE *out = fopen(argv[1], "wb");
    if (!out) {
        fprintf(stderr, "Cannot open output %s\n", argv[1]);
        return 4;
    }

    uint32_t magic = 0x50373641u; /* 'A67P' */
    uint32_t count = (uint32_t)(argc - 2);
    fwrite(&magic, 4, 1, out);
    fwrite(&count, 4, 1, out);

    uint64_t totalOrig = 0, totalComp = 0;
    for (int i = 2; i < argc; i++) {
        const char *arg = argv[i];
        const char *eq = strchr(arg, '=');
        if (!eq) { fclose(out); return 5; }
        std::string relName(arg, (size_t)(eq - arg));
        const char *srcPath = eq + 1;

        std::vector<uint8_t> raw;
        if (!read_all(srcPath, raw)) {
            fprintf(stderr, "Cannot read %s\n", srcPath);
            fclose(out);
            return 6;
        }

        std::vector<uint8_t> comp(raw.size() + 65536);
        ULONG finalCompSz = 0;
        LONG st = -1;
        if (!raw.empty()) {
            st = pComp(fmt, raw.data(), (ULONG)raw.size(),
                       comp.data(), (ULONG)comp.size(), 4096, &finalCompSz, ws.data());
        }

        uint32_t nameLen = (uint32_t)relName.size();
        uint32_t origSz  = (uint32_t)raw.size();
        uint32_t compSz  = 0;
        const uint8_t *writePtr = raw.data();
        if (st == 0 && finalCompSz > 0 && finalCompSz < raw.size()) {
            compSz = (uint32_t)finalCompSz;
            writePtr = comp.data();
        } else {
            compSz = origSz; /* stored uncompressed if incompressible */
        }

        fwrite(&nameLen, 4, 1, out);
        fwrite(relName.data(), 1, nameLen, out);
        fwrite(&origSz, 4, 1, out);
        fwrite(&compSz, 4, 1, out);
        if (compSz > 0) fwrite(writePtr, 1, compSz, out);

        totalOrig += origSz;
        totalComp += compSz;
    }

    fclose(out);
    printf("Packed %u files: %.1f KB -> %.1f KB (%.0f%%)\n",
           count, (double)totalOrig / 1024.0, (double)totalComp / 1024.0,
           totalOrig ? (100.0 * (double)totalComp / (double)totalOrig) : 100.0);
    return 0;
}
