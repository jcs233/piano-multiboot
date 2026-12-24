// SPDX-License-Identifier: BSD-2-Clause-Patent
// 1..6 system cards on the inherited Piano 3200x2136 framebuffer
// with EL1 1:1 MMU + WBWA sprite cache + Normal-NC 64-byte burst dirty-rect
// blitting + 60fps Ease-Out animations + Nanosic WN8030 magnetic keyboard.
#include "BootSelect.h"
#include "BootRequest.h"
#include "EarlyKeys.h"
#include "EarlyPogo.h"
#include "MenuGlyphs.h"
#include "MenuKeys.h"
#include "SplashRotation.h"

#ifndef PIANO_HOST_TEST
void *memset(void *Target, int Value, unsigned long Bytes) {
  volatile unsigned char *P = Target;
  for (unsigned long I = 0; I < Bytes; ++I) P[I] = (unsigned char)Value;
  return Target;
}
void *memcpy(void *Target, const void *Source, unsigned long Bytes) {
  volatile unsigned char *To = Target;
  const unsigned char *From = Source;
  for (unsigned long I = 0; I < Bytes; ++I) To[I] = From[I];
  return Target;
}
#endif

#define FRAME_BASE   0xFC800000ULL

#ifdef PIANO_HOST_FRAME_PTR
extern uint32_t *PianoHostFrameBuffer;
static uint32_t gHostBackBuf[PANEL_W * PANEL_H];
static uint32_t gHostSprites[6000000];
static uint8_t  gHostMask[224 * 224];
#define GET_HW_FB()   ((uint32_t *)PianoHostFrameBuffer)
#define GET_BACKBUF() (gHostBackBuf)
#define GET_SPRITES() (gHostSprites)
#define GET_MASK()    (gHostMask)
#else
#define GET_HW_FB()   ((uint32_t *)(uintptr_t)FRAME_BASE)
#define GET_BACKBUF() ((uint32_t *)(uintptr_t)PIANO_UI_BACKBUF_ADDR)
#define GET_SPRITES() ((uint32_t *)(uintptr_t)PIANO_UI_SPRITES_ADDR)
#define GET_MASK()    ((uint8_t  *)(uintptr_t)PIANO_UI_MASK_ADDR)
#endif

#define MAX_CARDS  PIANO_MAX_ENTRIES
#define MASK_MAX   224
#define CARD_LIFT  24
#define CARD_EXH   24
#define SPR_PAD    16  /* Two sprite margins must fit even in the six-card gap. */
#define UI_BG_TOP  0x111621U
#define UI_BG_BOT  0x070709U
#define UI_PRIMARY 0x3482FFU
#define UI_TEXT    0xF6F7FAU
#define UI_MUTED   0xACAFBAU
#define UI_TRACK   0x303239U
#define UI_PAUSED  0xFFB443U
#define BOOT_TIMEOUT_SEC 5U

typedef struct {
  uint32_t EntryIdx;
  uint32_t Kind;
  uint32_t IconKind;
  uint32_t AccentRgb;
  char     Name[16];
} UI_CARD_ITEM;

typedef struct {
  uint32_t     CardCount;
  UI_CARD_ITEM Cards[MAX_CARDS];
  int32_t      CardW;
  int32_t      CardH;
  int32_t      CardGap;
  int32_t      Columns;
  int32_t      RowGap;
  int32_t      CardYIdl;
  int32_t      SprW;
  int32_t      SprH;
  int32_t      IconBox;
  int32_t      IconY;
  int32_t      TitleY;
  int32_t      TitleH;
} UI_LAYOUT;

/* Non-zero initialized in .data so ELF has zero .bss and zero GOT/relocations */
static UI_LAYOUT gLayout = {
  .CardCount = 1U,
  .Cards = { { 0U, PIANO_ENTRY_KIND_ANDROID, PIANO_ICON_ANDROID, 0x3DDC84U, "ANDROID" } },
  .CardW = 816, .CardH = 780, .CardGap = 80, .Columns = 1, .CardYIdl = 668,
  .SprW = 848, .SprH = 836, .IconBox = 220, .IconY = 176, .TitleY = 480, .TitleH = 52
};

#define CARD_COUNT    (gLayout.CardCount)
#define CARD_W        (gLayout.CardW)
#define CARD_H        (gLayout.CardH)
#define CARD_GAP      (gLayout.CardGap)
#define CARD_Y_IDL    (gLayout.CardYIdl)
#define SPR_W         (gLayout.SprW)
#define SPR_H         (gLayout.SprH)
#define ICON_BOX      (gLayout.IconBox)
#define ICON_Y        (gLayout.IconY)
#define TITLE_Y       (gLayout.TitleY)
#define TITLE_H       (gLayout.TitleH)

/* The physical DPU buffer always has a 3200-pixel stride. Only the logical
 * back buffer changes shape. The nonzero sentinel keeps state out of .bss. */
static uint32_t gOrientation = 8U;
#define ROTATION (gOrientation & 3U)
#define PORTRAIT (gOrientation & 1U)
#define FRAME_WIDTH  (PORTRAIT ? PANEL_H : PANEL_W)
#define FRAME_HEIGHT (PORTRAIT ? PANEL_W : PANEL_H)
#define CENTER_X ((int32_t)FRAME_WIDTH / 2)
#define BOTTOM_SHIFT ((int32_t)FRAME_HEIGHT - (int32_t)PANEL_H)

void PianoEarlySetMenuRotation(unsigned Preference) {
  gOrientation = 8U | (Preference & 7U);
}

static void CopyCardName(char Dst[16], const char *Src) {
  unsigned Len = 0U;
  int LastSpace = 1;
  for (unsigned I = 0U; Src[I] && Len < 15U; ++I) {
    char C = Src[I];
    if (C >= 'a' && C <= 'z') C = (char)(C - 'a' + 'A');
    if ((C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') ||
        C == '-' || C == '_' || C == '.' || C == '+') {
      Dst[Len++] = C;
      LastSpace = 0;
    } else if (C == ' ' && !LastSpace) {
      Dst[Len++] = ' ';
      LastSpace = 1;
    }
  }
  while (Len > 0U && Dst[Len - 1U] == ' ') --Len;
  if (Len == 0U) {
    Dst[0] = 'O'; Dst[1] = 'S'; Len = 2U;
  }
  for (unsigned I = Len; I < 16U; ++I) Dst[I] = '\0';
}

static void ConfigureLayoutFromMeta(const PIANO_MULTI_META *Meta, uint32_t HiddenMask) {
  uint32_t N = 0U;
  uint32_t Count = (Meta && Meta->EntryCount <= PIANO_MAX_ENTRIES) ? Meta->EntryCount : 0U;
  for (uint32_t I = 0U; I < Count && N < MAX_CARDS; ++I) {
    const PIANO_BOOT_ENTRY *E = &Meta->Entries[I];
    if (I > 0U) {
      if (!(E->Flags & PIANO_EF_PRESENT)) continue;
      if (E->Flags & PIANO_EF_HIDDEN) continue;
      if (HiddenMask & (1U << I)) continue;
    }
    UI_CARD_ITEM *C = &gLayout.Cards[N++];
    C->EntryIdx  = I;
    C->Kind      = E->Kind;
    C->IconKind  = E->IconKind;
    C->AccentRgb = (E->AccentRgb & 0xFFFFFFU) ? (E->AccentRgb & 0xFFFFFFU) : 0x38BDF8U;
    CopyCardName(C->Name, E->Name);
  }
  if (N == 0U) {
    gLayout.Cards[0].EntryIdx = 0U;
    gLayout.Cards[0].Kind = PIANO_ENTRY_KIND_ANDROID;
    gLayout.Cards[0].IconKind = PIANO_ICON_ANDROID;
    gLayout.Cards[0].AccentRgb = 0x3DDC84U;
    CopyCardName(gLayout.Cards[0].Name, "ANDROID");
    N = 1U;
  }
  gLayout.CardCount = N;
  /* Keep every visible group centered, including after filtering hidden entries. */
  static const struct { int16_t Width, Height, Gap, Icon, Title; } Sizes[MAX_CARDS] = {
    { 816, 780, 80, 220, 52 }, { 816, 780, 80, 220, 52 },
    { 736, 780, 64, 220, 52 }, { 632, 760, 56, 212, 48 },
    { 516, 710, 48, 198, 42 }, { 432, 680, 40, 186, 36 }
  };
  gLayout.CardW   = Sizes[N - 1U].Width;
  gLayout.CardH   = Sizes[N - 1U].Height;
  gLayout.CardGap = Sizes[N - 1U].Gap;
  gLayout.IconBox = Sizes[N - 1U].Icon;
  gLayout.TitleH  = Sizes[N - 1U].Title;
  gLayout.Columns = (int32_t)N;
  gLayout.RowGap = 0;
  gLayout.CardYIdl = 1058 - CARD_H / 2;
  if (PORTRAIT) {
    /* The last row is centered independently. Vertical dirty rectangles include
     * both the 88-pixel entrance slide and the active card's extra height. */
    gLayout.Columns = N <= 2U ? 1 : 2;
    gLayout.RowGap = 176;
    gLayout.CardW = N <= 2U ? 940 : N <= 4U ? 800 : 700;
    gLayout.CardH = N <= 4U ? 728 : 540;
    gLayout.CardGap = 64;
    gLayout.IconBox = N <= 4U ? 216 : 184;
    gLayout.TitleH = N <= 4U ? 52 : 42;
    int32_t Rows = ((int32_t)N + gLayout.Columns - 1) / gLayout.Columns;
    gLayout.CardYIdl = 1530 - (Rows * CARD_H + (Rows - 1) * gLayout.RowGap) / 2;
  }
  gLayout.IconY = CARD_H * 37 / 100 - ICON_BOX / 2;
  gLayout.TitleY = CARD_H * 62 / 100;
  gLayout.SprW = gLayout.CardW + SPR_PAD * 2;
  gLayout.SprH = gLayout.CardH + CARD_EXH + SPR_PAD * 2;
}

/* Non-zero volatile sentinel in .data prevents Clang GlobalOpt bool-shrinking into .bss */
#define CHOOSER_NOT_RENDERED 0x5A5A5A5AU
#define CHOOSER_RENDERED     0xA5A5A5A5U
static volatile uint32_t gChooserRendered = CHOOSER_NOT_RENDERED;

/* Keep the language in initialized data. A menu shortcut changes only this boot. */
static volatile uint32_t gMenuChinese = 1U;
void PianoEarlySetMenuEnglish(int English) { gMenuChinese = !English; }
int PianoEarlyMenuEnglish(void) { return !gMenuChinese; }
#define UI_TEXT_FOR(Zh, En) (gMenuChinese ? (Zh) : (En))

/* ============================================================================
 * Pure Integer Math & ARGB Pixel Compositing (zero float, zero NEON)
 * ============================================================================ */
static inline int32_t IMin(int32_t A, int32_t B) { return A < B ? A : B; }
static inline int32_t IMax(int32_t A, int32_t B) { return A > B ? A : B; }
static inline int32_t IClamp(int32_t V, int32_t Lo, int32_t Hi) {
  return V < Lo ? Lo : (V > Hi ? Hi : V);
}

static uint32_t ISqrt64(uint64_t N) {
  uint64_t Root = 0, Bit = 1ULL << 62;
  while (Bit > N) Bit >>= 2;
  while (Bit) {
    if (N >= Root + Bit) { N -= Root + Bit; Root = (Root >> 1) + Bit; }
    else { Root >>= 1; }
    Bit >>= 2;
  }
  return (uint32_t)Root;
}

static inline uint32_t LerpRgb(uint32_t C0, uint32_t C1, uint32_t T255) {
  if (T255 == 0U) return C0;
  if (T255 >= 255U) return C1;
  uint32_t Inv = 255U - T255;
  uint32_t R = (((C0 >> 16) & 0xFFU) * Inv + ((C1 >> 16) & 0xFFU) * T255 + 127U) / 255U;
  uint32_t G = (((C0 >> 8)  & 0xFFU) * Inv + ((C1 >> 8)  & 0xFFU) * T255 + 127U) / 255U;
  uint32_t B = (( C0        & 0xFFU) * Inv + ( C1        & 0xFFU) * T255 + 127U) / 255U;
  return (R << 16) | (G << 8) | B;
}

/* Direct splash/error drawing can run after the UI cache has been reused by
 * the OS loader. Map those pixels in place without touching the staging area. */
static inline size_t PanelOffset(uint32_t X, uint32_t Y) {
  switch (ROTATION) {
    case 1: return X * PANEL_W + PANEL_W - 1U - Y;
    case 2: return (PANEL_H - 1U - Y) * PANEL_W + PANEL_W - 1U - X;
    case 3: return (PANEL_H - 1U - X) * PANEL_W + Y;
    default: return Y * PANEL_W + X;
  }
}

static inline size_t PixelOffset(uint32_t *Buf, int32_t Stride, int32_t X, int32_t Y) {
  if (Buf == GET_HW_FB()) return PanelOffset((uint32_t)X, (uint32_t)Y);
  return (size_t)Y * (size_t)Stride + (size_t)X;
}

/* Porter-Duff source-over into an ARGB (top byte = alpha) canvas */
static inline void CanvasBlendArgb(uint32_t *Buf, int32_t Stride, int32_t W, int32_t H,
                                   int32_t X, int32_t Y, uint32_t Color, uint32_t Sa, int HasAlpha) {
  if (Sa == 0U || X < 0 || Y < 0 || X >= W || Y >= H) return;
  uint32_t *P = &Buf[PixelOffset(Buf, Stride, X, Y)];
  if (!HasAlpha) {
    *P = (Sa >= 255U) ? (Color & 0xFFFFFFU) : LerpRgb(*P, Color, Sa);
    return;
  }
  if (Sa >= 255U) {
    *P = (0xFFU << 24) | (Color & 0xFFFFFFU);
    return;
  }
  uint32_t Dst = *P;
  uint32_t Da = (Dst >> 24) & 0xFFU;
  if (Da == 0U) {
    *P = (Sa << 24) | (Color & 0xFFFFFFU);
    return;
  }
  uint32_t InvSa = 255U - Sa;
  uint32_t OutA = Sa + (Da * InvSa + 127U) / 255U;
  if (OutA == 0U) { *P = 0U; return; }
  uint32_t Sr = (Color >> 16) & 0xFFU, Sg = (Color >> 8) & 0xFFU, Sb = Color & 0xFFU;
  uint32_t Dr = (Dst >> 16) & 0xFFU,   Dg = (Dst >> 8) & 0xFFU,   Db = Dst & 0xFFU;
  uint32_t Wd = (Da * InvSa + 127U) / 255U;
  uint32_t Or = (Sr * Sa + Dr * Wd + OutA / 2U) / OutA;
  uint32_t Og = (Sg * Sa + Dg * Wd + OutA / 2U) / OutA;
  uint32_t Ob = (Sb * Sa + Db * Wd + OutA / 2U) / OutA;
  if (Or > 255U) Or = 255U;
  if (Og > 255U) Og = 255U;
  if (Ob > 255U) Ob = 255U;
  if (OutA > 255U) OutA = 255U;
  *P = (OutA << 24) | (Or << 16) | (Og << 8) | Ob;
}

typedef struct {
  uint32_t *Buf;
  int32_t Stride, W, H;
  int HasAlpha;
} UI_CANVAS;

static inline int32_t SdfRoundedBoxQ4(int32_t Px, int32_t Py,
                                      int32_t X0, int32_t Y0, int32_t X1, int32_t Y1, int32_t R) {
  int32_t Cx2 = X0 + X1, Cy2 = Y0 + Y1;
  int32_t Hw2 = (X1 - X0) - 2 * R, Hh2 = (Y1 - Y0) - 2 * R;
  if (Hw2 < 0) Hw2 = 0;
  if (Hh2 < 0) Hh2 = 0;
  int32_t Dx2 = (2 * Px + 1) - Cx2, Dy2 = (2 * Py + 1) - Cy2;
  if (Dx2 < 0) Dx2 = -Dx2;
  if (Dy2 < 0) Dy2 = -Dy2;
  int32_t Qx2 = Dx2 - Hw2, Qy2 = Dy2 - Hh2;
  if (Qx2 <= 0 && Qy2 <= 0) {
    int32_t M2 = Qx2 > Qy2 ? Qx2 : Qy2;
    return (M2 - 2 * R) * 8;
  }
  int32_t Ox2 = Qx2 > 0 ? Qx2 : 0, Oy2 = Qy2 > 0 ? Qy2 : 0;
  uint64_t Sum = (uint64_t)(int64_t)Ox2 * (uint64_t)(int64_t)Ox2 +
                 (uint64_t)(int64_t)Oy2 * (uint64_t)(int64_t)Oy2;
  return (int32_t)ISqrt64(Sum * 64ULL) - (R * 16);
}

static void DrawRoundedRect(const UI_CANVAS *Cv, int32_t X, int32_t Y, int32_t W, int32_t H, int32_t R,
                            uint32_t FillTop, uint32_t FillBot, uint32_t FillAlpha,
                            int32_t BorderW, uint32_t BorderTop, uint32_t BorderBot, uint32_t BorderAlpha,
                            int32_t GlowR, uint32_t GlowColor, uint32_t GlowMaxAlpha) {
  int32_t X0 = X, Y0 = Y, X1 = X + W, Y1 = Y + H;
  int32_t Pad = GlowR > 2 ? GlowR : 2;
  int32_t Bx0 = IMax(0, X0 - Pad), By0 = IMax(0, Y0 - Pad);
  int32_t Bx1 = IMin(Cv->W, X1 + Pad), By1 = IMin(Cv->H, Y1 + Pad);
  int32_t InX0 = X0 + R + BorderW + 2, InX1 = X1 - R - BorderW - 2;
  int32_t InY0 = Y0 + R + BorderW + 2, InY1 = Y1 - R - BorderW - 2;
  int32_t BwQ4 = BorderW * 16;

  for (int32_t Py = By0; Py < By1; ++Py) {
    uint32_t Ty = (uint32_t)IClamp((Py - Y0) * 255 / (H > 1 ? H - 1 : 1), 0, 255);
    uint32_t RowFill = LerpRgb(FillTop, FillBot, Ty);
    uint32_t RowBrd  = LerpRgb(BorderTop, BorderBot, Ty);
    int InMidY = (Py >= InY0 && Py < InY1);
    uint32_t SolidFill = Cv->HasAlpha ? ((0xFFU << 24) | RowFill) : RowFill;

    for (int32_t Px = Bx0; Px < Bx1; ++Px) {
      if (InMidY && Px >= InX0 && Px < InX1) {
        if (FillAlpha >= 255U) Cv->Buf[PixelOffset(Cv->Buf, Cv->Stride, Px, Py)] = SolidFill;
        else if (FillAlpha > 0U) CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, Px, Py, RowFill, FillAlpha, Cv->HasAlpha);
        continue;
      }
      int32_t D = SdfRoundedBoxQ4(Px, Py, X0, Y0, X1, Y1, R);
      if (GlowR > 0 && GlowMaxAlpha > 0U && D > -8 && D < GlowR * 16) {
        int32_t G = D < 0 ? 0 : D;
        int32_t Rem = GlowR * 16 - G;
        uint32_t GA = (uint32_t)(((uint64_t)Rem * (uint64_t)Rem * GlowMaxAlpha) /
                                 ((uint64_t)(GlowR * 16) * (uint64_t)(GlowR * 16)));
        if (GA > 0U) CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, Px, Py, GlowColor, GA, Cv->HasAlpha);
      }
      if (D >= 16) continue;
      uint32_t OutCov = (uint32_t)IClamp(128 - D * 16, 0, 255);
      if (!OutCov) continue;
      if (BorderW > 0 && BorderAlpha > 0U && D > -BwQ4 - 16) {
        uint32_t InCov = (uint32_t)IClamp(128 - (D + BwQ4) * 16, 0, 255);
        uint32_t EdgeCov = OutCov > InCov ? OutCov - InCov : 0U;
        if (InCov > 0U && FillAlpha > 0U)
          CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, Px, Py, RowFill, (InCov * FillAlpha) / 255U, Cv->HasAlpha);
        if (EdgeCov > 0U)
          CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, Px, Py, RowBrd, (EdgeCov * BorderAlpha) / 255U, Cv->HasAlpha);
      } else if (FillAlpha > 0U) {
        CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, Px, Py, RowFill, (OutCov * FillAlpha) / 255U, Cv->HasAlpha);
      }
    }
  }
}

