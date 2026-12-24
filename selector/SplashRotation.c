/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Read-only, bounded sampling of the Xiaomi first screen captured before the
 * chooser draws anything. ABL has already oriented the art for this boot. */
#include "SplashRotation.h"

#define CX ((int)PANEL_W / 2)
#define CY ((int)PANEL_H / 2)
#define UNKNOWN 4U

typedef struct {
  int Left, Top, Width, Height;
} BOUNDS;

static inline int Brightness(uint32_t C) {
  /* Ignore alpha and allow either RGB or BGR scanout. */
  return (int)((C & 255U) + ((C >> 8) & 255U) + ((C >> 16) & 255U));
}

static inline int Abs(int X) { return X < 0 ? -X : X; }

/* Exclude the top unlock icon and bottom Android text. Accept a dark or light
 * uniform background. A full-screen image or a scattered pattern fails closed. */
static int FindMark(const uint32_t *Frame, int Bg, BOUNDS *Box) {
  int Left = CX + 720, Right = CX - 720, Top = CY + 600, Bottom = CY - 600;
  unsigned Count = 0;
  for (int Y = CY - 600; Y < CY + 600; Y += 4) {
    for (int X = CX - 720; X < CX + 720; X += 4) {
      if (Abs(Brightness(Frame[Y * PANEL_W + X]) - Bg) < 135) continue;
      if (X < Left) Left = X;
      if (X > Right) Right = X;
      if (Y < Top) Top = Y;
      if (Y > Bottom) Bottom = Y;
      ++Count;
    }
  }
  int W = Right - Left + 4, H = Bottom - Top + 4;
  if (Count < 120 || W < 60 || H < 60 || W > 1160 || H > 1160 ||
      Abs(Left + Right - 2 * CX) > 640 || Abs(Top + Bottom - 2 * CY) > 640 ||
      Count * 16U < (unsigned)(W * H) / 12U) return 0;
  *Box = (BOUNDS){ Left, Top, W, H };
  return 1;
}

/* Probe short runs across the arch, gap, short middle stem and separate right
 * stem of the Mi mark. Test both polarities, so white/orange badges and plain
 * lettering need no stored bitmap. Each candidate is in its own upright space. */
static unsigned MarkScore(const uint32_t *Frame, BOUNDS B, unsigned Turn) {
  static const uint8_t Columns[7] = { 8, 22, 36, 50, 64, 78, 92 };
  static const uint8_t Rows[5] = { 10, 30, 50, 69, 87 };
  static const uint8_t Stems[5] = { 0x4F, 0x51, 0x55, 0x55, 0x55 };
  int W = Turn & 1 ? B.Height : B.Width, H = Turn & 1 ? B.Width : B.Height;
  int Badge = Abs(W - H) * 5 <= H;
  if (!Badge && (W * 10 < H * 13 || W > H * 2)) return 0;
  int Samples[35], Ink = 0, Paper = 0, InkCount = 0;
  for (int I = 0; I < 35; ++I) {
    int U = Columns[I % 7], V = Rows[I / 7];
    if (Badge) { U = 20 + U * 60 / 100; V = 31 + V * 38 / 100; }
    int X = Turn == 1 ? 100 - V : Turn == 2 ? 100 - U : Turn == 3 ? V : U;
    int Y = Turn == 1 ? U : Turn == 2 ? 100 - V : Turn == 3 ? 100 - U : V;
    int Px = B.Left + B.Width * X / 100, Py = B.Top + B.Height * Y / 100;
    Samples[I] = Brightness(Frame[Py * PANEL_W + Px]);
    if (Stems[I / 7] & (1U << (I % 7))) { Ink += Samples[I]; ++InkCount; }
    else Paper += Samples[I];
  }
  Ink /= InkCount;
  Paper /= 35 - InkCount;
  if (Abs(Ink - Paper) < 110) return 0;
  unsigned Score = 0;
  for (int I = 0; I < 35; ++I) {
    int IsInk = Abs(Samples[I] - Ink) < Abs(Samples[I] - Paper);
    if (IsInk == ((Stems[I / 7] >> (I % 7)) & 1)) ++Score;
  }
  return Score;
}

/* The small centred footer is wider than it is tall. A square padlock on the
 * opposite edge does not count. Reject a dense bar or multiple possible feet. */
static int HasFooter(const uint32_t *Frame, int Bg, unsigned Turn) {
  int Depth = (Turn & 1 ? CX : CY) / 2;
  int Left = 600, Right = -600, Top = Depth, Bottom = 0, Count = 0;
  for (int D = 12; D < Depth; D += 6) {
    for (int U = -600; U <= 600; U += 6) {
      int X = Turn == 1 ? D : Turn == 3 ? 2 * CX - 1 - D : CX + U;
      int Y = Turn == 0 ? 2 * CY - 1 - D : Turn == 2 ? D : CY + U;
      if (Abs(Brightness(Frame[Y * PANEL_W + X]) - Bg) < 135) continue;
      if (U < Left) Left = U;
      if (U > Right) Right = U;
      if (D < Top) Top = D;
      if (D > Bottom) Bottom = D;
      ++Count;
    }
  }
  int W = Right - Left + 6, H = Bottom - Top + 6;
  return Count >= 40 && W >= 132 && W < 1100 && H >= 24 && H < 320 &&
         W > 2 * H && Abs(Left + Right) < W / 3 &&
         Count * 36 > W * H / 24 && Count * 36 < W * H * 3 / 4;
}

unsigned PianoSplashRotation(const uint32_t *Frame, unsigned Preference) {
  unsigned Fallback = Preference & 3U;
  if ((Preference & 4U) || !Frame) return Fallback;
  int Bg = Brightness(Frame[0]);
  if (Abs(Brightness(Frame[PANEL_W - 1]) - Bg) > 60 ||
      Abs(Brightness(Frame[PANEL_W * (PANEL_H - 1)]) - Bg) > 60 ||
      Abs(Brightness(Frame[PANEL_W * PANEL_H - 1]) - Bg) > 60) return Fallback;
  BOUNDS Box;
  if (!FindMark(Frame, Bg, &Box)) return Fallback;
  unsigned Best = 0, Second = 0, Mark = UNKNOWN, Footer = UNKNOWN, Footers = 0;
  for (unsigned Turn = 0; Turn < 4; ++Turn) {
    unsigned Score = MarkScore(Frame, Box, Turn);
    if (Score > Best) { Second = Best; Best = Score; Mark = Turn; }
    else if (Score > Second) Second = Score;
    if (HasFooter(Frame, Bg, Turn)) { Footer = Turn; ++Footers; }
  }
  if (Best < 31 || Best < Second + 3) Mark = UNKNOWN;
  if (Footers == 1) return Mark == UNKNOWN || Mark == Footer ? Footer : Fallback;
  return Mark == UNKNOWN ? Fallback : Mark;
}
