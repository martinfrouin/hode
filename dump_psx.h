#ifndef DUMP_PSX_H__
#define DUMP_PSX_H__

struct Game;

#include <stdint.h>

uint32_t psxOverlayHash(const uint8_t *src);
void psxBackgroundName(char *buf, int size, int level, int screen, int num);
void dumpBackgroundsPsx(Game *g, const char *outDir);

#endif