static void DrawPill(const UI_CANVAS *Cv, int32_t X, int32_t Y, int32_t W, int32_t H, int32_t R,
                     uint32_t Fill, uint32_t FillAlpha,
                     int32_t BorderW, uint32_t Border, uint32_t BorderAlpha) {
  DrawRoundedRect(Cv, X, Y, W, H, R, Fill, Fill, FillAlpha, BorderW, Border, Border, BorderAlpha, 0, 0, 0);
}

static void DrawDisc(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, int32_t R, uint32_t Color, uint32_t Alpha) {
  int32_t X0 = IMax(0, Cx - R - 2), Y0 = IMax(0, Cy - R - 2);
  int32_t X1 = IMin(Cv->W, Cx + R + 3), Y1 = IMin(Cv->H, Cy + R + 3);
  int32_t Rq4 = R * 16;
  for (int32_t Y = Y0; Y < Y1; ++Y) {
    int32_t Dy = (Y - Cy) * 16;
    int64_t Dy2 = (int64_t)Dy * Dy;
    for (int32_t X = X0; X < X1; ++X) {
      int32_t Dx = (X - Cx) * 16;
      int32_t D = (int32_t)ISqrt64((uint64_t)((int64_t)Dx * Dx + Dy2)) - Rq4;
      if (D < 16) {
        uint32_t Cov = (uint32_t)IClamp(128 - D * 16, 0, 255);
        CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, X, Y, Color, (Cov * Alpha) / 255U, Cv->HasAlpha);
      }
    }
  }
}

/* ============================================================================
 * Union-Coverage Mask Canvas for Vector Font & Vector Icons
 * ============================================================================ */
static void MaskClear(int32_t W, int32_t H) {
  uint8_t *M = GET_MASK();
  for (int32_t I = 0; I < W * H; ++I) M[I] = 0;
}
static inline void MaskMax(int32_t X, int32_t Y, int32_t W, int32_t H, uint8_t Cov) {
  if (X >= 0 && Y >= 0 && X < W && Y < H) {
    uint8_t *P = &GET_MASK()[Y * W + X];
    if (Cov > *P) *P = Cov;
  }
}
static void MaskCapsuleQ4(int32_t W, int32_t H,
                          int32_t Ax, int32_t Ay, int32_t Bx, int32_t By, int32_t Rq4) {
  int32_t MinX = IMax(0, (IMin(Ax, Bx) - Rq4 - 24) >> 4);
  int32_t MaxX = IMin(W - 1, (IMax(Ax, Bx) + Rq4 + 24) >> 4);
  int32_t MinY = IMax(0, (IMin(Ay, By) - Rq4 - 24) >> 4);
  int32_t MaxY = IMin(H - 1, (IMax(Ay, By) + Rq4 + 24) >> 4);
  int64_t Vx = Bx - Ax, Vy = By - Ay;
  int64_t Len2 = Vx * Vx + Vy * Vy;
  int64_t MaxD2 = (int64_t)(Rq4 + 16) * (Rq4 + 16);

  for (int32_t Y = MinY; Y <= MaxY; ++Y) {
    int32_t Py = (Y << 4) + 8;
    for (int32_t X = MinX; X <= MaxX; ++X) {
      int32_t Px = (X << 4) + 8;
      int64_t Wx = Px - Ax, Wy = Py - Ay;
      int64_t Dx, Dy;
      if (Len2 == 0) {
        Dx = Wx; Dy = Wy;
      } else {
        int64_t Dot = Wx * Vx + Wy * Vy;
        if (Dot <= 0) { Dx = Wx; Dy = Wy; }
        else if (Dot >= Len2) { Dx = Px - Bx; Dy = Py - By; }
        else {
          int64_t Cx = Ax + (Vx * Dot) / Len2;
          int64_t Cy = Ay + (Vy * Dot) / Len2;
          Dx = Px - Cx; Dy = Py - Cy;
        }
      }
      int64_t D2 = Dx * Dx + Dy * Dy;
      if (D2 < MaxD2) {
        int32_t D = (int32_t)ISqrt64((uint64_t)D2) - Rq4;
        uint8_t Cov = (uint8_t)IClamp(128 - D * 16, 0, 255);
        MaskMax(X, Y, W, H, Cov);
      }
    }
  }
}

static const int16_t kCos32[33] = {
   1000,  981,  924,  831,  707,  556,  383,  195,
      0, -195, -383, -556, -707, -831, -924, -981,
  -1000, -981, -924, -831, -707, -556, -383, -195,
      0,  195,  383,  556,  707,  831,  924,  981, 1000
};
static const int16_t kSin32[33] = {
      0,  195,  383,  556,  707,  831,  924,  981,
   1000,  981,  924,  831,  707,  556,  383,  195,
      0, -195, -383, -556, -707, -831, -924, -981,
  -1000, -981, -924, -831, -707, -556, -383, -195, 0
};

static void MaskArcQ4(int32_t W, int32_t H,
                      int32_t Cx, int32_t Cy, int32_t Rx, int32_t Ry,
                      int32_t A0, int32_t A1, int32_t Rq4) {
  int32_t Step = A1 >= A0 ? 1 : -1;
  int32_t Prev = A0;
  for (int32_t A = A0 + Step; ; A += Step) {
    int32_t I0 = ((Prev % 32) + 32) % 32;
    int32_t I1 = ((A % 32) + 32) % 32;
    MaskCapsuleQ4(W, H,
                  Cx + (Rx * kCos32[I0]) / 1000, Cy + (Ry * kSin32[I0]) / 1000,
                  Cx + (Rx * kCos32[I1]) / 1000, Cy + (Ry * kSin32[I1]) / 1000, Rq4);
    Prev = A;
    if (A == A1) break;
  }
}

static void MaskBlit(const UI_CANVAS *Cv, int32_t DstX, int32_t DstY, int32_t W, int32_t H,
                     uint32_t ColorTop, uint32_t ColorBot, uint32_t Alpha) {
  const uint8_t *Mask = GET_MASK();
  for (int32_t Y = 0; Y < H; ++Y) {
    uint32_t C = (ColorTop == ColorBot) ? ColorTop : LerpRgb(ColorTop, ColorBot, (uint32_t)(Y * 255 / (H > 1 ? H - 1 : 1)));
    for (int32_t X = 0; X < W; ++X) {
      uint8_t M = Mask[Y * W + X];
      if (M) CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, DstX + X, DstY + Y, C, (M * Alpha) / 255U, Cv->HasAlpha);
    }
  }
}

/* ============================================================================
 * Clean Geometric Vector Sans-Serif Font (Zero relocations, razor-sharp AA)
 * ============================================================================ */
