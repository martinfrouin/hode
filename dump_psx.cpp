#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

#include "dump_psx.h"
#include "game.h"
#include "lzw.h"
#include "menu.h"
#include "mdec.h"
#include "paf.h"
#include "resource.h"
#include "util.h"
#include "video.h"

static const int kMaxSpriteSize = 512;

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

static void savePNG(const char *path, const uint8_t *rgb, int w, int h, int bpp = 3) {
	const int stride = w * bpp + 1;
	uint8_t *raw = (uint8_t *)malloc(stride * h);
	for (int y = 0; y < h; ++y) {
		raw[y * stride] = 0;
		memcpy(raw + y * stride + 1, rgb + y * w * bpp, w * bpp);
	}
	uLongf zlen = compressBound(stride * h);
	uint8_t *z = (uint8_t *)malloc(zlen);
	compress2(z, &zlen, raw, stride * h, 9);
	FILE *fp = fopen(path, "wb");
	if (fp) {
		static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
		fwrite(sig, 1, 8, fp);
		const uint8_t ihdr[13] = { uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w), uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, uint8_t(bpp == 4 ? 6 : (bpp == 2 ? 4 : 2)), 0, 0, 0 };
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

uint32_t psxImageHash(const uint8_t *src, int size) {
	uint32_t h = 2166136261u;
	for (int i = 0; i < size; ++i) {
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

static void dumpOverlaysPsx(Resource *res, Video *video, int level, int screen, const char *outDir, uint8_t *rgb, int *count, FILE *manifest) {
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
				char bgName[32];
				psxBackgroundName(bgName, sizeof(bgName), level, screen, 0);
				fprintf(manifest, "%s %s %d %d %d %d\n", o->name, bgName, o->cropX, o->cropY, o->cropW, o->cropH);
				++*count;
			}
		}
	}
}

void psxBackgroundName(char *buf, int size, int level, int screen, int num) {
	snprintf(buf, size, "%s_%02d_%d", _levelPrefixes[level], screen, num);
}

bool psxDecodeSprite(const uint8_t *src, int w, int h, uint8_t *idx, uint8_t *mask) {
	memset(mask, 0, w * h);
	int x = 0, y = 0;
	while (1) {
		const int code = *src++;
		int count = code & 0x3F;
		switch (code >> 6) {
		case 0:
		case 1: {
				const int color = (code >> 6) == 1 ? *src++ : -1;
				if (x < 0 || x + count > w || y < 0 || y >= h) {
					return false;
				}
				for (int i = 0; i < count; ++i) {
					idx[y * w + x + i] = (color < 0) ? src[i] : color;
					mask[y * w + x + i] = 1;
				}
				x += count;
				if (color < 0) {
					src += count;
				}
			}
			break;
		case 2:
			if (count == 0) {
				count = *src++;
			}
			x += count;
			break;
		case 3:
			if (count == 0) {
				count = *src++;
				if (count == 0) {
					return true;
				}
			}
			y += count;
			x = *src++;
			break;
		}
	}
}

uint32_t psxSpriteHash(const uint8_t *idx, const uint8_t *mask, int w, int h) {
	uint32_t hash = 2166136261u;
	const uint8_t dim[4] = { uint8_t(w), uint8_t(w >> 8), uint8_t(h), uint8_t(h >> 8) };
	for (int i = 0; i < 4; ++i) {
		hash = (hash ^ dim[i]) * 16777619u;
	}
	for (int i = 0; i < w * h; ++i) {
		hash = (hash ^ (mask[i] ? idx[i] : 0)) * 16777619u;
		hash = (hash ^ mask[i]) * 16777619u;
	}
	return hash;
}

static int countDistinctColors(const uint8_t *pal, const bool *used) {
	int count = 0;
	for (int i = 0; i < 256; ++i) {
		if (!used[i]) {
			continue;
		}
		bool dup = false;
		for (int j = 0; j < i && !dup; ++j) {
			dup = used[j] && memcmp(pal + i * 3, pal + j * 3, 3) == 0;
		}
		count += dup ? 0 : 1;
	}
	return count;
}

