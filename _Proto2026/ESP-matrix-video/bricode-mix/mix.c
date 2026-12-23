// Bricode "mix video" : tuile les videos 64x64 testees sur la matrice
// en grille 5x3 sur un ecran Bricode 320x240 (5*64 = 320 pile), avec une case
// "solo" qui change au rythme du BPM (les autres sont assombries).
// Windows + ffmpeg dans le PATH.  Usage : mix [dossier] [sortie.mp4] [secondes] [bpm]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <io.h>
#include <fcntl.h>

#define T 64            // taille d'une tuile (= matrice 64x64)
#define COLS 5
#define ROWS 3
#define W (COLS * T)    // 320
#define H 240           // ecran Bricode ; bande du bas (48 px) = barre de rythme
#define FPS 30
#define NT (COLS * ROWS)

static unsigned char tile[NT][T * T * 3];
static unsigned char img[W * H * 3];

int main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : "..\\Video64x64";
  const char *out = argc > 2 ? argv[2] : "bricode-mix.mp4";
  int secs = argc > 3 ? atoi(argv[3]) : 20;
  int bpm = argc > 4 ? atoi(argv[4]) : 120;
  if (secs < 1 || bpm < 1) return 1;

  // liste des .mp4 du dossier
  static char names[64][MAX_PATH];
  int n = 0;
  char pat[MAX_PATH];
  snprintf(pat, sizeof pat, "%s\\*.mp4", dir);
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(pat, &fd);
  if (h == INVALID_HANDLE_VALUE) { fprintf(stderr, "aucun mp4 dans %s\n", dir); return 1; }
  do snprintf(names[n++], MAX_PATH, "%s\\%s", dir, fd.cFileName); while (n < 64 && FindNextFileA(h, &fd));
  FindClose(h);

  // un decodeur ffmpeg par case ; si moins de videos que de cases, on reboucle avec un decalage
  FILE *in[NT];
  for (int i = 0; i < NT; i++) {
    char cmd[2 * MAX_PATH + 200];
    snprintf(cmd, sizeof cmd,
      "ffmpeg -v error -stream_loop -1 -ss %d -i \"%s\" -vf scale=%d:%d:flags=neighbor -r %d -frames:v %d -f rawvideo -pix_fmt rgb24 -",
      (i / n) * 3, names[i % n], T, T, FPS, secs * FPS);
    in[i] = _popen(cmd, "rb");
    if (!in[i]) { fprintf(stderr, "ffmpeg introuvable\n"); return 1; }
  }
  // sortie : x3 en voisin le plus proche pour que ce soit lisible a l'ecran
  char ocmd[MAX_PATH + 200];
  snprintf(ocmd, sizeof ocmd,
    "ffmpeg -v error -y -f rawvideo -pix_fmt rgb24 -s %dx%d -r %d -i - -vf scale=%d:%d:flags=neighbor -pix_fmt yuv420p \"%s\"",
    W, H, FPS, W * 3, H * 3, out);
  FILE *o = _popen(ocmd, "wb");
  if (!o) return 1;

  int frames = secs * FPS, fpb = FPS * 60 / bpm;   // images par temps
  int shorts = 0;
  for (int f = 0; f < frames; f++) {
    for (int i = 0; i < NT; i++)
      if (fread(tile[i], 1, T * T * 3, in[i]) != T * T * 3) { memset(tile[i], 0, T * T * 3); shorts++; }
    int solo = (f / fpb) % NT, flash = fpb - f % fpb;   // flash = decroit sur chaque temps
    memset(img, 0, sizeof img);
    for (int i = 0; i < NT; i++) {
      int gain = i == solo ? 256 : 110;                  // /256
      int ox = (i % COLS) * T, oy = (i / COLS) * T;
      for (int y = 0; y < T; y++)
        for (int x = 0; x < T * 3; x++) {
          int v = tile[i][y * T * 3 + x] * gain >> 8;
          if (i == solo) v += flash * 8;
          img[((oy + y) * W) * 3 + ox * 3 + x] = v > 255 ? 255 : v;
        }
    }
    // barre de rythme (bande du bas) : un pas par case
    int bx = solo * (W / NT);
    for (int y = T * ROWS + 8; y < H - 8; y++)
      for (int x = bx; x < bx + W / NT - 2; x++) {
        unsigned char *p = &img[(y * W + x) * 3];
        p[0] = 255; p[1] = 120; p[2] = 0;
      }
    fwrite(img, 1, sizeof img, o);
  }
  _pclose(o);
  for (int i = 0; i < NT; i++) _pclose(in[i]);
  printf("%d images, %d lectures courtes -> %s\n", frames, shorts, out);
  return 0;
}