static int32_t GlyphAdvancePct(char Ch) {
  if (Ch >= 'a' && Ch <= 'z') Ch = (char)(Ch - 'a' + 'A');
  switch (Ch) {
    case ' ': return 44;
    case 'I': return 28;
    case '1': return 52;
    case 'L': return 64;
    case 'F': case 'E': case 'J': case 'T': return 68;
    case 'M': case 'W': return 94;
    case '.': case ':': return 26;
    case '-': case '+': case '/': return 62;
    case '_': return 68;
    case '<': case '>': case '[': case ']': return 68;
    default:  return 76;
  }
}

#define GX(v) (PadQ4 + ((v) * ScaleQ4) / 100)
#define GY(v) (PadQ4 + ((v) * ScaleQ4) / 100)
#define GLINE(x0,y0,x1,y1) MaskCapsuleQ4(Mw, Mh, GX(x0), GY(y0), GX(x1), GY(y1), StrokeQ4)
#define GARC(cx,cy,rx,ry,a0,a1) MaskArcQ4(Mw, Mh, GX(cx), GY(cy), ((rx)*ScaleQ4)/100, ((ry)*ScaleQ4)/100, a0, a1, StrokeQ4)

static void RenderGlyphMask(char Ch, int32_t Mw, int32_t Mh, int32_t PadQ4, int32_t ScaleQ4, int32_t StrokeQ4) {
  if (Ch >= 'a' && Ch <= 'z') Ch = (char)(Ch - 'a' + 'A');
  switch (Ch) {
    case 'A': GLINE(8,100, 38,0); GLINE(38,0, 68,100); GLINE(18,68, 58,68); break;
    case 'B':
      GLINE(10,0, 10,100); GLINE(10,0, 44,0); GLINE(10,48, 46,48); GLINE(10,100, 46,100);
      GARC(44,24, 24,24, 24,40); GARC(46,74, 26,26, 24,40); break;
    case 'C': GARC(40,36, 32,36, 29,16); GLINE(8,36, 8,64); GARC(40,64, 32,36, 16,3); break;
    case 'D':
      GLINE(10,0, 10,100); GLINE(10,0, 34,0); GLINE(10,100, 34,100);
      GARC(34,36, 36,36, 24,32); GLINE(70,36, 70,64); GARC(34,64, 36,36, 0,8); break;
    case 'E': GLINE(10,0, 10,100); GLINE(10,0, 62,0); GLINE(10,49, 54,49); GLINE(10,100, 62,100); break;
    case 'F': GLINE(10,0, 10,100); GLINE(10,0, 62,0); GLINE(10,50, 52,50); break;
    case 'G':
      GARC(40,36, 32,36, 29,16); GLINE(8,36, 8,64); GARC(40,64, 32,36, 16,0);
      GLINE(72,64, 72,54); GLINE(44,54, 72,54); break;
    case 'H': GLINE(10,0, 10,100); GLINE(66,0, 66,100); GLINE(10,49, 66,49); break;
    case 'I': GLINE(14,0, 14,100); break;
    case 'J': GLINE(54,0, 54,68); GARC(31,68, 23,32, 0,15); break;
    case 'K': GLINE(10,0, 10,100); GLINE(66,0, 12,54); GLINE(28,39, 68,100); break;
    case 'L': GLINE(10,0, 10,100); GLINE(10,100, 58,100); break;
    case 'M': GLINE(10,100, 10,0); GLINE(10,0, 47,66); GLINE(47,66, 84,0); GLINE(84,0, 84,100); break;
    case 'N': GLINE(10,100, 10,0); GLINE(10,0, 66,100); GLINE(66,100, 66,0); break;
    case 'O': GARC(38,35, 30,35, 16,32); GLINE(8,35, 8,65); GLINE(68,35, 68,65); GARC(38,65, 30,35, 0,16); break;
    case 'P': GLINE(10,0, 10,100); GLINE(10,0, 42,0); GLINE(10,54, 42,54); GARC(42,27, 27,27, 24,40); break;
    case 'Q':
      GARC(38,35, 30,35, 16,32); GLINE(8,35, 8,65); GLINE(68,35, 68,65); GARC(38,65, 30,35, 0,16);
      GLINE(46,74, 72,104); break;
    case 'R':
      GLINE(10,0, 10,100); GLINE(10,0, 42,0); GLINE(10,52, 42,52);
      GARC(42,26, 26,26, 24,40); GLINE(42,52, 68,100); break;
    case 'S': GARC(38,25, 29,25, 30,10); GLINE(27,48, 49,52); GARC(38,75, 29,25, 26,46); break;
    case 'T': GLINE(4,0, 64,0); GLINE(34,0, 34,100); break;
    case 'U': GLINE(10,0, 10,66); GLINE(66,0, 66,66); GARC(38,66, 28,34, 0,16); break;
    case 'V': GLINE(6,0, 38,100); GLINE(38,100, 70,0); break;
    case 'W': GLINE(6,0, 24,100); GLINE(24,100, 47,26); GLINE(47,26, 70,100); GLINE(70,100, 88,0); break;
    case 'X': GLINE(10,0, 66,100); GLINE(66,0, 10,100); break;
    case 'Y': GLINE(8,0, 38,52); GLINE(68,0, 38,52); GLINE(38,52, 38,100); break;
    case 'Z': GLINE(10,0, 66,0); GLINE(66,0, 10,100); GLINE(10,100, 66,100); break;
    case '0': GARC(38,34, 29,34, 16,32); GLINE(9,34, 9,66); GLINE(67,34, 67,66); GARC(38,66, 29,34, 0,16); break;
    case '1': GLINE(14,22, 34,0); GLINE(34,0, 34,100); GLINE(12,100, 52,100); break;
    case '2': GARC(38,27, 28,27, 17,34); GLINE(63,40, 10,100); GLINE(10,100, 68,100); break;
    case '3': GARC(36,24, 27,24, 19,40); GARC(36,74, 29,26, 24,45); break;
    case '4': GLINE(52,100, 52,0); GLINE(52,0, 8,68); GLINE(8,68, 68,68); break;
    case '5': GLINE(62,0, 14,0); GLINE(14,0, 12,46); GLINE(12,46, 21,45); GARC(37,70, 29,30, 21,44); break;
    case '6': GARC(38,34, 29,34, 29,16); GLINE(9,34, 9,68); GARC(38,68, 29,32, 0,32); break;
    case '7': GLINE(10,0, 66,0); GLINE(66,0, 28,100); break;
    case '8': GARC(38,24, 24,24, 0,32); GARC(38,74, 28,26, 0,32); break;
    case '9': GARC(38,32, 29,32, 0,32); GLINE(67,32, 67,66); GARC(38,66, 29,34, 0,13); break;
    case '&': GARC(34,24, 20,22, 0,32); GLINE(20,38, 66,100); GARC(32,74, 24,26, 12,30); GLINE(64,54, 44,96); break;
    case '-': GLINE(10,52, 52,52); break;
    case '_': GLINE(6,98, 62,98); break;
    case '+': GLINE(10,52, 52,52); GLINE(31,31, 31,73); break;
    case '/': GLINE(14,96, 48,4); break;
    case '.': GLINE(13,94, 13,95); break;
    case ':': GLINE(13,34, 13,35); GLINE(13,78, 13,79); break;
    case '<': GLINE(50,18, 16,52); GLINE(16,52, 50,86); break;
    case '>': GLINE(18,18, 52,52); GLINE(52,52, 18,86); break;
    case '[': GLINE(48,18, 16,52); GLINE(16,52, 48,86); GLINE(16,52, 64,52); break; /* Left arrow */
    case ']': GLINE(22,18, 54,52); GLINE(54,52, 22,86); GLINE(6,52, 54,52); break;  /* Right arrow */
    default: break;
  }
}

#undef GX
#undef GY
#undef GLINE
#undef GARC

/* Only the built-in captions use three-byte UTF-8. OS names remain ASCII. */
static uint16_t NextGlyph(const char **Text) {
  const uint8_t *P = (const uint8_t *)*Text;
  if ((P[0] & 0xF0U) == 0xE0U && (P[1] & 0xC0U) == 0x80U && (P[2] & 0xC0U) == 0x80U) {
    *Text += 3;
    return (uint16_t)(((P[0] & 15U) << 12) | ((P[1] & 63U) << 6) | (P[2] & 63U));
  }
  ++(*Text);
  return P[0];
}

static int32_t GlyphWidth(uint16_t Ch, int32_t CapH) {
  return Ch > 127U ? CapH * 7 / 6 : GlyphAdvancePct((char)Ch) * CapH / 100;
}

static int32_t MeasureTextPx(const char *Str, int32_t CapH, int32_t TrackPct) {
  int32_t Total = 0;
  while (*Str) {
    Total += GlyphWidth(NextGlyph(&Str), CapH);
    if (*Str) Total += TrackPct * CapH / 100;
  }
  return Total;
}

static inline unsigned Coverage(const uint8_t *Glyph, unsigned Index) {
  return ((Glyph[Index / 4U] >> ((Index & 3U) * 2U)) & 3U) * 85U;
}

/* Bilinear interpolation, Q8 source coordinates. No heap or floating point. */
static void DrawHan(const UI_CANVAS *Cv, uint16_t Ch, int32_t X, int32_t Y, int32_t Size,
                    uint32_t Color, uint32_t Alpha) {
  unsigned I = 0;
  while (I < sizeof(kMenuCodepoints) / sizeof(kMenuCodepoints[0]) && kMenuCodepoints[I] != Ch) ++I;
  if (I == sizeof(kMenuCodepoints) / sizeof(kMenuCodepoints[0])) return;
  const uint8_t *Glyph = kMenuGlyphs[I];
  unsigned Step = (31U * 256U - 1U) / (unsigned)(Size - 1);
  for (int32_t Dy = 0; Dy < Size; ++Dy) {
    unsigned V = (unsigned)Dy * Step, Fy = V & 255U;
    for (int32_t Dx = 0; Dx < Size; ++Dx) {
      unsigned U = (unsigned)Dx * Step, Fx = U & 255U;
      unsigned Pos = (V >> 8) * 32U + (U >> 8);
      unsigned A = Coverage(Glyph, Pos) * (256U - Fx) + Coverage(Glyph, Pos + 1U) * Fx;
      unsigned B = Coverage(Glyph, Pos + 32U) * (256U - Fx) + Coverage(Glyph, Pos + 33U) * Fx;
      unsigned Opacity = (A * (256U - Fy) + B * Fy + 32768U) >> 16;
      if (Opacity) CanvasBlendArgb(Cv->Buf, Cv->Stride, Cv->W, Cv->H, X + Dx, Y + Dy,
                                  Color, Opacity * Alpha / 255U, Cv->HasAlpha);
    }
  }
}

static void DrawTextAA(const UI_CANVAS *Cv, const char *Str, int32_t X, int32_t Y, int32_t CapH,
                       int32_t StrokePx16, int32_t TrackPct, uint32_t Color, uint32_t Alpha) {
  int32_t PadPx = (StrokePx16 >> 4) + 4;
  int32_t PadQ4 = PadPx * 16, ScaleQ4 = CapH * 16;
  int32_t Mh = IMin(MASK_MAX, CapH + PadPx * 2 + 4);
  int32_t CurX = X;
  while (*Str) {
    uint16_t Ch = NextGlyph(&Str);
    int32_t Adv = GlyphWidth(Ch, CapH);
    if (Ch > 127U) {
      DrawHan(Cv, Ch, CurX, Y - (Adv - CapH) / 2, Adv, Color, Alpha);
    } else if (Ch != ' ') {
      int32_t Mw = IMin(MASK_MAX, Adv + PadPx * 2 + 6);
      MaskClear(Mw, Mh);
      RenderGlyphMask((char)Ch, Mw, Mh, PadQ4, ScaleQ4, StrokePx16);
      MaskBlit(Cv, CurX - PadPx, Y - PadPx, Mw, Mh, Color, Color, Alpha);
    }
    CurX += Adv + (TrackPct * CapH) / 100;
  }
}

static void DrawTextCentered(const UI_CANVAS *Cv, const char *Str, int32_t Cx, int32_t Y, int32_t CapH,
                             int32_t StrokePx16, int32_t TrackPct, uint32_t Color, uint32_t Alpha) {
  int32_t W = MeasureTextPx(Str, CapH, TrackPct);
  DrawTextAA(Cv, Str, Cx - W / 2, Y, CapH, StrokePx16, TrackPct, Color, Alpha);
}

/* Unified Geometric Vector Typography Scale (Consistent Optical Weight Everywhere) */
#define STROKE_SEMIBOLD(h) (((h) * 116) / 100)
#define STROKE_MEDIUM(h)   (((h) * 106) / 100)
#define TRACK_NORMAL       14
#define TRACK_WIDE         18

/* ============================================================================
 * Piano mark and system icons. The mark matches the module's three keys.
 * ============================================================================ */
static void DrawPianoMark(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, uint32_t Alpha) {
  DrawRoundedRect(Cv, Cx - 40, Cy - 40, 80, 80, 25, 0x58ACFFU, 0x2064FCU, Alpha,
                  0, 0, 0, 0, 0, 0, 0);
  DrawPill(Cv, Cx - 24, Cy - 17, 12, 40, 6, 0xFFFFFFU, Alpha, 0, 0, 0);
  DrawPill(Cv, Cx - 6, Cy - 23, 12, 36, 6, 0xDEEDFFU, Alpha, 0, 0, 0);
  DrawPill(Cv, Cx + 12, Cy - 17, 12, 26, 6, 0xBFD9FFU, Alpha, 0, 0, 0);
}