// transparent pixels take the color of the nearest opaque one, so the upscaler sees no fringe colors
static void fillTransparent(uint8_t *rgba, int w, int h) {
	static uint8_t filled[kMaxSpriteSize * kMaxSpriteSize], next[kMaxSpriteSize * kMaxSpriteSize];
	for (int i = 0; i < w * h; ++i) {
		filled[i] = rgba[i * 4 + 3] != 0;
	}
	for (int pass = 0; pass < 64; ++pass) {
		bool changed = false;
		memcpy(next, filled, w * h);
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				const int i = y * w + x;
				if (filled[i]) {
					continue;
				}
				static const int dxy[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				for (int d = 0; d < 4; ++d) {
					const int nx = x + dxy[d][0], ny = y + dxy[d][1];
					if (nx >= 0 && nx < w && ny >= 0 && ny < h && filled[ny * w + nx]) {
						memcpy(rgba + i * 4, rgba + (ny * w + nx) * 4, 3);
						next[i] = 1;
						changed = true;
						break;
					}
				}
			}
		}
		memcpy(filled, next, w * h);
		if (!changed) {
			break;
		}
	}
}

static FILE *_spritesManifest;
static int _spritesLevel, _spritesType;

static void dumpSpriteImage(const uint8_t *src, int w, int h, const uint8_t *const *palettes, int palettesCount, const char *outDir, int *count) {
	static uint8_t idx[kMaxSpriteSize * kMaxSpriteSize], mask[kMaxSpriteSize * kMaxSpriteSize], buf[kMaxSpriteSize * kMaxSpriteSize * 4];
	if (!src || w == 0 || h == 0 || w > kMaxSpriteSize || h > kMaxSpriteSize || !psxDecodeSprite(src, w, h, idx, mask)) {
		return;
	}
	char path[512];
	snprintf(path, sizeof(path), "%s/spr_%08x.png", outDir, psxSpriteHash(idx, mask, w, h));
	if (_spritesManifest) {
		fprintf(_spritesManifest, "%d %d %08x\n", _spritesLevel, _spritesType, psxSpriteHash(idx, mask, w, h));
	}
	if (fileExists(path)) {
		return;
	}
	bool used[256] = { false };
	for (int i = 0; i < w * h; ++i) {
		if (mask[i]) {
			used[idx[i]] = true;
		}
	}
	const uint8_t *pal = palettes[0];
	int best = -1;
	for (int i = 0; i < palettesCount; ++i) {
		const int n = countDistinctColors(palettes[i], used);
		if (n > best) {
			best = n;
			pal = palettes[i];
		}
	}
	for (int i = 0; i < w * h; ++i) {
		memcpy(buf + i * 4, pal + idx[i] * 3, 3);
		buf[i * 4 + 3] = mask[i] ? 255 : 0;
	}
	fillTransparent(buf, w, h);
	savePNG(path, buf, w, h, 4);
	for (int i = 0; i < w * h; ++i) {
		buf[i * 2] = mask[i] ? idx[i] : 0;
		buf[i * 2 + 1] = mask[i] ? 255 : 0;
	}
	snprintf(path + strlen(path) - 4, 8, "_i.png");
	savePNG(path, buf, w, h, 2);
	++*count;
}

static void dumpSpriteFrames(LvlObjectData *dat, const uint8_t *const *palettes, int palettesCount, const char *outDir, int *count) {
	for (int f = 0; f < dat->framesCount; ++f) {
		const uint8_t *p = dat->framesData;
		uint16_t w, h;
		const uint8_t *src = 0;
		if (dat->unk0 == 1) {
			p += f * 6;
			w = READ_LE_UINT16(p + 2);
			h = READ_LE_UINT16(p + 4);
			if (READ_LE_UINT16(p) > 8) {
				src = dat->framesData + READ_LE_UINT32(dat->framesOffsetsTable + f * sizeof(uint32_t));
			}
		} else {
			p += READ_LE_UINT32(dat->framesOffsetsTable + f * sizeof(uint32_t));
			w = READ_LE_UINT16(p + 2);
			h = READ_LE_UINT16(p + 4);
			if (READ_LE_UINT16(p) > 8) {
				src = p + 6;
			}
		}
		dumpSpriteImage(src, w, h, palettes, palettesCount, outDir, count);
	}
}

static int collectPalettes(const LvlBackgroundData *dat, const uint8_t **palettes) {
	int count = 0;
	for (int i = 0; i < 4; ++i) {
		if (dat->backgroundPaletteTable[i]) {
			palettes[count++] = dat->backgroundPaletteTable[i] + 2;
		}
	}
	return count;
}

