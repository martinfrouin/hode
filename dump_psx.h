#ifndef DUMP_PSX_H__
#define DUMP_PSX_H__

struct Game;

#include <stdint.h>

uint32_t psxOverlayHash(const uint8_t *src);
uint32_t psxImageHash(const uint8_t *src, int size);
void dumpImagesPsx(Game *g, const char *outDir);
void psxBackgroundName(char *buf, int size, int level, int screen, int num);
bool psxDecodeSprite(const uint8_t *src, int w, int h, uint8_t *idx, uint8_t *mask);
uint32_t psxSpriteHash(const uint8_t *idx, const uint8_t *mask, int w, int h);
void dumpSpritesPsx(Game *g, const char *outDir);
void dumpBackgroundsPsx(Game *g, const char *outDir);
void dumpPafFrames(Game *g, const char *outDir, int step);

#endif
