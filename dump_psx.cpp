#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

#include "dump_psx.h"
#include "game.h"
#include "mdec.h"
#include "resource.h"
#include "util.h"
#include "video.h"

static const char *_levelPrefixes[] = { "rock", "fort", "pwr1", "isld", "lava", "pwr2", "lar1", "lar2", "dark" };

static void writeChunk(FILE *fp, const char *type, const uint8_t *data, uint32_t len) {
	uint8_t hdr[8] = { uint8_t(len >> 24), uint8_t(len >> 16), uint8_t(len >> 8), uint8_t(len), uint8_t(type[0]), uint8_t(type[1]), uint8_t(type[2]), uint8_t(type[3]) };
	fwrite(hdr, 1, 8, fp);
	if (len) {
		fwrite(data, 1, len, fp);
	}
	uint32_t crc = crc32(0, hdr + 4, 4);
	crc = crc32(crc, data, len);
	const uint8_t c[4] = { uint8_t(crc >> 24), uint8_t(crc >> 16), uint8_t(crc >> 8), uint8_t(crc) };
	fwrite(c, 1, 4, fp);
}

static void savePNG(const char *path, const uint8_t *rgb, int w, int h) {
	const int stride = w * 3 + 1;
	uint8_t *raw = (uint8_t *)malloc(stride * h);
	for (int y = 0; y < h; ++y) {
		raw[y * stride] = 0;
		memcpy(raw + y * stride + 1, rgb + y * w * 3, w * 3);
	}
	uLongf zlen = compressBound(stride * h);
	uint8_t *z = (uint8_t *)malloc(zlen);
	compress2(z, &zlen, raw, stride * h, 9);
	FILE *fp = fopen(path, "wb");
	if (fp) {
		static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
		fwrite(sig, 1, 8, fp);
		const uint8_t ihdr[13] = { uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w), uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, 2, 0, 0, 0 };
		writeChunk(fp, "IHDR", ihdr, 13);
		writeChunk(fp, "IDAT", z, zlen);
		writeChunk(fp, "IEND", 0, 0);
		fclose(fp);
	}
	free(z);
	free(raw);
}

static uint8_t clip(float v) {
	return v < 0 ? 0 : (v > 255 ? 255 : uint8_t(v + .5f));
}

// BT.601 limited range, matching SDL's automatic conversion for SD YV12 textures
static void yuvToRgb(const MdecOutput *mdec, int w, int h, uint8_t *rgb) {
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const float Y = 1.164f * (mdec->planes[kOutputPlaneY].ptr[y * mdec->planes[kOutputPlaneY].pitch + x] - 16);
			const float U = mdec->planes[kOutputPlaneCb].ptr[(y / 2) * mdec->planes[kOutputPlaneCb].pitch + x / 2] - 128;
			const float V = mdec->planes[kOutputPlaneCr].ptr[(y / 2) * mdec->planes[kOutputPlaneCr].pitch + x / 2] - 128;
			uint8_t *p = rgb + (y * w + x) * 3;
			p[0] = clip(Y + 1.596f * V);
			p[1] = clip(Y - 0.392f * U - 0.813f * V);
			p[2] = clip(Y + 2.017f * U);
		}
	}
}

uint32_t psxOverlayHash(const uint8_t *src) {
	const int len = READ_LE_UINT16(src + 2) + 2;
	uint32_t h = 2166136261u;
	for (int i = 0; i < len; ++i) {
		h = (h ^ src[i]) * 16777619u;
	}
	return h;
}

static bool fileExists(const char *path) {
	FILE *fp = fopen(path, "rb");
	if (fp) {
		fclose(fp);
		return true;
	}
	return false;
}