void dumpSpritesPsx(Game *g, const char *outDir) {
	Resource *res = g->_res;
	int count = 0;
	char manifestPath[512];
	snprintf(manifestPath, sizeof(manifestPath), "%s/sprites.txt", outDir);
	_spritesManifest = fopen(manifestPath, "w");
	for (int level = 0; level < kLvl_test; ++level) {
		_spritesLevel = level;
		res->loadLevelData(level);
		const uint8_t *palettes[kMaxScreens * 4];
		int palettesCount = 0;
		for (unsigned int screen = 0; screen < res->_lvlHdr.screensCount; ++screen) {
			palettesCount += collectPalettes(&res->_resLvlScreenBackgroundDataTable[screen], palettes + palettesCount);
		}
		for (int i = 0; i < (int)kMaxSpriteTypes; ++i) {
			if (res->_resLvlSpriteDataPtrTable[i]) {
				_spritesType = i;
				dumpSpriteFrames(&res->_resLevelData0x2988Table[i], palettes, palettesCount, outDir, &count);
			}
		}
		_spritesType = -1;
		for (unsigned int screen = 0; screen < res->_lvlHdr.screensCount; ++screen) {
			const LvlBackgroundData *dat = &res->_resLvlScreenBackgroundDataTable[screen];
			const uint8_t *screenPalettes[4];
			const int screenPalettesCount = collectPalettes(dat, screenPalettes);
			if (screenPalettesCount == 0) {
				continue;
			}
			for (int i = 0; i < 8; ++i) {
				if (dat->backgroundLvlObjectDataTable[i]) {
					dumpSpriteFrames(dat->backgroundLvlObjectDataTable[i], screenPalettes, screenPalettesCount, outDir, &count);
				}
			}
			// static decor sprites (type 1 objects)
			for (int i = 0; i < 4; ++i) {
				const uint8_t *data = dat->backgroundSoundTable[i];
				if (data && READ_LE_UINT16(data + 4) > 8) {
					dumpSpriteImage(data + 10, READ_LE_UINT16(data + 6), READ_LE_UINT16(data + 8), screenPalettes, screenPalettesCount, outDir, &count);
				}
			}
		}
		res->unloadLvlData();
	}
	fclose(_spritesManifest);
	_spritesManifest = 0;
	fprintf(stdout, "%d sprite frames written to '%s'\n", count, outDir);
}

void dumpBackgroundsPsx(Game *g, const char *outDir) {
	Resource *res = g->_res;
	Video *video = g->_video;
	const bool isPsx = res->_isPsx;
	if (isPsx) {
		video->initPsx();
	}
	uint8_t *rgb = (uint8_t *)malloc(Video::W * Video::H * 3);
	uint8_t *indexed = (uint8_t *)malloc(Video::W * Video::H);
	char manifestPath[512];
	snprintf(manifestPath, sizeof(manifestPath), "%s/overlays.txt", outDir);
	FILE *manifest = fopen(manifestPath, "w");
	snprintf(manifestPath, sizeof(manifestPath), "%s/grid.txt", outDir);
	FILE *grid = fopen(manifestPath, "w");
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
				if (isPsx) {
					MdecOutput *mdec = &video->_mdec;
					mdec->x = mdec->y = 0;
					mdec->w = Video::W;
					mdec->h = Video::H;
					decodeMDEC(dat->backgroundBitmapTable[i] + 4, Video::W * Video::H * sizeof(uint16_t), 0, 0, Video::W, Video::H, mdec);
					yuvToRgb(mdec, Video::W, Video::H, rgb);
				} else {
					if (!dat->backgroundPaletteTable[i]) {
						continue;
					}
					decodeLZW(dat->backgroundBitmapTable[i] + 2, indexed);
					const uint8_t *pal = dat->backgroundPaletteTable[i] + 2;
					for (int j = 0; j < Video::W * Video::H; ++j) {
						memcpy(rgb + j * 3, pal + indexed[j] * 3, 3);
					}
				}
				char name[32];
				psxBackgroundName(name, sizeof(name), level, screen, i);
				char path[512];
				snprintf(path, sizeof(path), "%s/%s.png", outDir, name);
				savePNG(path, rgb, Video::W, Video::H);
				++count;
			}
		}
		for (unsigned int screen = 0; isPsx && screen < res->_lvlHdr.screensCount; ++screen) {
			dumpOverlaysPsx(res, video, level, screen, outDir, rgb, &overlaysCount, manifest);
		}
		for (unsigned int screen = 0; screen < res->_lvlHdr.screensCount; ++screen) {
			const uint8_t *n = res->_screensGrid[screen];
			fprintf(grid, "%d %d %d %d %d %d\n", level, screen, n[kPosTopScreen], n[kPosRightScreen], n[kPosBottomScreen], n[kPosLeftScreen]);
		}
		res->unloadLvlData();
	}
	free(rgb);
	free(indexed);
	fclose(manifest);
	fclose(grid);
	fprintf(stdout, "%d backgrounds and %d overlays written to '%s'\n", count, overlaysCount, outDir);
}