static void DrawIconAndroid(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, uint32_t Accent, uint32_t CutoutBg) {
  const int32_t Sz = 192, Mc = Sz / 2;
  MaskClear(Sz, Sz);
  int32_t Hcx = Mc, Hcy = Mc + 26, Hr = 64;
  for (int32_t Y = 0; Y < Sz; ++Y) {
    if (Y > Hcy + 4) continue;
    for (int32_t X = 0; X < Sz; ++X) {
      int32_t Dx = (X - Hcx) * 16, Dy = (Y - Hcy) * 16;
      int32_t D = (int32_t)ISqrt64((uint64_t)((int64_t)Dx * Dx + (int64_t)Dy * Dy)) - Hr * 16;
      int32_t BotD = (Y - Hcy) * 16;
      if (BotD > D) D = BotD;
      if (D < 16) MaskMax(X, Y, Sz, Sz, (uint8_t)IClamp(128 - D * 16, 0, 255));
    }
  }
  MaskCapsuleQ4(Sz, Sz, (Hcx - 24) * 16, (Hcy - 48) * 16, (Hcx - 46) * 16, (Hcy - 84) * 16, 72);
  MaskCapsuleQ4(Sz, Sz, (Hcx + 24) * 16, (Hcy - 48) * 16, (Hcx + 46) * 16, (Hcy - 84) * 16, 72);
  MaskBlit(Cv, Cx - Mc, Cy - Mc, Sz, Sz, LerpRgb(Accent, 0xFFFFFFU, 45), Accent, 255U);
  DrawDisc(Cv, Cx - 26, Cy + 2, 7, CutoutBg, 255U);
  DrawDisc(Cv, Cx + 26, Cy + 2, 7, CutoutBg, 255U);
}

static void DrawIconLinux(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, uint32_t Accent, uint32_t InnerBg) {
  DrawRoundedRect(Cv, Cx - 66, Cy - 52, 132, 104, 22,
                  LerpRgb(InnerBg, Accent, 22), InnerBg, 255U,
                  7, LerpRgb(Accent, 0xFFFFFFU, 55), Accent, 255U, 0, 0, 0);
  const int32_t Sz = 140, C = Sz / 2;
  MaskClear(Sz, Sz);
  MaskCapsuleQ4(Sz, Sz, (C - 34) * 16, (C - 18) * 16, (C - 8) * 16, (C + 2) * 16, 80);
  MaskCapsuleQ4(Sz, Sz, (C - 8) * 16, (C + 2) * 16, (C - 34) * 16, (C + 22) * 16, 80);
  MaskCapsuleQ4(Sz, Sz, (C + 6) * 16, (C + 22) * 16, (C + 36) * 16, (C + 22) * 16, 80);
  MaskBlit(Cv, Cx - C, Cy - C, Sz, Sz, LerpRgb(Accent, 0xFFFFFFU, 70), Accent, 255U);
}

static void DrawIconMacos(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, uint32_t Accent) {
  const int32_t Sz = 192, C = Sz / 2, D = 34, R = 21, St = 88;
  MaskClear(Sz, Sz);
  MaskArcQ4(Sz, Sz, (C - D) * 16, (C - D) * 16, R * 16, R * 16,  8, 32, St);
  MaskArcQ4(Sz, Sz, (C + D) * 16, (C - D) * 16, R * 16, R * 16, 16, 40, St);
  MaskArcQ4(Sz, Sz, (C + D) * 16, (C + D) * 16, R * 16, R * 16, 24, 48, St);
  MaskArcQ4(Sz, Sz, (C - D) * 16, (C + D) * 16, R * 16, R * 16,  0, 24, St);
  int32_t In = D - R;
  MaskCapsuleQ4(Sz, Sz, (C - D) * 16, (C - In) * 16, (C + D) * 16, (C - In) * 16, St);
  MaskCapsuleQ4(Sz, Sz, (C - D) * 16, (C + In) * 16, (C + D) * 16, (C + In) * 16, St);
  MaskCapsuleQ4(Sz, Sz, (C - In) * 16, (C - D) * 16, (C - In) * 16, (C + D) * 16, St);
  MaskCapsuleQ4(Sz, Sz, (C + In) * 16, (C - D) * 16, (C + In) * 16, (C + D) * 16, St);
  MaskBlit(Cv, Cx - C, Cy - C, Sz, Sz, 0xF8FAFCU, Accent, 255U);
}

static void DrawIconWindows(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, uint32_t Color) {
  for (int32_t Y = -60; Y < 60; Y += 65) {
    for (int32_t X = -60; X < 60; X += 65) {
      DrawPill(Cv, Cx + X, Cy + Y, 55, 55, 4, Color, 255U, 0, 0, 0);
    }
  }
}

static void DrawIconUefi(const UI_CANVAS *Cv, int32_t Cx, int32_t Cy, uint32_t Accent, uint32_t InnerBg) {
  /* Crisp microchip / firmware emblem for generic UEFI / Shell / custom OS entries */
  DrawRoundedRect(Cv, Cx - 46, Cy - 46, 92, 92, 20,
                  LerpRgb(InnerBg, Accent, 26), InnerBg, 255U,
                  7, LerpRgb(Accent, 0xFFFFFFU, 60), Accent, 255U, 0, 0, 0);
  const int32_t Sz = 160, C = Sz / 2;
  MaskClear(Sz, Sz);
  /* 6-spoke firmware star in center */
  static const int16_t Dx6[6] = { 0,  866,  866,    0, -866, -866 };
  static const int16_t Dy6[6] = { -1000, -500, 500, 1000, 500, -500 };
  for (unsigned I = 0; I < 6U; ++I) {
    int32_t Ex = C * 16 + (Dx6[I] * 24 * 16) / 1000;
    int32_t Ey = C * 16 + (Dy6[I] * 24 * 16) / 1000;
    MaskCapsuleQ4(Sz, Sz, C * 16, C * 16, Ex, Ey, 64);
  }
  /* 3 IC pins on each of the 4 sides */
  for (int32_t K = -1; K <= 1; ++K) {
    int32_t O = K * 22;
    MaskCapsuleQ4(Sz, Sz, (C + O) * 16, (C - 48) * 16, (C + O) * 16, (C - 62) * 16, 48);
    MaskCapsuleQ4(Sz, Sz, (C + O) * 16, (C + 48) * 16, (C + O) * 16, (C + 62) * 16, 48);
    MaskCapsuleQ4(Sz, Sz, (C - 48) * 16, (C + O) * 16, (C - 62) * 16, (C + O) * 16, 48);
    MaskCapsuleQ4(Sz, Sz, (C + 48) * 16, (C + O) * 16, (C + 62) * 16, (C + O) * 16, 48);
  }
  MaskBlit(Cv, Cx - C, Cy - C, Sz, Sz, LerpRgb(Accent, 0xFFFFFFU, 75), Accent, 255U);
}

/* ============================================================================
 * Dynamic Slot Metadata (Zero pointer arrays -> zero ELF relocations)
 * ============================================================================ */
static unsigned EntryIdxToSlot(unsigned EntryIdx) {
  for (unsigned I = 0U; I < CARD_COUNT; ++I) {
    if (gLayout.Cards[I].EntryIdx == EntryIdx) return I;
  }
  return 0U;
}
static unsigned SlotToEntryIdx(unsigned Slot) {
  return (Slot < CARD_COUNT) ? gLayout.Cards[Slot].EntryIdx : 0U;
}
static const char kSlotKeyNums[MAX_CARDS][2] = { "1", "2", "3", "4", "5", "6" };
static const char kKeyRangeLabels[7][4] = { "1", "1", "1-2", "1-3", "1-4", "1-5", "1-6" };

static const char *SlotLabel(unsigned Slot) {
  return gLayout.Cards[Slot < CARD_COUNT ? Slot : 0U].Name;
}
static const char *SlotKeyNum(unsigned Slot) {
  return kSlotKeyNums[Slot < MAX_CARDS ? Slot : 0U];
}
static uint32_t SlotAccent(unsigned Slot) {
  return gLayout.Cards[Slot < CARD_COUNT ? Slot : 0U].AccentRgb;
}
static const char *SlotKindLabel(unsigned Slot) {
  uint32_t Kind = gLayout.Cards[Slot].Kind;
  if (Kind == PIANO_ENTRY_KIND_ANDROID) return UI_TEXT_FOR("原厂 GKI", "STOCK GKI");
  if (Kind == PIANO_ENTRY_KIND_AUXOS) return "AUXILIARYOS";
  if (Kind == PIANO_ENTRY_KIND_UEFI_SUNUEFI) return "SUNUEFI";
  return UI_TEXT_FOR("UEFI 镜像", "UEFI IMAGE");
}

/* ============================================================================
 * Pre-Baked Static Background & Nx2 Card Sprite Cache (60fps Zero-Sqrt Anim!)
 * ============================================================================ */
static inline uint32_t *CardSpritePtr(unsigned Slot, int Active) {
  return GET_SPRITES() + ((size_t)(Slot * 2U + (Active ? 1U : 0U)) * (size_t)SPR_W * (size_t)SPR_H);
}

static void DrawCardIcon(const UI_CANVAS *Cv, unsigned Slot, int32_t Cx, int32_t Cy) {
  uint32_t Icon = gLayout.Cards[Slot].IconKind;
  uint32_t Accent = SlotAccent(Slot);
  /* Keep user accents. Darken their base so the white glyph stays visible. */
  uint32_t Top = LerpRgb(Accent, 0xFFFFFFU, 28);
  uint32_t Bot = LerpRgb(Accent, 0x071737U, 76);
  if (Icon == PIANO_ICON_WINDOWS && Accent == 0x38BDF8U) Bot = 0x1270FBU;
  if (Icon == PIANO_ICON_LINUX && Accent == 0xF59E0BU) Bot = 0xF37C08U;
  if (Icon == PIANO_ICON_ANDROID && Accent == 0x3DDC84U) Bot = 0x03AC68U;
  int32_t Half = ICON_BOX / 2;
  DrawRoundedRect(Cv, Cx - Half, Cy - Half, ICON_BOX, ICON_BOX, ICON_BOX * 31 / 100,
                  Top, Bot, 255U, 0, 0, 0, 0, 0, 0, 0);
  uint32_t Bg = LerpRgb(Top, Bot, 128);
  if (Icon == PIANO_ICON_ANDROID)      DrawIconAndroid(Cv, Cx, Cy + 10, 0xFFFFFFU, Bg);
  else if (Icon == PIANO_ICON_LINUX)   DrawIconLinux(Cv, Cx, Cy, 0xFFFFFFU, Bg);
  else if (Icon == PIANO_ICON_MACOS)   DrawIconMacos(Cv, Cx, Cy, 0xFFFFFFU);
  else if (Icon == PIANO_ICON_WINDOWS) DrawIconWindows(Cv, Cx, Cy, 0xFFFFFFU);
  else                                 DrawIconUefi(Cv, Cx, Cy, 0xFFFFFFU, Bg);
}

static void BakeCardSprite(unsigned Slot, int Active) {
  uint32_t *Buf = CardSpritePtr(Slot, Active);
  for (size_t I = 0; I < (size_t)SPR_W * (size_t)SPR_H; ++I) Buf[I] = 0U;
  UI_CANVAS Cv = { Buf, SPR_W, SPR_W, SPR_H, 1 };
  int32_t CardH = Active ? CARD_H + CARD_EXH : CARD_H;
  int32_t Cx = SPR_PAD + CARD_W / 2;
  int32_t Offset = SPR_PAD + (CardH - CARD_H) / 2;
  DrawRoundedRect(&Cv, SPR_PAD, SPR_PAD, CARD_W, CardH, CARD_COUNT >= 5U ? 58 : 72,
                  Active ? 0x19345DU : 0x24262CU, Active ? 0x112340U : 0x1B1C21U, 255U,
                  Active ? 7 : 0, 0x67ABFFU, UI_PRIMARY, 255U, 0, 0, 0);

  /* Shortcut numbers follow visible order, not the physical BOOT entry IDs. */
  int32_t KeyPad = CARD_COUNT >= 5U ? 36 : 46;
  int32_t KeyY = SPR_PAD + KeyPad;
  DrawPill(&Cv, SPR_PAD + KeyPad, KeyY, 64, 64, 21,
           Active ? 0x2D5084U : 0x36383FU, 255U, 0, 0, 0);
  DrawTextCentered(&Cv, SlotKeyNum(Slot), SPR_PAD + KeyPad + 32, KeyY + 19,
                   26, STROKE_MEDIUM(26), 0, UI_TEXT, 255U);
  if (Active) {
    int32_t CheckX = SPR_PAD + CARD_W - KeyPad - 32;
    DrawDisc(&Cv, CheckX, KeyY + 32, 32, UI_PRIMARY, 255U);
    MaskClear(64, 64);
    MaskCapsuleQ4(64, 64, 17 * 16, 32 * 16, 28 * 16, 43 * 16, 54);
    MaskCapsuleQ4(64, 64, 28 * 16, 43 * 16, 48 * 16, 21 * 16, 54);
    MaskBlit(&Cv, CheckX - 32, KeyY, 64, 64, 0xFFFFFFU, 0xFFFFFFU, 255U);
  }
  DrawCardIcon(&Cv, Slot, Cx, Offset + ICON_Y + ICON_BOX / 2);
  const char *Label = SlotLabel(Slot);
  int32_t FitH = TITLE_H;
  while (FitH > 18 && MeasureTextPx(Label, FitH, TRACK_NORMAL) > CARD_W - 56) --FitH;
  DrawTextCentered(&Cv, Label, Cx, Offset + TITLE_Y + (TITLE_H - FitH) / 2, FitH,
                   STROKE_SEMIBOLD(FitH), TRACK_NORMAL, UI_TEXT, 255U);
  int32_t SubH = CARD_COUNT >= 5U ? 21 : 24;
  DrawTextCentered(&Cv, SlotKindLabel(Slot), Cx, Offset + TITLE_Y + TITLE_H + 42,
                   SubH, STROKE_MEDIUM(SubH), TRACK_WIDE, Active ? 0xA6CEFFU : UI_MUTED, 255U);
}