static void dumpOverlaysPsx(Resource *res, Video *video, int screen, const char *outDir, uint8_t *rgb, int *count) {
	const LvlBackgroundData *dat = &res->_resLvlScreenBackgroundDataTable[screen];
	if (!dat->backgroundBitmapTable[0]) {
		return;
	}
	for (int a = 0; a < 8; ++a) {
		const uint8_t *data = dat->backgroundAnimationTable[a];
		if (!data) {
			continue;
		}
		const int framesCount = READ_LE_UINT32(data);
		data += 8;
		for (int f = 0; f < framesCount; ++f) {
			const uint8_t *ovl = data + 4;
			data = ovl + READ_LE_UINT16(ovl + 2) + 2;
			if (READ_LE_UINT16(ovl + 2) <= 8) {
				continue;
			}
			char path[512];
			snprintf(path, sizeof(path), "%s/ovl_%08x_0.png", outDir, psxOverlayHash(ovl));
			if (fileExists(path)) {
				continue;
			}
			MdecOutput *mdec = &video->_mdec;
			mdec->x = mdec->y = 0;
			mdec->w = Video::W;
			mdec->h = Video::H;
			decodeMDEC(dat->backgroundBitmapTable[0] + 4, Video::W * Video::H * sizeof(uint16_t), 0, 0, Video::W, Video::H, mdec);
			video->_hdOverlaysCount = 0;
			video->decodeBackgroundOverlayPsx(ovl);
			yuvToRgb(mdec, Video::W, Video::H, rgb);
			for (int i = 0; i < video->_hdOverlaysCount; ++i) {
				const HdOverlay *o = &video->_hdOverlays[i];
				uint8_t *crop = (uint8_t *)malloc(o->cropW * o->cropH * 3);
				for (int y = 0; y < o->cropH; ++y) {
					memcpy(crop + y * o->cropW * 3, rgb + ((o->cropY + y) * Video::W + o->cropX) * 3, o->cropW * 3);
				}
				snprintf(path, sizeof(path), "%s/%s.png", outDir, o->name);
				savePNG(path, crop, o->cropW, o->cropH);
				free(crop);
				++*count;
			}
		}
	}
}

void psxBackgroundName(char *buf, int size, int level, int screen, int num) {
	snprintf(buf, size, "%s_%02d_%d", _levelPrefixes[level], screen, num);
}

void dumpBackgroundsPsx(Game *g, const char *outDir) {
	Resource *res = g->_res;
	Video *video = g->_video;
	video->initPsx();
	uint8_t *rgb = (uint8_t *)malloc(Video::W * Video::H * 3);
	int count = 0;
	int overlaysCount = 0;
	for (int level = 0; level < kLvl_test; ++level) {
		res->loadLevelData(level);
		for (unsigned int screen = 0; screen < res->_lvlHdr.screensCount; ++screen) {
			const LvlBackgroundData *dat = &res->_resLvlScreenBackgroundDataTable[screen];
			for (int i = 0; i < 4; ++i) {
				if (!dat->backgroundBitmapTable[i]) {
					continue;
				}
				MdecOutput *mdec = &video->_mdec;
				mdec->x = mdec->y = 0;
				mdec->w = Video::W;
				mdec->h = Video::H;
				decodeMDEC(dat->backgroundBitmapTable[i] + 4, Video::W * Video::H * sizeof(uint16_t), 0, 0, Video::W, Video::H, mdec);
				yuvToRgb(mdec, Video::W, Video::H, rgb);
				char name[32];
				psxBackgroundName(name, sizeof(name), level, screen, i);
				char path[512];
				snprintf(path, sizeof(path), "%s/%s.png", outDir, name);
				savePNG(path, rgb, Video::W, Video::H);
				++count;
			}
		}
		for (unsigned int screen = 0; screen < res->_lvlHdr.screensCount; ++screen) {
			dumpOverlaysPsx(res, video, screen, outDir, rgb, &overlaysCount);
		}
		res->unloadLvlData();
	}
	free(rgb);
	fprintf(stdout, "%d backgrounds and %d overlays written to '%s'\n", count, overlaysCount, outDir);
}
