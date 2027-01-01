#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <gdiplus.h>
#include <objidl.h>
#include <stdint.h>
#include <stdio.h>
#include <vector>

using namespace Gdiplus;

static CLSID get_png_encoder_clsid(void) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    std::vector<uint8_t> buf(size);
    ImageCodecInfo *pInfo = (ImageCodecInfo *)buf.data();
    GetImageEncoders(num, size, pInfo);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(pInfo[i].MimeType, L"image/png") == 0)
            return pInfo[i].Clsid;
    }
    CLSID z = {};
    return z;
}

static void add_round(GraphicsPath &p, RectF r, REAL rad) {
    REAL d = rad * 2.0f;
    p.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

static void render_studio_icon(int sz, CLSID pngClsid, std::vector<uint8_t> &outPng) {
    Bitmap bmp(sz, sz, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeHighQuality);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.Clear(Color(0, 0, 0, 0));

        REAL s = (REAL)sz;
        REAL pad = s * 0.055f;
        RectF card(pad, pad, s - pad * 2.0f, s - pad * 2.0f);

        /* Deep obsidian rounded-square app tile */
        GraphicsPath tilePath;
        add_round(tilePath, card, s * 0.23f);
        LinearGradientBrush bgBr(PointF(0, 0), PointF(s, s),
                                 Color(255, 19, 29, 48), Color(255, 10, 15, 25));
        g.FillPath(&bgBr, &tilePath);

        /* Glowing cyan/emerald rim */
        Pen rimPen(Color(230, 34, 197, 168), s * 0.032f);
        g.DrawPath(&rimPen, &tilePath);

        /* Outer soft radar ring */
        REAL rPad = s * 0.19f;
        Pen ringPen(Color(65, 56, 189, 248), s * 0.024f);
        g.DrawEllipse(&ringPen, rPad, rPad, s - rPad * 2.0f, s - rPad * 2.0f);

        /* 5 symmetric studio equalizer / AES67 audio wave bars */
        const float heights[5] = { 0.22f, 0.42f, 0.56f, 0.38f, 0.20f };
        REAL barW = s * 0.082f;
        REAL gap  = s * 0.046f;
        REAL totalW = 5.0f * barW + 4.0f * gap;
        REAL startX = (s - totalW) * 0.5f;

        for (int i = 0; i < 5; i++) {
            REAL bh = s * heights[i];
            REAL bx = startX + (REAL)i * (barW + gap);
            REAL by = (s - bh) * 0.5f;
            RectF brc(bx, by, barW, bh);
            GraphicsPath bp;
            add_round(bp, brc, barW * 0.5f);
            Color topC = (i == 2) ? Color(255, 52, 211, 153) : Color(255, 56, 189, 248);
            Color botC = (i == 2) ? Color(255, 5, 150, 105)  : Color(255, 14, 116, 144);
            LinearGradientBrush bGrad(PointF(bx, by), PointF(bx, by + bh), topC, botC);
            g.FillPath(&bGrad, &bp);
        }

        /* PTP clock lock indicator dot at top-right of tile */
        REAL dotD = s * 0.105f;
        SolidBrush glowDot(Color(95, 16, 185, 129));
        SolidBrush coreDot(Color(255, 52, 211, 153));
        g.FillEllipse(&glowDot, s * 0.72f - dotD * 0.25f, s * 0.20f - dotD * 0.25f, dotD * 1.5f, dotD * 1.5f);
        g.FillEllipse(&coreDot, s * 0.72f, s * 0.20f, dotD, dotD);
    }

    IStream *stm = NULL;
    CreateStreamOnHGlobal(NULL, TRUE, &stm);
    bmp.Save(stm, &pngClsid, NULL);

    STATSTG st = {};
    stm->Stat(&st, STATFLAG_NONAME);
    ULONG len = (ULONG)st.cbSize.QuadPart;
    outPng.resize(len);
    LARGE_INTEGER zero = {};
    stm->Seek(zero, STREAM_SEEK_SET, NULL);
    ULONG rd = 0;
    stm->Read(outPng.data(), len, &rd);
    stm->Release();
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    GdiplusStartupInput gsi;
    ULONG_PTR tok = 0;
    GdiplusStartup(&tok, &gsi, NULL);

    CLSID pngClsid = get_png_encoder_clsid();
    const int sizes[5] = { 256, 64, 48, 32, 16 };
    std::vector<uint8_t> pngs[5];
    for (int i = 0; i < 5; i++) {
        render_studio_icon(sizes[i], pngClsid, pngs[i]);
    }

    FILE *f = fopen(argv[1], "wb");
    if (!f) return 2;

    uint16_t hdr[3] = { 0, 1, 5 };
    fwrite(hdr, 2, 3, f);

    uint32_t offset = 6 + 5 * 16;
    for (int i = 0; i < 5; i++) {
        uint8_t ent[16] = {};
        ent[0] = (sizes[i] == 256) ? 0 : (uint8_t)sizes[i];
        ent[1] = (sizes[i] == 256) ? 0 : (uint8_t)sizes[i];
        ent[4] = 1; ent[5] = 0;  /* planes = 1 */
        ent[6] = 32; ent[7] = 0; /* 32 bpp */
        uint32_t szBytes = (uint32_t)pngs[i].size();
        memcpy(ent + 8,  &szBytes, 4);
        memcpy(ent + 12, &offset,  4);
        fwrite(ent, 1, 16, f);
        offset += szBytes;
    }
    for (int i = 0; i < 5; i++) {
        fwrite(pngs[i].data(), 1, pngs[i].size(), f);
    }
    fclose(f);
    GdiplusShutdown(tok);
    return 0;
}