static inline uint32_t BackgroundRow(uint32_t Y) {
  return LerpRgb(UI_BG_TOP, UI_BG_BOT, (Y * 255U) / FRAME_HEIGHT);
}

static void FillBgGradientRect(uint32_t *Dst, int32_t X, int32_t Y, int32_t W, int32_t H) {
  int32_t X0 = IMax(0, X), Y0 = IMax(0, Y);
  int32_t X1 = IMin((int32_t)FRAME_WIDTH, X + W);
  int32_t Y1 = IMin((int32_t)FRAME_HEIGHT, Y + H);
  if (X1 <= X0 || Y1 <= Y0) return;
  for (int32_t Py = Y0; Py < Y1; ++Py) {
    uint32_t C = BackgroundRow((uint32_t)Py);
    if (Dst == GET_HW_FB() && ROTATION) {
      for (int32_t Px = X0; Px < X1; ++Px) Dst[PanelOffset(Px, Py)] = C;
    } else {
      uint32_t *Row = Dst + (size_t)Py * FRAME_WIDTH;
      for (int32_t Px = X0; Px < X1; ++Px) Row[Px] = C;
    }
  }
}

static void CopyBufRect(uint32_t *Dst, const uint32_t *Src, int32_t X, int32_t Y, int32_t W, int32_t H);

static void DrawHeaderRegionAlpha(uint32_t *Dst, uint32_t Alpha, int PushHw) {
  FillBgGradientRect(Dst, 180, 108, 820, 104);
  FillBgGradientRect(Dst, CENTER_X - 560, 380, 1120, 108);
  if (Alpha > 0U) {
    UI_CANVAS Cv = { Dst, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };
    DrawPianoMark(&Cv, 238, 160, Alpha);
    DrawTextAA(&Cv, "PIANO MULTIBOOT", 312, 144, 32, STROKE_MEDIUM(32), TRACK_NORMAL, UI_TEXT, Alpha);
    DrawTextCentered(&Cv, UI_TEXT_FOR("选择启动系统", "CHOOSE A SYSTEM"), CENTER_X, 402,
                     60, STROKE_MEDIUM(60), 10, UI_TEXT, Alpha);
  }
  if (PushHw) {
    CopyBufRect(GET_HW_FB(), Dst, 180, 108, 820, 104);
    CopyBufRect(GET_HW_FB(), Dst, CENTER_X - 560, 380, 1120, 108);
  }
}

static void DrawStaticBackgroundAndHeader(uint32_t *Dst) {
  FillBgGradientRect(Dst, 0, 0, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT);
  DrawHeaderRegionAlpha(Dst, 255U, 0);
}

/* ============================================================================
 * Fast Dirty-Rect Blitting & Sprite Compositing (60fps)
 * ============================================================================ */
typedef struct { int32_t X, Y, W, H; } PANEL_RECT;

static PANEL_RECT PanelRect(int32_t X, int32_t Y, int32_t W, int32_t H) {
  switch (ROTATION) {
    case 1: return (PANEL_RECT){ (int32_t)PANEL_W - Y - H, X, H, W };
    case 2: return (PANEL_RECT){ (int32_t)PANEL_W - X - W, (int32_t)PANEL_H - Y - H, W, H };
    case 3: return (PANEL_RECT){ Y, (int32_t)PANEL_H - X - W, H, W };
    default: return (PANEL_RECT){ X, Y, W, H };
  }
}

#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
static void FlushPanelRect(PANEL_RECT R) {
  uint32_t *Row = GET_HW_FB() + R.Y * PANEL_W + R.X;
  for (int32_t I = 0; I < R.H; ++I)
    PianoBootSelectCleanInvalPoC(Row + I * PANEL_W, (uint64_t)R.W * 4U);
}
#endif

/* Only transpose the dirty region. Small strips keep the source cache lines
 * hot while writes stay contiguous on the fixed-stride hardware panel. */
static void CopyBufRect(uint32_t *Dst, const uint32_t *Src, int32_t X, int32_t Y, int32_t W, int32_t H) {
  int32_t X0 = IMax(0, X) & ~15, Y0 = IMax(0, Y);
  int32_t X1 = IMin((int32_t)FRAME_WIDTH, (X + W + 15) & ~15);
  int32_t Y1 = IMin((int32_t)FRAME_HEIGHT, Y + H);
  if (X1 <= X0 || Y1 <= Y0) return;
  PANEL_RECT R = PanelRect(X0, Y0, X1 - X0, Y1 - Y0);
  uint32_t *Out = Dst + R.Y * PANEL_W + R.X;
  if (!ROTATION) {
    const uint32_t *In = Src + Y0 * PANEL_W + X0;
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
    PianoEarlyBlitRect64(Out, In, PANEL_W, PANEL_W, R.W, R.H);
#else
    for (int32_t I = 0; I < R.H; ++I)
      for (int32_t J = 0; J < R.W; ++J) Out[I * PANEL_W + J] = In[I * PANEL_W + J];
#endif
  } else {
    int32_t Stride = (int32_t)FRAME_WIDTH;
    int32_t StartX = ROTATION == 1 ? X0 : X1 - 1;
    int32_t StartY = ROTATION == 3 ? Y0 : Y1 - 1;
    int32_t Dx = ROTATION == 1 ? -Stride : ROTATION == 3 ? Stride : -1;
    int32_t Dy = ROTATION == 1 ? 1 : ROTATION == 3 ? -1 : -Stride;
    const uint32_t *In = Src + StartY * Stride + StartX;
    for (int32_t B = 0; B < R.W; B += 32) {
      int32_t End = IMin(B + 32, R.W);
      for (int32_t I = 0; I < R.H; ++I) {
        const uint32_t *S = In + I * Dy;
        uint32_t *D = Out + I * PANEL_W;
        for (int32_t J = B; J < End; ++J) D[J] = S[J * Dx];
      }
    }
  }
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
  FlushPanelRect(R);
#endif
}

static void BlitSpriteOver(uint32_t *Dst, int32_t DstX, int32_t DstY,
                           const uint32_t *Spr, uint32_t MulAlpha255) {
  if (MulAlpha255 == 0U) return;
  for (int32_t Sy = 0; Sy < SPR_H; ++Sy) {
    int32_t Dy = DstY + Sy;
    if (Dy < 0 || Dy >= (int32_t)FRAME_HEIGHT) continue;
    uint32_t *Drow = Dst + (size_t)Dy * FRAME_WIDTH;
    const uint32_t *Srow = Spr + (size_t)Sy * SPR_W;
    for (int32_t Sx = 0; Sx < SPR_W; ++Sx) {
      uint32_t Px = Srow[Sx];
      uint32_t A = (Px >> 24) & 0xFFU;
      if (!A) continue;
      int32_t Dx = DstX + Sx;
      if (Dx < 0 || Dx >= (int32_t)FRAME_WIDTH) continue;
      if (MulAlpha255 < 255U) A = (A * MulAlpha255 + 127U) / 255U;
      if (A >= 255U) Drow[Dx] = Px & 0xFFFFFFU;
      else if (A > 0U) Drow[Dx] = LerpRgb(Drow[Dx], Px & 0xFFFFFFU, A);
    }
  }
}

/* Composite one Dock card slot with optional entrance slide + opacity (zero sqrt!). */
static void CompositeCardSlotEx(unsigned Slot, uint32_t Focus255, uint32_t Alpha255,
                                int32_t SlideDownPx, int32_t ExtraClearH, int PushHw) {
  int32_t Row = (int32_t)Slot / gLayout.Columns;
  int32_t Col = (int32_t)Slot % gLayout.Columns;
  int32_t Count = IMin(gLayout.Columns, (int32_t)CARD_COUNT - Row * gLayout.Columns);
  int32_t Left = CENTER_X - (Count * (CARD_W + CARD_GAP) - CARD_GAP) / 2;
  int32_t Top = CARD_Y_IDL + Row * (CARD_H + gLayout.RowGap);
  int32_t SlotX = Left + Col * (CARD_W + CARD_GAP) - SPR_PAD;
  int32_t SlotY = Top - CARD_LIFT - SPR_PAD;
  int32_t SlotW = SPR_W;
  int32_t SlotH = SPR_H + CARD_LIFT + ExtraClearH;
  uint32_t *Back = GET_BACKBUF();
  FillBgGradientRect(Back, SlotX, SlotY, SlotW, SlotH);

  if (Alpha255 > 0U) {
    int32_t Lift = (int32_t)((Focus255 * (uint32_t)CARD_LIFT) / 255U);
    int32_t DrawY = Top - Lift - SPR_PAD + SlideDownPx;

    if (Focus255 < 255U) {
      uint32_t A0 = ((255U - Focus255) * Alpha255 + 127U) / 255U;
      BlitSpriteOver(Back, SlotX, DrawY, CardSpritePtr(Slot, 0), A0);
    }
    if (Focus255 > 0U) {
      uint32_t A1 = (Focus255 * Alpha255 + 127U) / 255U;
      BlitSpriteOver(Back, SlotX, DrawY, CardSpritePtr(Slot, 1), A1);
    }
  }
  if (PushHw) CopyBufRect(GET_HW_FB(), Back, SlotX, SlotY, SlotW, SlotH);
}

static void CompositeCardSlot(unsigned Slot, uint32_t Focus255, int PushHw) {
  CompositeCardSlotEx(Slot, Focus255, 255U, 0, 0, PushHw);
}

static void DrawStatusPillAlpha(int KbdState, uint32_t Alpha, int PushHw) {
  int32_t Rx = (int32_t)FRAME_WIDTH - 960, Ry = 116, Rw = 780, Rh = 92;
  uint32_t *Back = GET_BACKBUF();
  FillBgGradientRect(Back, Rx, Ry, Rw, Rh);
  if (Alpha > 0U) {
    UI_CANVAS Cv = { Back, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };

    const char *PillText = KbdState == PIANO_POGO_STATE_READY ? UI_TEXT_FOR("键盘已连接", "KEYBOARD CONNECTED")
                         : KbdState == PIANO_POGO_STATE_SYNC ? UI_TEXT_FOR("正在连接键盘", "CONNECTING KEYBOARD")
                         : UI_TEXT_FOR("音量键 / 电源键", "VOLUME / POWER");
    uint32_t DotCol = KbdState == PIANO_POGO_STATE_READY ? 0x4BDD94U
                    : KbdState == PIANO_POGO_STATE_SYNC ? UI_PAUSED : 0x74ADFFU;
    int32_t Pw = MeasureTextPx(PillText, 24, TRACK_NORMAL) + 108;
    int32_t Px = (int32_t)FRAME_WIDTH - 200 - Pw;
    DrawPill(&Cv, Px, 124, Pw, 72, 36, 0x262A33U, Alpha, 0, 0, 0);
    DrawDisc(&Cv, Px + 38, 160, 10, DotCol, Alpha);
    DrawTextAA(&Cv, PillText, Px + 68, 148, 24, STROKE_MEDIUM(24), TRACK_NORMAL, UI_TEXT, Alpha);
  }
  if (PushHw) CopyBufRect(GET_HW_FB(), Back, Rx, Ry, Rw, Rh);
}

static void DrawStatusPill(int KbdState, int PushHw) {
  DrawStatusPillAlpha(KbdState, 255U, PushHw);
}

static void DrawCountdownTextAlpha(unsigned ActiveSlot, unsigned Seconds, int Paused, int Launching,
                                   uint32_t Alpha, int PushHw) {
  int32_t Rx = CENTER_X - 1000, Ry = 1636 + BOTTOM_SHIFT, Rw = 2000, Rh = 76;
  uint32_t *Back = GET_BACKBUF();
  FillBgGradientRect(Back, Rx, Ry, Rw, Rh);
  if (Alpha > 0U) {
    UI_CANVAS Cv = { Back, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };

    char Buf[64];
    size_t Pos = 0;
    const char *Label = SlotLabel(ActiveSlot);
    const char *Pre = Launching ? UI_TEXT_FOR("正在启动 ", "STARTING ")
                    : Paused ? UI_TEXT_FOR("已暂停  /  ", "PAUSED  /  ")
                    : UI_TEXT_FOR("", "BOOTING ");
    while (*Pre) Buf[Pos++] = *Pre++;
    if (!Paused && !Launching) {
      if (!gMenuChinese) {
        while (*Label) Buf[Pos++] = *Label++;
        const char *Mid = " IN ";
        while (*Mid) Buf[Pos++] = *Mid++;
      }
      if (Seconds >= 10U) Buf[Pos++] = (char)('0' + (Seconds / 10U) % 10U);
      Buf[Pos++] = (char)('0' + (Seconds % 10U));
      const char *Suffix = UI_TEXT_FOR(" 秒后启动 ", "S");
      while (*Suffix) Buf[Pos++] = *Suffix++;
    }
    while (*Label) Buf[Pos++] = *Label++;
    Buf[Pos] = '\0';
    DrawTextCentered(&Cv, Buf, CENTER_X, Ry + 18, 36, STROKE_MEDIUM(36),
                     TRACK_NORMAL, Launching ? 0x95C2FFU : Paused ? UI_PAUSED : UI_TEXT, Alpha);
  }
  if (PushHw) CopyBufRect(GET_HW_FB(), Back, Rx, Ry, Rw, Rh);
}