void dumpPafFrames(Game *g, const char *outDir, int step) {
	PafPlayer *paf = g->_paf;
	uint8_t *rgb = (uint8_t *)malloc(PafPlayer::kVideoWidth * PafPlayer::kVideoHeight * 3);
	int count = 0;
	for (int num = 0; num < PafPlayer::kMaxVideosCount && !paf->_skipCutscenes; ++num) {
		paf->preload(num);
		if (paf->_videoNum != num) {
			continue;
		}
		PafHeader *hdr = &paf->_pafHdr;
		paf->_file.seek(paf->_videoOffset + hdr->startOffset, SEEK_SET);
		for (int i = 0; i < 4; ++i) {
			memset(paf->_pageBuffers[i], 0, PafPlayer::kPageBufferSize);
		}
		memset(paf->_paletteBuffer, 0, sizeof(paf->_paletteBuffer));
		paf->_currentPageBuffer = 0;
		int currentFrameBlock = 0;
		uint32_t blocksCountForFrame = hdr->preloadFrameBlocksCount;
		for (int i = 0; i < (int)hdr->framesCount; ++i) {
			blocksCountForFrame += hdr->frameBlocksCountTable[i];
			while (blocksCountForFrame != 0) {
				paf->_file.read(paf->_bufferBlock, hdr->readBufferSize);
				const uint32_t dstOffset = hdr->frameBlocksOffsetTable[currentFrameBlock] & ~(1 << 31);
				if (!(hdr->frameBlocksOffsetTable[currentFrameBlock] & (1 << 31))) {
					memcpy(paf->_demuxVideoFrameBlocks + dstOffset, paf->_bufferBlock, hdr->readBufferSize);
				}
				++currentFrameBlock;
				--blocksCountForFrame;
			}
			paf->decodeVideoFrame(paf->_demuxVideoFrameBlocks + hdr->framesOffsetTable[i]);
			if (i % step == 0) {
				const uint8_t *page = paf->_pageBuffers[paf->_currentPageBuffer];
				for (int j = 0; j < PafPlayer::kVideoWidth * PafPlayer::kVideoHeight; ++j) {
					for (int k = 0; k < 3; ++k) {
						const uint8_t c = paf->_paletteBuffer[page[j] * 3 + k];
						rgb[j * 3 + k] = (c << 2) | (c >> 4);
					}
				}
				char path[512];
				snprintf(path, sizeof(path), "%s/paf%02d_%05d.png", outDir, num, i);
				savePNG(path, rgb, PafPlayer::kVideoWidth, PafPlayer::kVideoHeight);
				++count;
			}
			++paf->_currentPageBuffer;
			paf->_currentPageBuffer &= 3;
		}
		paf->unload();
	}
	free(rgb);
	fprintf(stdout, "%d video frames written to '%s'\n", count, outDir);
}

static void saveMdecImage(Video *video, const uint8_t *src, int size, int w, int h, const char *outDir, uint8_t *rgb, int *count) {
	char path[512];
	snprintf(path, sizeof(path), "%s/img_%08x.png", outDir, psxImageHash(src, size));
	if (size <= 0 || (w == Video::W && size < 1024) || fileExists(path)) {
		return;
	}
	MdecOutput *mdec = &video->_mdec;
	mdec->x = mdec->y = 0;
	mdec->w = w;
	mdec->h = h;
	decodeMDEC(src, size, 0, 0, w, h, mdec);
	yuvToRgb(mdec, w, h, rgb);
	savePNG(path, rgb, w, h);
	++*count;
}

static void saveBitmapsGroup(Video *video, const DatBitmapsGroup *group, int groupsCount, const uint8_t *data, const char *outDir, uint8_t *rgb, int *count) {
	for (int i = 0; i < groupsCount; ++i) {
		saveMdecImage(video, data + group[i].offset, group[i].palette - group[i].offset, group[i].w, group[i].h, outDir, rgb, count);
	}
}