static void DrawCountdownText(unsigned ActiveSlot, unsigned Seconds, int Paused, int Launching, int PushHw) {
  DrawCountdownTextAlpha(ActiveSlot, Seconds, Paused, Launching, 255U, PushHw);
}

static void DrawProgressBarAlpha(uint32_t BarColor, unsigned Permille, uint32_t Alpha,
                                 uint32_t Expand255, int PushHw) {
  const int32_t FullW = 1080, TrackH = 16, FullX = ((int32_t)FRAME_WIDTH - FullW) / 2, TrackY = 1746 + BOTTOM_SHIFT;
  int32_t Rx = FullX - 24, Ry = TrackY - 16, Rw = FullW + 48, Rh = TrackH + 32;
  uint32_t *Back = GET_BACKBUF();
  FillBgGradientRect(Back, Rx, Ry, Rw, Rh);
  if (Alpha > 0U && Expand255 > 0U) {
    UI_CANVAS Cv = { Back, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };
    int32_t CurW = (int32_t)(((uint32_t)FullW * Expand255) / 255U);
    if (CurW < 24) CurW = 24;
    int32_t CurX = ((int32_t)FRAME_WIDTH - CurW) / 2;

    DrawPill(&Cv, CurX, TrackY, CurW, TrackH, TrackH / 2, UI_TRACK, Alpha, 0, 0, 0);
    if (Permille > 1000U) Permille = 1000U;
    int32_t FillW = (int32_t)((Permille * (uint32_t)CurW) / 1000U);
    if (FillW >= TrackH) {
      DrawPill(&Cv, CurX, TrackY, FillW, TrackH, TrackH / 2, BarColor, Alpha, 0, 0, 0);
    }
  }
  if (PushHw) CopyBufRect(GET_HW_FB(), Back, Rx, Ry, Rw, Rh);
}

static void DrawProgressBar(uint32_t BarColor, unsigned Permille, int PushHw) {
  DrawProgressBarAlpha(BarColor, Permille, 255U, 255U, PushHw);
}

#define HINT_H 26
#define HINT_GAP 64

static int32_t KeyHintWidth(const char *KeyCap, const char *Label) {
  return MeasureTextPx(KeyCap, HINT_H, TRACK_NORMAL) + 48 + 20 + MeasureTextPx(Label, HINT_H, TRACK_NORMAL);
}

static void DrawKeyHintItem(const UI_CANVAS *Cv, int32_t *CurX, int32_t Y, const char *KeyCap,
                            const char *Label, uint32_t Alpha) {
  int32_t Kw = MeasureTextPx(KeyCap, HINT_H, TRACK_NORMAL) + 48;
  DrawPill(Cv, *CurX, Y, Kw, 68, 21, 0x25262CU, Alpha, 0, 0, 0);
  DrawTextCentered(Cv, KeyCap, *CurX + Kw / 2, Y + 21, HINT_H, STROKE_MEDIUM(HINT_H), TRACK_NORMAL, UI_TEXT, Alpha);
  DrawTextAA(Cv, Label, *CurX + Kw + 20, Y + 21, HINT_H, STROKE_MEDIUM(HINT_H), TRACK_NORMAL, UI_MUTED, Alpha);
  *CurX += KeyHintWidth(KeyCap, Label) + HINT_GAP;
}

static void DrawFooterHintsAlpha(int KbdReady, int HaveKeys, int Paused, uint32_t Alpha, int PushHw) {
  int32_t Rx = 96, Ry = PORTRAIT ? 2860 : 1856, Rw = (int32_t)FRAME_WIDTH - 192, Rh = PORTRAIT ? 212 : 96;
  uint32_t *Back = GET_BACKBUF();
  FillBgGradientRect(Back, Rx, Ry, Rw, Rh);
  if (Alpha > 0U) {
    UI_CANVAS Cv = { Back, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };
    if (!HaveKeys && !KbdReady) {
      DrawTextCentered(&Cv, UI_TEXT_FOR("正在启动", "CONTINUING SAVED STARTUP"), CENTER_X, Ry + 33,
                       HINT_H, STROKE_MEDIUM(HINT_H), TRACK_NORMAL, UI_MUTED, Alpha);
    } else {
      const char *Select = !KbdReady ? UI_TEXT_FOR("音量 + / -", "VOL + / -") : HaveKeys ? "[ ] / VOL" : "[ ]";
      const char *Boot = !KbdReady ? UI_TEXT_FOR("电源键", "POWER") : HaveKeys ? "ENTER / PWR" : "ENTER";
      const char *Pause = !KbdReady ? "VOL+ & VOL-" : HaveKeys ? "ESC / VOL+-" : "ESC";
      const char *Language = KbdReady ? "L" : UI_TEXT_FOR("双音量键 1秒", "HOLD VOL+- 1S");
      const char *SwitchTo = UI_TEXT_FOR("ENGLISH", "中文");
      const char *Move = UI_TEXT_FOR("选择", "SELECT");
      const char *Go = UI_TEXT_FOR("启动", "BOOT");
      const char *Jump = UI_TEXT_FOR("跳转", "JUMP");
      const char *Toggle = Paused ? UI_TEXT_FOR("继续", "RESUME") : UI_TEXT_FOR("暂停", "PAUSE");
      const char *Numbers = kKeyRangeLabels[CARD_COUNT];
      int32_t First = KeyHintWidth(Select, Move) + KeyHintWidth(Boot, Go) + HINT_GAP;
      if (KbdReady) First += KeyHintWidth(Numbers, Jump) + HINT_GAP;
      int32_t Last = KeyHintWidth(Pause, Toggle) + KeyHintWidth(Language, SwitchTo) + HINT_GAP;
      int32_t X = CENTER_X - (PORTRAIT ? First : First + Last + HINT_GAP) / 2;
      int32_t Y = Ry + 12;
      DrawKeyHintItem(&Cv, &X, Y, Select, Move, Alpha);
      if (KbdReady) DrawKeyHintItem(&Cv, &X, Y, Numbers, Jump, Alpha);
      DrawKeyHintItem(&Cv, &X, Y, Boot, Go, Alpha);
      if (PORTRAIT) { X = CENTER_X - Last / 2; Y += 112; }
      DrawKeyHintItem(&Cv, &X, Y, Pause, Toggle, Alpha);
      DrawKeyHintItem(&Cv, &X, Y, Language, SwitchTo, Alpha);
    }
  }
  if (PushHw) CopyBufRect(GET_HW_FB(), Back, Rx, Ry, Rw, Rh);
}

static void DrawFooterHints(int KbdReady, int HaveKeys, int Paused, int PushHw) {
  DrawFooterHintsAlpha(KbdReady, HaveKeys, Paused, 255U, PushHw);
}

/* ============================================================================
 * EL1 1:1 Identity MMU Setup (Exact AuxLoader.c Hardware-Verified 4-Entry L1)
 * ============================================================================ */
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
static void PianoUiTryEnableMmu(PIANO_EARLY_MMU_STATE *S, const void *Fdt, uint64_t SelectorStart) {
  S->Enabled = 0;
  uint64_t CurEl = 0, Sctlr = 0, CurSp = 0;
  __asm__ volatile("mrs %0, CurrentEL" : "=r"(CurEl));
  if (CurEl != 4ULL) return;
  __asm__ volatile("mrs %0, sctlr_el1" : "=r"(Sctlr));
  if (Sctlr & 1ULL) return;
  __asm__ volatile("mov %0, sp" : "=r"(CurSp));
  if (SelectorStart >= 0x100000000ULL || (uintptr_t)Fdt >= 0x100000000ULL || CurSp >= 0x100000000ULL) return;

  uint64_t Tcr = 0, Mair = 0, Ttbr0 = 0, Mmfr0 = 0;
  __asm__ volatile("mrs %0, tcr_el1" : "=r"(Tcr));
  __asm__ volatile("mrs %0, mair_el1" : "=r"(Mair));
  __asm__ volatile("mrs %0, ttbr0_el1" : "=r"(Ttbr0));
  __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(Mmfr0));
  S->OrigSctlr = Sctlr;
  S->OrigTcr   = Tcr;
  S->OrigMair  = Mair;
  S->OrigTtbr0 = Ttbr0;

  /* Exact 4-entry 1 GiB L1 identity page table proven on Piano in AuxLoader.c */
  volatile uint64_t *Pt = (volatile uint64_t *)(uintptr_t)PIANO_AUX_PTABLE_ADDR;
  for (size_t I = 0; I < 512U; ++I) Pt[I] = 0ULL;
  /* 0x00000000..0x7FFFFFFF: Device-nGnRnE, PXN|UXN, AF, AttrIndx=0 */
  Pt[0] = 0x00000000ULL | 0x0060000000000401ULL;
  Pt[1] = 0x40000000ULL | 0x0060000000000401ULL;
  /* 0x80000000..0xFFFFFFFF: Normal Inner/Outer WBWA, ISH, RWX, AF, AttrIndx=1 */
  Pt[2] = 0x80000000ULL | 0x0000000000000705ULL;
  Pt[3] = 0xC0000000ULL | 0x0000000000000705ULL;

  uint64_t Ips = Mmfr0 & 0x7ULL;
  if (Ips > 5ULL) Ips = 5ULL;
  uint64_t NewMair  = 0x000000000000FF00ULL;
  uint64_t NewTcr   = 0x0000000000803519ULL | (Ips << 32);
  uint64_t NewSctlr = (Sctlr & ~(1ULL << 1)) | (1ULL << 0) | (1ULL << 2) | (1ULL << 12);

  __asm__ volatile(
    "dsb sy\n"
    "msr mair_el1, %0\n"
    "msr tcr_el1, %1\n"
    "msr ttbr0_el1, %2\n"
    "isb\n"
    "tlbi vmalle1\n"
    "dsb sy\n"
    "isb\n"
    "msr sctlr_el1, %3\n"
    "isb\n"
    :
    : "r"(NewMair), "r"(NewTcr), "r"((uint64_t)PIANO_AUX_PTABLE_ADDR), "r"(NewSctlr)
    : "memory"
  );
  S->Enabled = 1;
}
#endif

static int CanDraw(const void *Fdt) {
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
  uint64_t El, Sctlr;
  __asm__ volatile("mrs %0, CurrentEL" : "=r"(El));
  if (El != 4ULL) return 0;
  __asm__ volatile("mrs %0, sctlr_el1" : "=r"(Sctlr));
  if (Sctlr & 1ULL) return 0;
#endif
  return PianoEarlySplashAllowed(Fdt);
}

static void DirectFlushBar(void) {
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
  uint64_t El = 0, Sctlr = 0;
  __asm__ volatile("mrs %0, CurrentEL" : "=r"(El));
  if (El == 4ULL) {
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(Sctlr));
    if (Sctlr & 1ULL) {
      FlushPanelRect(PanelRect(0, 1628 + BOTTOM_SHIFT, (int32_t)FRAME_WIDTH, 160));
      PianoBootSelectCleanInvalPoC((void *)(uintptr_t)PIANO_UI_MASK_ADDR, 65536ULL);
      return;
    }
  }
  __asm__ volatile("dsb sy" ::: "memory");
#endif
}

/* Unified vector-font fallback for MMU-OFF splash / status / error (zero 5x7 blocks). */
void PianoEarlyDrawSplash(const void *Fdt) {
  if (gChooserRendered == CHOOSER_RENDERED) return;
  if (!CanDraw(Fdt)) return;
  uint32_t *Hw = GET_HW_FB();
  FillBgGradientRect(Hw, 0, 0, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT);
  UI_CANVAS Cv = { Hw, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };
  DrawPianoMark(&Cv, CENTER_X, 920 + BOTTOM_SHIFT / 2, 255U);
  DrawTextCentered(&Cv, UI_TEXT_FOR("正在启动 MULTIBOOT", "MULTIBOOT  STARTING"), CENTER_X, 1020 + BOTTOM_SHIFT / 2,
                   36, STROKE_SEMIBOLD(36), TRACK_WIDE, UI_TEXT, 255U);
  DirectFlushBar();
}

void PianoEarlyShowError(const char *Message) {
  uint32_t *Hw = GET_HW_FB();
  FillBgGradientRect(Hw, CENTER_X - 1000, 1628 + BOTTOM_SHIFT, 2000, 150);
  UI_CANVAS Cv = { Hw, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };
  DrawPill(&Cv, CENTER_X - 740, 1636 + BOTTOM_SHIFT, 1480, 76, 38, 0x261218U, 255U, 2, 0x7F1D1DU, 255U);
  DrawTextCentered(&Cv, Message ? Message : UI_TEXT_FOR("启动失败", "BOOT LOAD FAILED"),
                   CENTER_X, 1660 + BOTTOM_SHIFT, 28, STROKE_MEDIUM(28), TRACK_NORMAL, 0xFCA5A5U, 255U);
  DirectFlushBar();
}

void PianoEarlyStatus(const char *Message, unsigned Percent) {
  /* If interactive chooser already displayed the sleek vector LAUNCHING screen, preserve it cleanly. */
  if (gChooserRendered == CHOOSER_RENDERED) return;
  uint32_t *Hw = GET_HW_FB();
  UI_CANVAS Cv = { Hw, (int32_t)FRAME_WIDTH, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT, 0 };
  if (Message) {
    FillBgGradientRect(Hw, CENTER_X - 1000, 1636 + BOTTOM_SHIFT, 2000, 76);
    DrawTextCentered(&Cv, Message, CENTER_X, 1656 + BOTTOM_SHIFT,
                     32, STROKE_SEMIBOLD(32), TRACK_NORMAL, UI_TEXT, 255U);
  }
  if (Percent > 100U) Percent = 100U;
  FillBgGradientRect(Hw, CENTER_X - 560, 1730 + BOTTOM_SHIFT, 1120, 48);
  DrawPill(&Cv, CENTER_X - 540, 1746 + BOTTOM_SHIFT, 1080, 16, 8, UI_TRACK, 255U, 0, 0, 0);
  int32_t FillW = (int32_t)((1080U * Percent) / 100U);
  if (FillW >= 16) DrawPill(&Cv, CENTER_X - 540, 1746 + BOTTOM_SHIFT, FillW, 16, 8, UI_PRIMARY, 255U, 0, 0, 0);
  DirectFlushBar();
}

/* Cubic Ease-Out: T in [0..255] -> [0..255] */
static inline uint32_t EaseOutCubic255(uint32_t T) {
  if (T >= 255U) return 255U;
  uint32_t Inv = 255U - T;
  uint32_t Inv3 = (Inv * Inv * Inv) / (255U * 255U);
  return 255U - Inv3;
}

#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
/* Phase 1 Transition: Fast 64-bit 2-pixel dissolve from live Xiaomi first-screen splash
 * (captured in SplashSrc) into the chooser background. */
static void DissolveXiaomiSplashFrame(const uint32_t *SplashSrc, uint32_t T255) {
  uint32_t *Hw = GET_HW_FB();
  /* Glyph scratch is idle between sprite baking and the first UI frame. */
  uint32_t *Gradient = (uint32_t *)(void *)GET_MASK();
  if (PORTRAIT) {
    for (uint32_t X = 0; X < PANEL_W; ++X)
      Gradient[X] = BackgroundRow(ROTATION == 1 ? PANEL_W - 1 - X : X);
  }
  for (uint32_t Y = 0; Y < PANEL_H; ++Y) {
    uint32_t BgC = BackgroundRow(ROTATION == 2 ? PANEL_H - 1 - Y : Y);
    uint32_t BlackBlend = LerpRgb(0x000000U, BgC, T255);
    uint64_t BlackPair = (uint64_t)BlackBlend | ((uint64_t)BlackBlend << 32);
    const uint64_t *Src64 = (const uint64_t *)(const void *)(SplashSrc + (size_t)Y * PANEL_W);
    uint64_t *Dst64 = (uint64_t *)(void *)(Hw + (size_t)Y * PANEL_W);
    for (uint32_t X2 = 0; X2 < PANEL_W / 2U; ++X2) {
      uint64_t Pair = Src64[X2];
      if (PORTRAIT) {
        uint32_t Lo = LerpRgb((uint32_t)Pair & 0xFFFFFFU, Gradient[2 * X2], T255);
        uint32_t Hi = LerpRgb((uint32_t)(Pair >> 32) & 0xFFFFFFU, Gradient[2 * X2 + 1], T255);
        Dst64[X2] = Lo | ((uint64_t)Hi << 32);
      } else if (Pair == 0ULL) {
        Dst64[X2] = BlackPair;
      } else {
        uint32_t P0 = (uint32_t)(Pair & 0xFFFFFFU);
        uint32_t P1 = (uint32_t)((Pair >> 32) & 0xFFFFFFU);
        uint32_t B0 = (P0 == 0U) ? BlackBlend : LerpRgb(P0, BgC, T255);
        uint32_t B1 = (P1 == 0U) ? BlackBlend : LerpRgb(P1, BgC, T255);
        Dst64[X2] = (uint64_t)B0 | ((uint64_t)B1 << 32);
      }
    }
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
    PianoBootSelectCleanInvalPoC(Hw + (size_t)Y * PANEL_W, (uint64_t)PANEL_W * 4ULL);
#endif
  }
}

#endif

#define CARD_ENTER_SLIDE 88
#define INTRO_MS 260U
#define RISE_MS 175U

/* Phase 2 Transition: Staggered card rise + header/footer fade-in at ElapMs in [0..260]. */
static void RenderDockEntranceStep(unsigned ActiveSlot, int KbdState, int HaveKeys,
                                   uint32_t ElapMs, int PushHw) {
  /* Header & status pill fade in over 0..150 ms */
  uint32_t HdrRaw = (ElapMs >= 150U) ? 255U : (ElapMs * 255U) / 150U;
  uint32_t HdrA = EaseOutCubic255(HdrRaw);
  DrawHeaderRegionAlpha(GET_BACKBUF(), HdrA, PushHw);
  DrawStatusPillAlpha(KbdState, HdrA, PushHw);

  /* The final card must finish its 175 ms rise by the end of the 260 ms intro. */
  for (unsigned Slot = 0; Slot < CARD_COUNT; ++Slot) {
    uint32_t Delay = CARD_COUNT > 1U ? Slot * (INTRO_MS - RISE_MS) / (CARD_COUNT - 1U) : 0U;
    uint32_t LocalT = 0U;
    if (ElapMs > Delay) {
      uint32_t Dt = ElapMs - Delay;
      LocalT = (Dt >= RISE_MS) ? 255U : (Dt * 255U) / RISE_MS;
    }
    uint32_t E = EaseOutCubic255(LocalT);
    int32_t Slide = (int32_t)(((255U - E) * (uint32_t)CARD_ENTER_SLIDE + 127U) / 255U);
    CompositeCardSlotEx(Slot, (Slot == ActiveSlot) ? 255U : 0U, E, Slide, CARD_ENTER_SLIDE, PushHw);
  }

  /* Bottom countdown, center-expanding progress bar & footer hints over 80..260 ms */
  uint32_t BotRaw = (ElapMs <= 80U) ? 0U : (ElapMs >= INTRO_MS ? 255U : ((ElapMs - 80U) * 255U) / (INTRO_MS - 80U));
  uint32_t BotE = EaseOutCubic255(BotRaw);
  DrawCountdownTextAlpha(ActiveSlot, BOOT_TIMEOUT_SEC, 0, 0, BotE, PushHw);
  DrawProgressBarAlpha(UI_PRIMARY, 1000U, BotE, BotE, PushHw);
  DrawFooterHintsAlpha(KbdState == PIANO_POGO_STATE_READY, HaveKeys, 0, BotE, PushHw);
}

#ifdef PIANO_HOST_FRAME_PTR
/* Replay the real dirty-rectangle animation against the last preview's sprite cache. */
void PianoEarlyPreviewEntrance(unsigned Entry, int KbdState, uint32_t ElapMs) {
  RenderDockEntranceStep(EntryIdxToSlot(Entry), KbdState, 1, ElapMs, 1);
}
#endif

/* A full repaint also refreshes the cached translated captions on each card. */
static void RenderChooserFrame(unsigned ActiveSlot, unsigned Seconds, unsigned Permille,
                               int KbdState, int HaveKeys, int Paused, int Launching) {
  DrawStaticBackgroundAndHeader(GET_BACKBUF());
  for (unsigned I = 0; I < CARD_COUNT; ++I) {
    BakeCardSprite(I, 0);
    BakeCardSprite(I, 1);
  }
  DrawStatusPill(KbdState, 0);
  for (unsigned I = 0; I < CARD_COUNT; ++I) {
    CompositeCardSlot(I, I == ActiveSlot ? 255U : 0U, 0);
  }
  DrawCountdownText(ActiveSlot, Seconds, Paused, Launching, 0);
  DrawProgressBar(Paused && !Launching ? UI_PAUSED : UI_PRIMARY, Paused || Launching ? 1000U : Permille, 0);
  DrawFooterHints(KbdState == PIANO_POGO_STATE_READY, HaveKeys, Paused, 0);
  CopyBufRect(GET_HW_FB(), GET_BACKBUF(), 0, 0, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT);
}

#ifdef PIANO_HOST_FRAME_PTR
void PianoEarlyRenderPreviewMeta(const PIANO_MULTI_META *Meta, uint32_t HiddenMask,
                                 unsigned DefaultEntryIdx, unsigned Seconds,
                                 unsigned Permille, int KbdState, int Paused, int Launching) {
  ConfigureLayoutFromMeta(Meta, HiddenMask);
  RenderChooserFrame(EntryIdxToSlot(DefaultEntryIdx), Seconds, Permille, KbdState, 1, Paused, Launching);
}
#endif