static void saveMenuOverlays(Video *video, const DatSpritesGroup *group, const uint8_t *ptr, const char *outDir, uint8_t *rgb, uint8_t *crop, int *count) {
	ptr += group->firstFrameOffset;
	for (uint32_t i = 0; i < group->count; ++i) {
		const int framesCount = READ_LE_UINT32(ptr + 4);
		if (framesCount != 0 && (framesCount & 0x100) == 0) {
			MdecOutput *mdec = &video->_mdec;
			for (int p = 0; p < 3; ++p) {
				memset(mdec->planes[p].ptr, p == 0 ? 16 : 128, mdec->planes[p].pitch * (p == 0 ? Video::H : Video::H / 2));
			}
			video->_hdOverlaysCount = 0;
			video->decodeBackgroundOverlayPsx(ptr);
			yuvToRgb(mdec, Video::W, Video::H, rgb);
			for (int j = 0; j < video->_hdOverlaysCount; ++j) {
				const HdOverlay *o = &video->_hdOverlays[j];
				char path[512];
				snprintf(path, sizeof(path), "%s/%s.png", outDir, o->name);
				if (fileExists(path)) {
					continue;
				}
				for (int y = 0; y < o->cropH; ++y) {
					memcpy(crop + y * o->cropW * 3, rgb + ((o->cropY + y) * Video::W + o->cropX) * 3, o->cropW * 3);
				}
				savePNG(path, crop, o->cropW, o->cropH);
				++*count;
			}
		}
		ptr += READ_LE_UINT16(ptr + 2) + 2;
	}
}

void dumpImagesPsx(Game *g, const char *outDir) {
	Resource *res = g->_res;
	Video *video = g->_video;
	video->initPsx();
	uint8_t *rgb = (uint8_t *)malloc(Video::W * Video::H * 3);
	uint8_t *crop = (uint8_t *)malloc(Video::W * Video::H * 3);
	uint8_t *buf = (uint8_t *)malloc(Video::W * Video::H * 2);
	int count = 0;
	for (int num = 0; num < 46; ++num) {
		const int size = res->_datHdr.hintsImageSizeTable[num];
		if (size > 0 && size <= Video::W * Video::H && res->loadDatHintImage(num, buf, 0)) {
			saveMdecImage(video, buf, size, Video::W, Video::H, outDir, rgb, &count);
		}
	}
	res->loadDatMenuBuffers();
	Menu *m = new Menu(g, g->_paf, res, video);
	m->loadData();
	saveMdecImage(video, m->_titleBitmapData, m->_titleBitmapSize, Video::W, Video::H, outDir, rgb, &count);
	saveMdecImage(video, m->_playerBitmapData, m->_playerBitmapSize, Video::W, Video::H, outDir, rgb, &count);
	for (int i = 0; i < Menu::kOptionsCount; ++i) {
		if (m->_optionsBitmapData[i]) {
			saveMdecImage(video, m->_optionsBitmapData[i], m->_optionsBitmapSize[i], Video::W, Video::H, outDir, rgb, &count);
		}
	}
	saveBitmapsGroup(video, m->_cutscenesBitmaps, res->_datHdr.cutscenesCount, m->_cutscenesBitmapsData, outDir, rgb, &count);
	for (int i = 0; i < Menu::kCheckpointLevelsCount; ++i) {
		saveBitmapsGroup(video, m->_checkpointsBitmaps[i], res->_datHdr.levelCheckpointsCount[i], m->_checkpointsBitmapsData[i], outDir, rgb, &count);
	}
	saveBitmapsGroup(video, m->_levelsBitmaps, res->_datHdr.levelsCount, m->_levelsBitmapsData, outDir, rgb, &count);
	const int imagesCount = count;
	saveMenuOverlays(video, m->_titleSprites, (const uint8_t *)&m->_titleSprites[1], outDir, rgb, crop, &count);
	saveMenuOverlays(video, m->_playerSprites, (const uint8_t *)&m->_playerSprites[1], outDir, rgb, crop, &count);
	for (int i = 0; i < res->_datHdr.iconsCount; ++i) {
		saveMenuOverlays(video, &m->_iconsSprites[i], m->_iconsSpritesData, outDir, rgb, crop, &count);
	}
	for (int i = 0; i < m->_optionsButtonSpritesCount; ++i) {
		saveMenuOverlays(video, (const DatSpritesGroup *)(m->_optionsButtonSpritesData + i * 20 + 4), m->_optionsButtonSpritesData, outDir, rgb, crop, &count);
	}
	delete m;
	res->unloadDatMenuBuffers();
	free(rgb);
	free(crop);
	free(buf);
	fprintf(stdout, "%d menu images and %d menu overlays written to '%s'\n", imagesCount, count - imagesCount, outDir);
}