unsigned PianoEarlyChoose(const void *Fdt, const PIANO_MULTI_META *Meta,
                          uint32_t HiddenMask, unsigned DefaultEntryIdx,
                          uint64_t SelectorStart, uint64_t SelectorBytes,
                          const uint8_t *PogoFwLz4, size_t PogoFwLz4Bytes) {
  ConfigureLayoutFromMeta(Meta, HiddenMask);
  unsigned ActiveSlot = EntryIdxToSlot(DefaultEntryIdx);
  unsigned NormalizedDefault = SlotToEntryIdx(ActiveSlot);
#if defined(__aarch64__) && !defined(PIANO_HOST_FRAME_PTR)
  if (!CanDraw(Fdt)) return NormalizedDefault;
  uint64_t Freq = PianoEarlyFrequency();
  if (Freq < 1000000ULL || Freq > 2000000000ULL) return NormalizedDefault;

  /* 1. Enable temporary EL1 1:1 identity MMU (exact AuxLoader.c proven 4-entry L1) */
  PIANO_EARLY_MMU_STATE Mmu = {0};
  PianoUiTryEnableMmu(&Mmu, Fdt, SelectorStart);
  if (!Mmu.Enabled) return NormalizedDefault;

  /* 2. Initialize physical keys (SPMI) & start WN8030 power-up BEFORE entrance animation */
  PIANO_EARLY_KEYS Keys;
  uint8_t Stable = 0, Candidate = 0, NowKey = 0;
  int HaveKeys = PianoEarlyKeysStart(Fdt, &Keys);
  if (HaveKeys && !PianoEarlyKeysSample(&Keys, &Stable)) HaveKeys = 0;
  Candidate = Stable;

  PIANO_EARLY_POGO Pogo;
  uint64_t PogoStartTick = PianoEarlyCounter();
  PianoEarlyPogoStart(&Pogo, PogoFwLz4, PogoFwLz4Bytes, Freq);

  /* Reuse the original, still unmodified ABL splash for detection and dissolve.
   * Only read it after CanDraw and successful MMU setup. Never write storage. */
  PianoEarlyBlitRect64(GET_BACKBUF(), GET_HW_FB(), PANEL_W, PANEL_W, PANEL_W, PANEL_H);
  unsigned Turn = PianoSplashRotation(GET_BACKBUF(), gOrientation);
  if (Turn != ROTATION) {
    PianoEarlySetMenuRotation(Turn);
    ConfigureLayoutFromMeta(Meta, HiddenMask);
  }

  /* 3. Silently pre-bake Nx2 card sprites while Xiaomi first splash stays rock-solid on screen */
  uint32_t CurFocus[MAX_CARDS];
  uint32_t StartFocus[MAX_CARDS];
  for (unsigned I = 0; I < MAX_CARDS; ++I) { CurFocus[I] = 0U; StartFocus[I] = 0U; }
  CurFocus[ActiveSlot] = 255U;
  StartFocus[ActiveSlot] = 255U;

  for (unsigned I = 0; I < CARD_COUNT; ++I) {
    BakeCardSprite(I, 0);
    BakeCardSprite(I, 1);
  }

  /* Silent pre-warm while Xiaomi bootloader logo remains on screen (capped at 2.5 s) */
  int SkipIntro = 0;
  unsigned PendingPogoEv = PIANO_POGO_EV_NONE;
  uint64_t PrewarmDeadline = PogoStartTick + (Freq * 2500ULL) / 1000ULL;
  while (Pogo.State == PIANO_POGO_STATE_SYNC) {
    uint64_t Now = PianoEarlyCounter();
    if (Now >= PrewarmDeadline) break;
    if (HaveKeys && PianoEarlyKeysSample(&Keys, &NowKey) && NowKey != Stable) {
      SkipIntro = 1;
      break;
    }
    unsigned Ev = PianoEarlyPogoPoll(&Pogo, Now);
    if (Ev != PIANO_POGO_EV_NONE) {
      PendingPogoEv = Ev;
      SkipIntro = 1;
      break;
    }
    __asm__ volatile("yield");
  }

  int LastKbdState = Pogo.State;
  int Paused = 0;
  unsigned TimeoutSec = BOOT_TIMEOUT_SEC;
  unsigned ShownSec = TimeoutSec;
  uint64_t FrameStep = Freq / 60ULL;

  /* Phase 1 (0..180 ms): 60fps Cubic Ease-Out dissolve from real Xiaomi splash -> midnight slate */
  if (!SkipIntro) {
    uint64_t IntroStart = PianoEarlyCounter();
    uint64_t DissolveDur = (Freq * 180ULL) / 1000ULL;
    uint64_t IntroLast = 0;
    for (;;) {
      uint64_t Now = PianoEarlyCounter();
      if (HaveKeys && PianoEarlyKeysSample(&Keys, &NowKey) && NowKey != Stable) {
        SkipIntro = 1;
        break;
      }
      unsigned Ev = PianoEarlyPogoPoll(&Pogo, Now);
      LastKbdState = Pogo.State;
      if (Ev != PIANO_POGO_EV_NONE) {
        PendingPogoEv = Ev;
        SkipIntro = 1;
        break;
      }
      uint64_t Elap = Now - IntroStart;
      if (Elap >= DissolveDur) {
        DissolveXiaomiSplashFrame(GET_BACKBUF(), 255U);
        break;
      }
      if (!IntroLast || Now - IntroLast >= FrameStep) {
        IntroLast = Now;
        uint32_t RawT = (uint32_t)((Elap * 255ULL) / DissolveDur);
        DissolveXiaomiSplashFrame(GET_BACKBUF(), EaseOutCubic255(RawT));
      }
      __asm__ volatile("yield");
    }
  }

  /* Prepare clean BackBuf now that Xiaomi splash is dissolved */
  FillBgGradientRect(GET_BACKBUF(), 0, 0, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT);

  /* Phase 2 (180..440 ms): 60fps staggered card glide + header/footer fade-in */
  if (!SkipIntro) {
    uint64_t RiseStart = PianoEarlyCounter();
    uint64_t RiseDur = (Freq * INTRO_MS) / 1000ULL;
    uint64_t IntroLast = 0;
    for (;;) {
      uint64_t Now = PianoEarlyCounter();
      if (HaveKeys && PianoEarlyKeysSample(&Keys, &NowKey) && NowKey != Stable) {
        SkipIntro = 1;
        break;
      }
      unsigned Ev = PianoEarlyPogoPoll(&Pogo, Now);
      LastKbdState = Pogo.State;
      if (Ev != PIANO_POGO_EV_NONE) {
        PendingPogoEv = Ev;
        SkipIntro = 1;
        break;
      }
      uint64_t Elap = Now - RiseStart;
      if (Elap >= RiseDur) {
        RenderDockEntranceStep(ActiveSlot, LastKbdState, HaveKeys, INTRO_MS, 1);
        break;
      }
      if (!IntroLast || Now - IntroLast >= FrameStep) {
        IntroLast = Now;
        uint32_t ElapMs = (uint32_t)((Elap * INTRO_MS) / RiseDur);
        RenderDockEntranceStep(ActiveSlot, LastKbdState, HaveKeys, ElapMs, 1);
      }
      __asm__ volatile("yield");
    }
  }

  /* If user pressed a key during pre-warm/intro, snap immediately to final crisp frame */
  if (SkipIntro) {
    LastKbdState = Pogo.State;
    DrawStaticBackgroundAndHeader(GET_BACKBUF());
    DrawStatusPill(LastKbdState, 0);
    for (unsigned I = 0; I < CARD_COUNT; ++I) CompositeCardSlot(I, CurFocus[I], 0);
    DrawCountdownText(ActiveSlot, ShownSec, 0, 0, 0);
    DrawProgressBar(UI_PRIMARY, 1000U, 0);
    DrawFooterHints(LastKbdState == PIANO_POGO_STATE_READY, HaveKeys, 0, 0);
    CopyBufRect(GET_HW_FB(), GET_BACKBUF(), 0, 0, (int32_t)FRAME_WIDTH, (int32_t)FRAME_HEIGHT);
  }
  gChooserRendered = CHOOSER_RENDERED;
  if (Pogo.State == PIANO_POGO_STATE_READY) Pogo.JustAttached = 0;

  uint64_t StartTick   = PianoEarlyCounter();
  uint64_t TimeoutSpan = Freq * (uint64_t)TimeoutSec;
  uint64_t Deadline    = StartTick + TimeoutSpan;
  uint64_t KbdGraceEnd = StartTick + (Freq * 1500ULL) / 1000ULL;
  uint64_t LastKeyPoll = StartTick;
  uint64_t LastFrame   = StartTick;
  uint64_t PowerDown   = 0;
  PIANO_MENU_KEYS Volume = {0};
  unsigned Samples = 0;
  int      ExtendedKbd = (Pogo.State == PIANO_POGO_STATE_READY);
  int      Confirmed   = 0;

  /* 170 ms smooth Ease-Out transition state */
  const uint64_t AnimDur   = (Freq * 170ULL) / 1000ULL;
  int Animating = 0;
  uint64_t AnimStart = StartTick;

  for (;;) {
    uint64_t Now = PianoEarlyCounter();
    /* Brief safety grace only if keyboard is still syncing past the 2.5 s splash pre-warm */
    if (!Paused && Pogo.State == PIANO_POGO_STATE_SYNC && Now < KbdGraceEnd &&
        (Deadline < Now + Freq)) {
      Deadline = Now + Freq;
    }
    if (!Paused && Now >= Deadline) break;

    int NeedSelect = 0;
    unsigned NewSlot = ActiveSlot;
    int TogglePause = 0;
    int ToggleLanguage = 0;

    /* A. Poll async Nanosic WN8030 magnetic keyboard (consume any intro key first) */
    unsigned PogoEv = PendingPogoEv;
    PendingPogoEv = PIANO_POGO_EV_NONE;
    if (PogoEv == PIANO_POGO_EV_NONE) PogoEv = PianoEarlyPogoPoll(&Pogo, Now);
    if (Pogo.State != LastKbdState) {
      LastKbdState = Pogo.State;
      DrawStatusPill(LastKbdState, 1);
      DrawFooterHints(LastKbdState == PIANO_POGO_STATE_READY, HaveKeys, Paused, 1);
    }
    if (Pogo.JustAttached) {
      Pogo.JustAttached = 0;
      if (!ExtendedKbd && !Paused) {
        ExtendedKbd = 1;
        TimeoutSpan = Freq * (uint64_t)BOOT_TIMEOUT_SEC;
        if (Deadline - Now < TimeoutSpan) Deadline = Now + TimeoutSpan;
      }
    }
    if (PogoEv == PIANO_POGO_EV_PREV)      { NewSlot = (ActiveSlot + CARD_COUNT - 1U) % CARD_COUNT; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_NEXT) { NewSlot = (ActiveSlot + 1U) % CARD_COUNT; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_SLOT0){ NewSlot = 0U; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_SLOT1 && CARD_COUNT > 1U){ NewSlot = 1U; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_SLOT2 && CARD_COUNT > 2U){ NewSlot = 2U; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_SLOT3 && CARD_COUNT > 3U){ NewSlot = 3U; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_SLOT4 && CARD_COUNT > 4U){ NewSlot = 4U; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_SLOT5 && CARD_COUNT > 5U){ NewSlot = 5U; NeedSelect = 1; }
    else if (PogoEv == PIANO_POGO_EV_LANGUAGE) { ToggleLanguage = 1; }
    else if (PogoEv == PIANO_POGO_EV_PAUSE){ TogglePause = 1; }
    else if (PogoEv == PIANO_POGO_EV_CONFIRM) { Confirmed = 1; break; }

    /* B. Poll physical buttons (SPMI, 50 Hz debounce + hold auto-repeat + Vol+ & Vol- pause chord) */
    if (HaveKeys && Now - LastKeyPoll >= Freq / 50ULL) {
      LastKeyPoll = Now;
      if (!PianoEarlyKeysSample(&Keys, &NowKey)) {
        HaveKeys = 0;
        DrawFooterHints(LastKbdState == PIANO_POGO_STATE_READY, 0, Paused, 1);
      } else {
        if (NowKey != Candidate) {
          Candidate = NowKey;
          Samples = 1;
        } else {
          if (Samples < 2) ++Samples;
          if (Samples >= 2) {
            uint8_t Pressed = (uint8_t)(NowKey & ~Stable);
            uint8_t Released = (uint8_t)(Stable & ~NowKey);
            unsigned Event = PianoMenuVolumeEvent(&Volume, Stable, NowKey, Now, Freq);
            if (Event == PIANO_POGO_EV_LANGUAGE) ToggleLanguage = 1;
            else if (Event == PIANO_POGO_EV_PAUSE) TogglePause = 1;
            else if (Event == PIANO_POGO_EV_PREV || Event == PIANO_POGO_EV_NEXT) {
              NewSlot = (ActiveSlot + (Event == PIANO_POGO_EV_NEXT ? 1U : CARD_COUNT - 1U)) % CARD_COUNT;
              NeedSelect = 1;
            }
            /* A chord close to timeout must have time to finish. */
            if (!Paused && (Volume.Chord == CHORD_HELD || (Volume.Single && !Volume.Repeating)) &&
                Deadline < Volume.Next + Freq / 5U)
              Deadline = Volume.Next + Freq / 5U;
            if (Pressed & PIANO_EARLY_KEY_POWER) PowerDown = Now;
            if (NowKey & (PIANO_EARLY_KEY_UP | PIANO_EARLY_KEY_DOWN)) PowerDown = 0;
            if ((Released & PIANO_EARLY_KEY_POWER) && PowerDown && Now - PowerDown < Freq) {
              Confirmed = 1;
              break;
            }
            Stable = NowKey;
          }
        }
      }
    }

    if (ToggleLanguage) {
      PianoEarlySetMenuEnglish(!PianoEarlyMenuEnglish());
      Animating = 0;
      for (unsigned I = 0; I < CARD_COUNT; ++I) CurFocus[I] = I == ActiveSlot ? 255U : 0U;
      ShownSec = BOOT_TIMEOUT_SEC;
      RenderChooserFrame(ActiveSlot, ShownSec, 1000U, LastKbdState, HaveKeys, Paused, 0);
      if (!Paused) Deadline = PianoEarlyCounter() + TimeoutSpan;
      continue;
    }

    /* C. Apply Pause toggle */
    if (TogglePause) {
      Paused = !Paused;
      if (!Paused) {
        TimeoutSpan = Freq * (uint64_t)BOOT_TIMEOUT_SEC;
        Deadline = Now + TimeoutSpan;
        ShownSec = BOOT_TIMEOUT_SEC;
      }
      DrawCountdownText(ActiveSlot, ShownSec, Paused, 0, 1);
      DrawProgressBar(Paused ? UI_PAUSED : UI_PRIMARY,
                      Paused ? 1000U : (unsigned)(((Deadline - Now) * 1000ULL) / TimeoutSpan), 1);
      DrawFooterHints(LastKbdState == PIANO_POGO_STATE_READY, HaveKeys, Paused, 1);
    }

    /* D. Apply Card switch (interruptible smooth Ease-Out transition) */
    if (NeedSelect && NewSlot != ActiveSlot) {
      for (unsigned I = 0; I < CARD_COUNT; ++I) StartFocus[I] = CurFocus[I];
      ActiveSlot = NewSlot;
      Animating = 1;
      AnimStart = Now;
      if (!Paused) {
        TimeoutSpan = Freq * (uint64_t)BOOT_TIMEOUT_SEC;
        Deadline = Now + TimeoutSpan;
        ShownSec = BOOT_TIMEOUT_SEC;
      }
      DrawCountdownText(ActiveSlot, ShownSec, Paused, 0, 1);
    }

    /* E. 60fps Animation & Smooth Continuous Progress Bar Tick */
    if (Now - LastFrame >= FrameStep) {
      LastFrame = Now;
      if (Animating) {
        uint64_t Elap = Now - AnimStart;
        uint32_t RawT = (Elap >= AnimDur) ? 255U : (uint32_t)((Elap * 255ULL) / AnimDur);
        uint32_t Eased = EaseOutCubic255(RawT);
        for (unsigned I = 0; I < CARD_COUNT; ++I) {
          uint32_t Goal = (I == ActiveSlot) ? 255U : 0U;
          uint32_t NextF = (uint32_t)((StartFocus[I] * (255U - Eased) + Goal * Eased + 127U) / 255U);
          if (NextF != CurFocus[I]) {
            CurFocus[I] = NextF;
            CompositeCardSlot(I, CurFocus[I], 1);
          }
        }
        if (RawT >= 255U) Animating = 0;
      }
      if (!Paused) {
        uint64_t Rem = (Now < Deadline) ? (Deadline - Now) : 0ULL;
        unsigned Sec = (unsigned)((Rem + Freq - 1ULL) / Freq);
        if (Sec != ShownSec) {
          ShownSec = Sec;
          DrawCountdownText(ActiveSlot, ShownSec, 0, 0, 1);
        }
        unsigned Permille = (TimeoutSpan > 0ULL) ? (unsigned)((Rem * 1000ULL) / TimeoutSpan) : 0U;
        DrawProgressBar(UI_PRIMARY, Permille, 1);
      }
    }
    __asm__ volatile("yield");
  }

  /* 4. Final Launch Confirmation Visual Frame (while MMU is still ON -> instant!) */
  for (unsigned I = 0; I < CARD_COUNT; ++I) {
    uint32_t Goal = (I == ActiveSlot) ? 255U : 0U;
    if (CurFocus[I] != Goal) {
      CurFocus[I] = Goal;
      CompositeCardSlot(I, Goal, 1);
    }
  }
  DrawCountdownText(ActiveSlot, 0U, 0, 1, 1);
  DrawProgressBar(UI_PRIMARY, 1000U, 1);
  if (Confirmed) {
    uint64_t Brief = PianoEarlyCounter() + (Freq * 110ULL) / 1000ULL;
    while (PianoEarlyCounter() < Brief) __asm__ volatile("yield");
  }

  /* 5. Cleanly power down magnetic keyboard & restore RPMh + TLMM before disabling MMU */
  PianoEarlyPogoStop(&Pogo);

  /* 6. Pure register-only PoC clean+invalidate & exact EL1 MMU teardown */
  PianoEarlyMmuDisable(&Mmu, SelectorStart, SelectorBytes, PIANO_UI_CLEAN_START, PIANO_UI_CLEAN_BYTES);
  return SlotToEntryIdx(ActiveSlot);
#else
  (void)Fdt; (void)SelectorStart; (void)SelectorBytes; (void)PogoFwLz4; (void)PogoFwLz4Bytes;
  return NormalizedDefault;
#endif
}
