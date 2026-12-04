/*
 * Heart of Darkness engine rewrite
 * Copyright (C) 2009-2011 Gregory Montoir (cyx@users.sourceforge.net)
 */

#include <SDL.h>
#include <SDL_image.h>
#include <unordered_map>
#include <vector>
#include <stdarg.h>
#include <math.h>
#include "scaler.h"
#include "system.h"
#include "util.h"

static const char *kIconBmp = "icon.bmp";

#ifdef __vita__
static bool axis[4]= { false, false, false, false };
#endif

static int _scalerMultiplier = 3;
static const Scaler *_scaler = &scaler_xbr;
static ScaleProc _scalerProc;

const Scaler scaler_linear = {
	"linear",
	2, 4,
	0,
	{ 0, 0, 0 }
};

const Scaler scaler_nearest = {
	"nearest",
	2, 4,
	0,
	{ 0, 0, 0 }
};

static const Scaler *_scalers[] = {
	&scaler_linear,
	&scaler_nearest,
	&scaler_xbr,
	0
};

struct KeyMapping {
	int keyCode;
	int mask;
};

struct System_SDL2 : System {
	enum {
		kJoystickCommitValue = 3200,
		kKeyMappingsSize = 20,
		kAudioHz = 22050
	};

	uint8_t *_offscreenLut;
	SDL_Window *_window;
	SDL_Renderer *_renderer;
	SDL_Texture *_texture;
	SDL_Texture *_backgroundTexture; // YUV (PSX)
	int _texW, _texH, _texScale;
	SDL_PixelFormat *_fmt;
	uint32_t _pal[256];
	int _screenW, _screenH;
	int _shakeDx, _shakeDy;
	SDL_Texture *_widescreenTexture;
	KeyMapping _keyMappings[kKeyMappingsSize];
	int _keyMappingsCount;
	AudioCallback _audioCb;
	uint8_t _gammaLut[256];
	SDL_GameController *_controller;
	SDL_Joystick *_joystick;
	char *_hdPath;
	struct {
		char name[32];
		SDL_Texture *texture;
	} _hdCache[512];
	int _hdCacheNext;
	SDL_Texture *_hdTexture;
	HdOverlay _hdOverlays[16];
	int _hdOverlaysCount;
	bool _hdWide;
	struct HdSpriteTexture {
		std::vector<uint8_t> pixels; // index1, index2, blend weight of index2, alpha
		int w, h;
		SDL_Texture *texture;
		uint32_t paletteVersion;
		uint32_t lastUse;
	};
	std::unordered_map<uint32_t, bool> _hdSpriteExists;
	char _hdBackgroundName[32];
	std::unordered_map<uint32_t, HdSpriteTexture> _hdSpriteTextures;
	std::vector<HdSprite> _hdSprites;
	SDL_Texture *_hdShadowTexture;
	bool _hdShadowVisible;
	uint32_t _paletteVersion;
	uint32_t _frameCounter;

	System_SDL2();
	virtual ~System_SDL2() {}
	virtual void init(const char *title, int w, int h, bool fullscreen, bool widescreen, bool yuv);
	virtual void destroy();
	virtual void setScaler(const char *name, int multiplier);
	virtual void setGamma(float gamma);
	virtual void setPalette(const uint8_t *pal, int n, int depth);
	virtual void clearPalette();
	virtual void copyRect(int x, int y, int w, int h, const uint8_t *buf, int pitch);
	virtual void copyYuv(int w, int h, const uint8_t *y, int ypitch, const uint8_t *u, int upitch, const uint8_t *v, int vpitch);
	virtual void setBackgroundHdPath(const char *path);
	virtual void setBackgroundHd(const char *name, const HdOverlay *overlays, int overlaysCount);
	SDL_Texture *loadHdTexture(const char *name);
	void drawBackground(const SDL_Rect *dst);
	virtual bool isHdEnabled();
	virtual bool hasHdSprite(uint32_t hash);
	virtual void setHdSprites(const HdSprite *sprites, int spritesCount);
	virtual void setHdShadow(const uint8_t *alpha);
	void drawHdShadow(const SDL_Rect *dst, int dx, int dy);
	virtual void setHdHighlight(int x, int y, int w, int h);
	void drawHdHighlight(const SDL_Rect *dst);
	SDL_Rect _hdHighlight;
	SDL_Texture *getHdSpriteTexture(uint32_t hash);
	void drawHdSprites(const SDL_Rect *dst, int dx, int dy);
	void drawHdBeam(const HdSprite *spr, int count, const SDL_Rect *dst, int dx, int dy);
	void clearHdSpriteTextures();
	virtual void fillRect(int x, int y, int w, int h, uint8_t color);
	virtual void copyRectWidescreen(int w, int h, const uint8_t *buf, const uint8_t *pal);
	virtual void shakeScreen(int dx, int dy);
	virtual void updateScreen(bool drawWidescreen);
	virtual void processEvents();
	virtual void sleep(int duration);
	virtual uint32_t getTimeStamp();

	virtual void startAudio(AudioCallback callback);
	virtual void stopAudio();
	virtual void lockAudio();
	virtual void unlockAudio();
	virtual AudioCallback setAudioCallback(AudioCallback callback);

	void addKeyMapping(int key, uint8_t mask);
	void setupDefaultKeyMappings();
	void updateKeys(PlayerInput *inp);
	void prepareScaledGfx(const char *caption, bool fullscreen, bool widescreen, bool yuv);
};

static System_SDL2 system_sdl2;
System *const g_system = &system_sdl2;

void System_printLog(FILE *fp, const char *s) {
	if (fp == stderr) {
		fprintf(stderr, "WARNING: %s\n", s);
	} else {
		fprintf(fp, "%s\n", s);
	}
}

void System_fatalError(const char *s) {
	fprintf(stderr, "ERROR: %s\n", s);
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Heart of Darkness", s, system_sdl2._window);
	exit(-1);
}

bool System_hasCommandLine() {
	return true;
}

System_SDL2::System_SDL2() :
	_offscreenLut(0),
	_window(0), _renderer(0), _texture(0), _backgroundTexture(0), _fmt(0), _widescreenTexture(0),
	_controller(0), _joystick(0) {
	for (int i = 0; i < 256; ++i) {
		_gammaLut[i] = i;
	}
}

void System_SDL2::init(const char *title, int w, int h, bool fullscreen, bool widescreen, bool yuv) {
	SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
	SDL_ShowCursor(SDL_DISABLE);
	setupDefaultKeyMappings();
	memset(&inp, 0, sizeof(inp));
	memset(&pad, 0, sizeof(pad));
	_screenW = w;
	_screenH = h;
	_shakeDx = _shakeDy = 0;
	memset(_pal, 0, sizeof(_pal));
	const int offscreenSize = w * h;
	_offscreenLut = (uint8_t *)malloc(offscreenSize);
	if (!_offscreenLut) {
		error("System_SDL2::init() Unable to allocate offscreen buffer");
	}
	memset(_offscreenLut, 0, offscreenSize);
	prepareScaledGfx(title, fullscreen, widescreen, yuv);

	SDL_GameControllerAddMappingsFromFile("gamecontrollerdb.txt");
	_joystick = 0;
	_controller = 0;
	const int count = SDL_NumJoysticks();
	if (count > 0) {
		for (int i = 0; i < count; ++i) {
			if (SDL_IsGameController(i)) {
				_controller = SDL_GameControllerOpen(i);
				if (_controller) {
					fprintf(stdout, "Using controller '%s'\n", SDL_GameControllerName(_controller));
					break;
				}
			}
			_joystick = SDL_JoystickOpen(i);
			if (_joystick) {
				fprintf(stdout, "Using joystick '%s'\n", SDL_JoystickName(_joystick));
				break;
			}
		}
	}
}

void System_SDL2::destroy() {
	free(_offscreenLut);
	_offscreenLut = 0;

	if (_fmt) {
		SDL_FreeFormat(_fmt);
		_fmt = 0;
	}
	if (_texture) {
		SDL_DestroyTexture(_texture);
		_texture = 0;
	}
	if (_widescreenTexture) {
		SDL_DestroyTexture(_widescreenTexture);
		_widescreenTexture = 0;
	}
	if (_backgroundTexture) {
		SDL_DestroyTexture(_backgroundTexture);
		_backgroundTexture = 0;
	}
	for (int i = 0; i < (int)ARRAYSIZE(_hdCache); ++i) {
		if (_hdCache[i].texture) {
			SDL_DestroyTexture(_hdCache[i].texture);
		}
		_hdCache[i].name[0] = 0;
		_hdCache[i].texture = 0;
	}
	_hdTexture = 0;
	clearHdSpriteTextures();
	if (_hdShadowTexture) {
		SDL_DestroyTexture(_hdShadowTexture);
		_hdShadowTexture = 0;
	}
	if (_renderer) {
		SDL_DestroyRenderer(_renderer);
		_renderer = 0;
	}
	if (_window) {
		SDL_DestroyWindow(_window);
		_window = 0;
	}

	if (_controller) {
		SDL_GameControllerClose(_controller);
		_controller = 0;
	}
	if (_joystick) {
		SDL_JoystickClose(_joystick);
		_joystick = 0;
	}
	SDL_Quit();
}

template<bool vertical>
static void blur(int radius, const uint32_t *src, int srcPitch, int w, int h, const SDL_PixelFormat *fmt, uint32_t *dst, int dstPitch) {

	const int count = 2 * radius + 1;

	const uint32_t rmask  = fmt->Rmask;
	const uint32_t rshift = fmt->Rshift;
	const uint32_t gmask  = fmt->Gmask;
	const uint32_t gshift = fmt->Gshift;
	const uint32_t bmask  = fmt->Bmask;
	const uint32_t bshift = fmt->Bshift;

	for (int j = 0; j < (vertical ? w : h); ++j) {

		uint32_t r = 0;
		uint32_t g = 0;
		uint32_t b = 0;

		uint32_t color;

		for (int i = -radius; i <= radius; ++i) {
			if (vertical) {
				color = src[MAX(i, 0) * srcPitch];
			} else {
				color = src[MAX(i, 0)];
			}
			r += (color & rmask) >> rshift;
			g += (color & gmask) >> gshift;
			b += (color & bmask) >> bshift;
		}
		color = ((r / count) << rshift) | ((g / count) << gshift) | ((b / count) << bshift);
		dst[0] = color;

		for (int i = 1; i < (vertical ? h : w); ++i) {
			if (vertical) {
				color = src[MIN(i + radius, h - 1) * srcPitch];
			} else {
				color = src[MIN(i + radius, w - 1)];
			}
			r += (color & rmask) >> rshift;
			g += (color & gmask) >> gshift;
			b += (color & bmask) >> bshift;

			if (vertical) {
				color = src[MAX(i - radius - 1, 0) * srcPitch];
			} else {
				color = src[MAX(i - radius - 1, 0)];
			}
			r -= (color & rmask) >> rshift;
			g -= (color & gmask) >> gshift;
			b -= (color & bmask) >> bshift;

			color = ((r / count) << rshift) | ((g / count) << gshift) | ((b / count) << bshift);
			if (vertical) {
				dst[i * srcPitch] = color;
			} else {
				dst[i] = color;
			}
		}

		src += vertical ? 1 : srcPitch;
		dst += vertical ? 1 : dstPitch;
	}
}

void System_SDL2::copyRectWidescreen(int w, int h, const uint8_t *buf, const uint8_t *pal) {
	if (!_widescreenTexture) {
		return;
	}
	if (_backgroundTexture) {
		return;
	}

	assert(w == _screenW && h == _screenH);
	void *ptr = 0;
	int pitch = 0;
	if (SDL_LockTexture(_widescreenTexture, 0, &ptr, &pitch) == 0) {
		assert((pitch & 3) == 0);

		uint32_t *src = (uint32_t *)malloc(w * h * sizeof(uint32_t));
		uint32_t *tmp = (uint32_t *)malloc(w * h * sizeof(uint32_t));
		uint32_t *dst = (uint32_t *)ptr;

		if (src && tmp) {
			for (int i = 0; i < w * h; ++i) {
				const uint8_t color = buf[i];
				src[i] = SDL_MapRGB(_fmt, _gammaLut[pal[color * 3]], _gammaLut[pal[color * 3 + 1]], _gammaLut[pal[color * 3 + 2]]);
			}
			static const int radius = 8;
			// horizontal pass
			blur<false>(radius, src, w, w, h, _fmt, tmp, w);
			// vertical pass
			blur<true>(radius, tmp, w, w, h, _fmt, dst, pitch / sizeof(uint32_t));
		}

		free(src);
		free(tmp);

		SDL_UnlockTexture(_widescreenTexture);
	}
}

void System_SDL2::setScaler(const char *name, int multiplier) {
	if (multiplier > 0) {
		_scalerMultiplier = multiplier;
	}
	if (name) {
		const Scaler *scaler = 0;
		for (int i = 0; _scalers[i]; ++i) {
			if (strcmp(name, _scalers[i]->name) == 0) {
				scaler = _scalers[i];
				break;
			}
		}
		if (!scaler) {
			warning("Unknown scaler '%s', using default '%s'", name, _scaler->name);
		} else {
			_scaler = scaler;
		}
	}
}

void System_SDL2::setGamma(float gamma) {
	for (int i = 0; i < 256; ++i) {
		_gammaLut[i] = (uint8_t)round(pow(i / 255., 1. / gamma) * 255);
	}
}

void System_SDL2::setPalette(const uint8_t *pal, int n, int depth) {
	assert(n <= 256);
	assert(depth <= 8);
	const int shift = 8 - depth;
	for (int i = 0; i < n; ++i) {
		int r = pal[i * 3 + 0];
		int g = pal[i * 3 + 1];
		int b = pal[i * 3 + 2];
		if (shift != 0) {
			r = (r << shift) | (r >> (depth - shift));
			g = (g << shift) | (g >> (depth - shift));
			b = (b << shift) | (b >> (depth - shift));
		}
		r = _gammaLut[r];
		g = _gammaLut[g];
		b = _gammaLut[b];
		_pal[i] = SDL_MapRGB(_fmt, r, g, b);
	}
	if (_backgroundTexture) {
		_pal[0] = 0;
	}
	if (_scaler->palette) {
		_scaler->palette(_pal);
	}
	++_paletteVersion;
}

void System_SDL2::clearPalette() {
	memset(_pal, 0, sizeof(_pal));
}

void System_SDL2::copyRect(int x, int y, int w, int h, const uint8_t *buf, int pitch) {
	assert(x >= 0 && x + w <= _screenW && y >= 0 && y + h <= _screenH);
	if (w == pitch && w == _screenW) {
		memcpy(_offscreenLut + y * _screenW + x, buf, w * h);
	} else {
		for (int i = 0; i < h; ++i) {
			memcpy(_offscreenLut + y * _screenW + x, buf, w);
			buf += pitch;
			++y;
		}
	}
}

void System_SDL2::copyYuv(int w, int h, const uint8_t *y, int ypitch, const uint8_t *u, int upitch, const uint8_t *v, int vpitch) {
	if (_backgroundTexture) {
		SDL_UpdateYUVTexture(_backgroundTexture, 0, y, ypitch, u, upitch, v, vpitch);
		if (_widescreenTexture) {
			SDL_SetRenderTarget(_renderer, _widescreenTexture);
			SDL_RenderCopy(_renderer, _backgroundTexture, 0, 0);
			SDL_SetRenderTarget(_renderer, 0);
		}
	}
}

void System_SDL2::setBackgroundHdPath(const char *path) {
	free(_hdPath);
	_hdPath = strdup(path);
}

SDL_Texture *System_SDL2::loadHdTexture(const char *name) {
	for (int i = 0; i < (int)ARRAYSIZE(_hdCache); ++i) {
		if (strcmp(_hdCache[i].name, name) == 0) {
			return _hdCache[i].texture;
		}
	}
	if (_hdTexture && _hdCache[_hdCacheNext].texture == _hdTexture) {
		_hdCacheNext = (_hdCacheNext + 1) % (int)ARRAYSIZE(_hdCache);
	}
	const int i = _hdCacheNext;
	_hdCacheNext = (_hdCacheNext + 1) % (int)ARRAYSIZE(_hdCache);
	if (_hdCache[i].texture) {
		SDL_DestroyTexture(_hdCache[i].texture);
		_hdCache[i].texture = 0;
	}
	snprintf(_hdCache[i].name, sizeof(_hdCache[i].name), "%s", name);
	char path[512];
	snprintf(path, sizeof(path), "%s/%s.png", _hdPath, name);
	SDL_Surface *surface = IMG_Load(path);
	if (surface) {
		_hdCache[i].texture = SDL_CreateTextureFromSurface(_renderer, surface);
		if (_hdCache[i].texture) {
			SDL_SetTextureScaleMode(_hdCache[i].texture, SDL_ScaleModeLinear);
		}
		SDL_FreeSurface(surface);
	} else {
		warning("Unable to load HD texture '%s'", path);
	}
	return _hdCache[i].texture;
}

void System_SDL2::setBackgroundHd(const char *name, const HdOverlay *overlays, int overlaysCount) {
	_hdTexture = 0;
	if (!_hdPath || !name || !_renderer) {
		return;
	}
	_hdTexture = loadHdTexture(name);
	snprintf(_hdBackgroundName, sizeof(_hdBackgroundName), "%s", name);
	_hdOverlaysCount = overlaysCount;
	memcpy(_hdOverlays, overlays, overlaysCount * sizeof(HdOverlay));
}

void System_SDL2::drawBackground(const SDL_Rect *dst) {
	_hdWide = false;
	if (!_hdTexture) {
		if (_backgroundTexture) {
			SDL_RenderCopy(_renderer, _backgroundTexture, 0, dst);
		}
		return;
	}
	SDL_Rect full;
	if (!dst) {
		full.x = full.y = 0;
		SDL_RenderGetLogicalSize(_renderer, &full.w, &full.h);
		dst = &full;
	}
	int bw, bh;
	SDL_QueryTexture(_hdTexture, 0, 0, &bw, &bh);
	const int cw = bh * _screenW / _screenH;
	_hdWide = bw > cw && _widescreenTexture;
	if (bw > cw) {
		SDL_Rect s = { (bw - cw) / 2, 0, cw, bh };
		if (_widescreenTexture) {
			s.x = 0;
			s.w = bw;
			SDL_Rect d = { dst->x - (bw - cw) / 2 * dst->w / cw, dst->y, bw * dst->w / cw, dst->h };
			SDL_RenderCopy(_renderer, _hdTexture, &s, &d);
		} else {
			SDL_RenderCopy(_renderer, _hdTexture, &s, dst);
		}
	} else {
		SDL_RenderCopy(_renderer, _hdTexture, 0, dst);
	}
	for (int i = 0; i < _hdOverlaysCount; ++i) {
		const HdOverlay *o = &_hdOverlays[i];
		SDL_Rect d;
		d.x = dst->x + o->x * dst->w / _screenW;
		d.y = dst->y + o->y * dst->h / _screenH;
		d.w = dst->x + (o->x + o->w) * dst->w / _screenW - d.x;
		d.h = dst->y + (o->y + o->h) * dst->h / _screenH - d.y;
		SDL_Texture *t = loadHdTexture(o->name);
		int tw, th;
		if (t && SDL_QueryTexture(t, 0, 0, &tw, &th) == 0) {
			SDL_Rect s;
			s.x = (o->x - o->cropX) * tw / o->cropW;
			s.y = (o->y - o->cropY) * th / o->cropH;
			s.w = o->w * tw / o->cropW;
			s.h = o->h * th / o->cropH;
			SDL_RenderCopy(_renderer, t, &s, &d);
		} else {
			SDL_Rect s = { o->x, o->y, o->w, o->h };
			SDL_RenderCopy(_renderer, _backgroundTexture, &s, &d);
		}
	}
}

bool System_SDL2::isHdEnabled() {
	return _hdPath != 0;
}

bool System_SDL2::hasHdSprite(uint32_t hash) {
	std::unordered_map<uint32_t, bool>::iterator it = _hdSpriteExists.find(hash);
	if (it != _hdSpriteExists.end()) {
		return it->second;
	}
	char path[512];
	snprintf(path, sizeof(path), "%s/sprrgb_%08x.png", _hdPath, hash);
	FILE *fp = fopen(path, "rb");
	if (!fp) {
		snprintf(path, sizeof(path), "%s/sprhd_%08x.png", _hdPath, hash);
		fp = fopen(path, "rb");
	}
	if (fp) {
		fclose(fp);
	}
	_hdSpriteExists[hash] = (fp != 0);
	return fp != 0;
}

void System_SDL2::setHdSprites(const HdSprite *sprites, int spritesCount) {
	_hdSprites.assign(sprites, sprites + spritesCount);
}

void System_SDL2::setHdShadow(const uint8_t *alpha) {
	_hdShadowVisible = false;
	if (!alpha || !_renderer) {
		return;
	}
	if (!_hdShadowTexture) {
		_hdShadowTexture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING, _screenW, _screenH);
		if (!_hdShadowTexture) {
			return;
		}
		SDL_SetTextureBlendMode(_hdShadowTexture, SDL_BLENDMODE_BLEND);
		SDL_SetTextureScaleMode(_hdShadowTexture, SDL_ScaleModeLinear);
	}
	void *ptr;
	int pitch;
	if (SDL_LockTexture(_hdShadowTexture, 0, &ptr, &pitch) == 0) {
		for (int y = 0; y < _screenH; ++y) {
			uint32_t *dst = (uint32_t *)((uint8_t *)ptr + y * pitch);
			for (int x = 0; x < _screenW; ++x) {
				dst[x] = alpha[y * _screenW + x];
			}
		}
		SDL_UnlockTexture(_hdShadowTexture);
		_hdShadowVisible = true;
	}
}

void System_SDL2::drawHdShadow(const SDL_Rect *dst, int dx, int dy) {
	if (!_hdShadowVisible) {
		return;
	}
	SDL_Rect full;
	if (!dst) {
		full.x = full.y = 0;
		SDL_RenderGetLogicalSize(_renderer, &full.w, &full.h);
		dst = &full;
	}
	SDL_Rect d = { dst->x + dx * dst->w / _screenW, dst->y + dy * dst->h / _screenH, dst->w, dst->h };
	SDL_RenderCopy(_renderer, _hdShadowTexture, 0, &d);
}

void System_SDL2::setHdHighlight(int x, int y, int w, int h) {
	_hdHighlight.x = x;
	_hdHighlight.y = y;
	_hdHighlight.w = w;
	_hdHighlight.h = h;
}

static SDL_Vertex makeVertex(float x, float y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
	SDL_Vertex v;
	v.position.x = x;
	v.position.y = y;
	v.color.r = r;
	v.color.g = g;
	v.color.b = b;
	v.color.a = a;
	v.tex_coord.x = v.tex_coord.y = 0;
	return v;
}

static float segmentDistance(float px, float py, float ax, float ay, float bx, float by) {
	const float dx = bx - ax, dy = by - ay;
	float t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
	t = t < 0 ? 0 : (t > 1 ? 1 : t);
	const float ex = px - ax - t * dx, ey = py - ay - t * dy;
	return sqrtf(ex * ex + ey * ey);
}

static float triangleDistance(float px, float py, const float *t) {
	float d = segmentDistance(px, py, t[0], t[1], t[2], t[3]);
	d = MIN(d, segmentDistance(px, py, t[2], t[3], t[4], t[5]));
	d = MIN(d, segmentDistance(px, py, t[4], t[5], t[0], t[1]));
	bool inside = true;
	for (int i = 0; i < 3; ++i) {
		const float *a = t + i * 2, *b = t + ((i + 1) % 3) * 2;
		if ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]) < 0) {
			inside = false;
		}
	}
	return inside ? -d : d;
}

static float roundedRectDistance(float px, float py, float cx, float cy, float hw, float hh, float r) {
	const float qx = fabsf(px - cx) - hw + r, qy = fabsf(py - cy) - hh + r;
	const float ox = MAX(qx, 0.f), oy = MAX(qy, 0.f);
	return sqrtf(ox * ox + oy * oy) + MIN(MAX(qx, qy), 0.f) - r;
}

template <typename F>
static void addSoftGrid(std::vector<SDL_Vertex> &v, float x0, float y0, float x1, float y1, float step, F shade) {
	const int nx = MAX(1, (int)((x1 - x0) / step)), ny = MAX(1, (int)((y1 - y0) / step));
	std::vector<SDL_Vertex> g((nx + 1) * (ny + 1));
	for (int j = 0; j <= ny; ++j) {
		for (int i = 0; i <= nx; ++i) {
			SDL_Vertex &q = g[j * (nx + 1) + i];
			q.position.x = x0 + (x1 - x0) * i / nx;
			q.position.y = y0 + (y1 - y0) * j / ny;
			q.color = shade(q.position.x, q.position.y);
			q.tex_coord.x = q.tex_coord.y = 0;
		}
	}
	for (int j = 0; j < ny; ++j) {
		for (int i = 0; i < nx; ++i) {
			const SDL_Vertex *a = &g[j * (nx + 1) + i], *b = a + 1, *c = a + nx + 1, *d = c + 1;
			v.push_back(*a); v.push_back(*b); v.push_back(*c);
			v.push_back(*b); v.push_back(*d); v.push_back(*c);
		}
	}
}

void System_SDL2::drawHdHighlight(const SDL_Rect *dst) {
	if (_hdHighlight.w <= 0) {
		return;
	}
	SDL_Rect full;
	if (!dst) {
		full.x = full.y = 0;
		SDL_RenderGetLogicalSize(_renderer, &full.w, &full.h);
		dst = &full;
	}
	const float u = dst->w / (float)_screenW;
	const float x0 = dst->x + _hdHighlight.x * u, x1 = x0 + _hdHighlight.w * u;
	const float y0 = dst->y + _hdHighlight.y * dst->h / (float)_screenH, y1 = y0 + _hdHighlight.h * dst->h / (float)_screenH;
	const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, feather = 7 * u;
	std::vector<SDL_Vertex> v;
	addSoftGrid(v, x0 - feather, y0 - feather, x1 + feather, y1 + feather, 2 * u, [&](float px, float py) {
		const float d = roundedRectDistance(px, py, cx, cy, (x1 - x0) / 2 - 2 * u, (y1 - y0) / 2 - 4 * u, 4 * u);
		const float k = d <= 0 ? 1.f : expf(-(d * d) / (2 * (2.5f * u) * (2.5f * u)));
		SDL_Color c = { 45, 80, 170, (uint8_t)(k * 150) };
		return c;
	});
	SDL_SetRenderDrawBlendMode(_renderer, SDL_BLENDMODE_ADD);
	SDL_RenderGeometry(_renderer, 0, v.data(), v.size(), 0, 0);
	const float ax = x0 - 12 * u;
	const float tri[6] = { ax, cy - 5 * u, ax + 8 * u, cy, ax, cy + 5 * u };
	v.clear();
	addSoftGrid(v, ax - 5 * u, cy - 10 * u, ax + 13 * u, cy + 10 * u, .5f * u, [&](float px, float py) {
		const float d = triangleDistance(px, py, tri) / u;
		SDL_Color c;
		if (d < -1.2f) {
			const float k = MIN(1.f, (-1.2f - d) / .5f);
			c.r = (uint8_t)(70 + k * 180); c.g = (uint8_t)(120 + k * 130); c.b = 255; c.a = 255;
		} else {
			c.r = 70; c.g = 120; c.b = 255;
			c.a = (uint8_t)(d < 0 ? 255 : 255 * expf(-d * d / 2.f) * .85f);
		}
		return c;
	});
	SDL_SetRenderDrawBlendMode(_renderer, SDL_BLENDMODE_BLEND);
	SDL_RenderGeometry(_renderer, 0, v.data(), v.size(), 0, 0);
}

void System_SDL2::clearHdSpriteTextures() {
	for (std::unordered_map<uint32_t, HdSpriteTexture>::iterator it = _hdSpriteTextures.begin(); it != _hdSpriteTextures.end(); ++it) {
		if (it->second.texture) {
			SDL_DestroyTexture(it->second.texture);
		}
	}
	_hdSpriteTextures.clear();
}

SDL_Texture *System_SDL2::getHdSpriteTexture(uint32_t hash) {
	// a sprite cut from the background may have one version per background state
	if (_hdTexture && _hdBackgroundName[0]) {
		uint32_t key = hash;
		for (const char *p = _hdBackgroundName; *p; ++p) {
			key = (key ^ (uint8_t)*p) * 16777619u;
		}
		std::unordered_map<uint32_t, HdSpriteTexture>::iterator v = _hdSpriteTextures.find(key);
		if (v == _hdSpriteTextures.end()) {
			HdSpriteTexture t;
			t.w = t.h = 0;
			t.paletteVersion = 0;
			char path[512];
			snprintf(path, sizeof(path), "%s/sprrgb_%08x_%s.png", _hdPath, hash, _hdBackgroundName);
			FILE *fp = fopen(path, "rb");
			t.texture = 0;
			if (fp) {
				fclose(fp);
				SDL_Surface *surface = IMG_Load(path);
				if (surface) {
					t.texture = SDL_CreateTextureFromSurface(_renderer, surface);
					SDL_FreeSurface(surface);
					if (t.texture) {
						SDL_SetTextureBlendMode(t.texture, SDL_BLENDMODE_BLEND);
						SDL_SetTextureScaleMode(t.texture, SDL_ScaleModeLinear);
					}
				}
			}
			v = _hdSpriteTextures.insert(std::make_pair(key, t)).first;
		}
		v->second.lastUse = _frameCounter;
		if (v->second.texture) {
			return v->second.texture;
		}
	}
	std::unordered_map<uint32_t, HdSpriteTexture>::iterator it = _hdSpriteTextures.find(hash);
	if (it == _hdSpriteTextures.end()) {
		if (_hdSpriteTextures.size() >= 512) {
			for (std::unordered_map<uint32_t, HdSpriteTexture>::iterator e = _hdSpriteTextures.begin(); e != _hdSpriteTextures.end();) {
				if (_frameCounter - e->second.lastUse > 120) {
					if (e->second.texture) {
						SDL_DestroyTexture(e->second.texture);
					}
					e = _hdSpriteTextures.erase(e);
				} else {
					++e;
				}
			}
		}
		HdSpriteTexture t;
		t.w = t.h = 0;
		t.texture = 0;
		t.paletteVersion = _paletteVersion - 1;
		char path[512];
		snprintf(path, sizeof(path), "%s/sprrgb_%08x.png", _hdPath, hash);
		SDL_Surface *surface = IMG_Load(path);
		if (surface) {
			// cut from the HD background: drawn as is, not recolored
			t.texture = SDL_CreateTextureFromSurface(_renderer, surface);
			SDL_FreeSurface(surface);
			if (t.texture) {
				SDL_SetTextureBlendMode(t.texture, SDL_BLENDMODE_BLEND);
				SDL_SetTextureScaleMode(t.texture, SDL_ScaleModeLinear);
			}
			surface = 0;
		} else {
			snprintf(path, sizeof(path), "%s/sprhd_%08x.png", _hdPath, hash);
			surface = IMG_Load(path);
		}
		if (surface) {
			SDL_Surface *rgba = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_RGBA32, 0);
			SDL_FreeSurface(surface);
			if (rgba) {
				t.w = rgba->w;
				t.h = rgba->h;
				t.pixels.resize(t.w * t.h * 4);
				for (int y = 0; y < t.h; ++y) {
					memcpy(&t.pixels[y * t.w * 4], (const uint8_t *)rgba->pixels + y * rgba->pitch, t.w * 4);
				}
				SDL_FreeSurface(rgba);
				t.texture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING, t.w, t.h);
				SDL_SetTextureBlendMode(t.texture, SDL_BLENDMODE_BLEND);
				SDL_SetTextureScaleMode(t.texture, SDL_ScaleModeLinear);
			}
		} else if (!t.texture) {
			warning("Unable to load HD sprite '%s'", path);
		}
		it = _hdSpriteTextures.insert(std::make_pair(hash, t)).first;
	}
	HdSpriteTexture &t = it->second;
	t.lastUse = _frameCounter;
	if (t.texture && !t.pixels.empty() && t.paletteVersion != _paletteVersion) {
		void *ptr;
		int pitch;
		if (SDL_LockTexture(t.texture, 0, &ptr, &pitch) == 0) {
			for (int y = 0; y < t.h; ++y) {
				uint32_t *dst = (uint32_t *)((uint8_t *)ptr + y * pitch);
				const uint8_t *p = &t.pixels[y * t.w * 4];
				for (int x = 0; x < t.w; ++x, p += 4) {
					const uint32_t c1 = _pal[p[0]];
					const uint32_t c2 = _pal[p[1]];
					const int w2 = p[2], w1 = 255 - w2;
					uint32_t c = p[3];
					for (int shift = 8; shift < 32; shift += 8) {
						c |= ((((c1 >> shift) & 255) * w1 + ((c2 >> shift) & 255) * w2 + 127) / 255) << shift;
					}
					dst[x] = c;
				}
			}
			SDL_UnlockTexture(t.texture);
			t.paletteVersion = _paletteVersion;
		}
	}
	return t.texture;
}

void System_SDL2::drawHdSprites(const SDL_Rect *dst, int dx, int dy) {
	if (_hdSprites.empty()) {
		return;
	}
	SDL_Rect full;
	if (!dst) {
		full.x = full.y = 0;
		SDL_RenderGetLogicalSize(_renderer, &full.w, &full.h);
		dst = &full;
	}
	SDL_RenderSetClipRect(_renderer, _hdWide ? 0 : dst);
	for (size_t i = 0; i < _hdSprites.size(); ++i) {
		const HdSprite *spr = &_hdSprites[i];
		if (spr->flags & kHdSpriteBeam) {
			size_t count = 1;
			while (i + count < _hdSprites.size() && (_hdSprites[i + count].flags & kHdSpriteBeam)) {
				++count;
			}
			drawHdBeam(spr, count, dst, dx, dy);
			i += count - 1;
			continue;
		}
		SDL_Texture *t = getHdSpriteTexture(spr->hash);
		if (!t) {
			continue;
		}
		SDL_Rect d;
		d.x = dst->x + (spr->x + dx) * dst->w / _screenW;
		d.y = dst->y + (spr->y + dy) * dst->h / _screenH;
		d.w = dst->x + (spr->x + dx + spr->w) * dst->w / _screenW - d.x;
		d.h = dst->y + (spr->y + dy + spr->h) * dst->h / _screenH - d.y;
		int flip = SDL_FLIP_NONE;
		if (spr->flags & 1) {
			flip |= SDL_FLIP_HORIZONTAL;
		}
		if (spr->flags & 2) {
			flip |= SDL_FLIP_VERTICAL;
		}
		SDL_RenderCopyEx(_renderer, t, 0, &d, 0, 0, (SDL_RendererFlip)flip);
	}
	SDL_RenderSetClipRect(_renderer, 0);
}

static void addBeamBand(std::vector<SDL_Vertex> &v, float x1, float y1, float x2, float y2, float inner, float outer, uint32_t rgb, uint8_t alpha) {
	float ux = x2 - x1, uy = y2 - y1;
	const float len = sqrtf(ux * ux + uy * uy);
	if (len < 0.001f) {
		return;
	}
	ux /= len;
	uy /= len;
	x1 -= ux * inner;
	y1 -= uy * inner;
	x2 += ux * inner;
	y2 += uy * inner;
	const float nx = -uy, ny = ux;
	const float offsets[4] = { -outer, -inner, inner, outer };
	const uint8_t alphas[4] = { 0, alpha, alpha, 0 };
	SDL_Vertex p[2][4];
	for (int i = 0; i < 4; ++i) {
		for (int e = 0; e < 2; ++e) {
			SDL_Vertex &q = p[e][i];
			q.position.x = (e ? x2 : x1) + nx * offsets[i];
			q.position.y = (e ? y2 : y1) + ny * offsets[i];
			q.color.r = rgb >> 16;
			q.color.g = rgb >> 8;
			q.color.b = rgb;
			q.color.a = alphas[i];
			q.tex_coord.x = q.tex_coord.y = 0;
		}
	}
	for (int i = 0; i < 3; ++i) {
		v.push_back(p[0][i]); v.push_back(p[1][i]); v.push_back(p[0][i + 1]);
		v.push_back(p[0][i + 1]); v.push_back(p[1][i]); v.push_back(p[1][i + 1]);
	}
}

void System_SDL2::drawHdBeam(const HdSprite *spr, int count, const SDL_Rect *dst, int dx, int dy) {
	static const struct {
		float inner, outer;
		int color;
		uint8_t alpha;
	} layers[] = {
		{ .5f, 3.f, 1, 80 },
		{ 1.f, 1.7f, 1, 255 },
		{ .3f, .8f, 0, 255 }
	};
	const float sx = dst->w / (float)_screenW, sy = dst->h / (float)_screenH;
	std::vector<SDL_Vertex> v;
	for (size_t l = 0; l < ARRAYSIZE(layers); ++l) {
		for (int i = 0; i < count; ++i) {
			const HdSprite *s = &spr[i];
			const float x1 = dst->x + (s->x + dx + .5f) * sx, y1 = dst->y + (s->y + dy + .5f) * sy;
			const float x2 = dst->x + (s->w + dx + .5f) * sx, y2 = dst->y + (s->h + dy + .5f) * sy;
			addBeamBand(v, x1, y1, x2, y2, layers[l].inner * sx, layers[l].outer * sx, s->color[layers[l].color], layers[l].alpha);
		}
	}
	SDL_SetRenderDrawBlendMode(_renderer, SDL_BLENDMODE_BLEND);
	SDL_RenderGeometry(_renderer, 0, v.data(), v.size(), 0, 0);
}

void System_SDL2::fillRect(int x, int y, int w, int h, uint8_t color) {
	assert(x >= 0 && x + w <= _screenW && y >= 0 && y + h <= _screenH);
	if (w == _screenW) {
		memset(_offscreenLut + y * _screenW + x, color, w * h);
	} else {
		for (int i = 0; i < h; ++i) {
			memset(_offscreenLut + y * _screenW + x, color, w);
			++y;
		}
	}
}

void System_SDL2::shakeScreen(int dx, int dy) {
	_shakeDx = dx;
	_shakeDy = dy;
}

static void clearScreen(uint32_t *dst, int dstPitch, int x, int y, int w, int h, int scale) {
	uint32_t *p = dst + (y * dstPitch + x) * scale;
	for (int j = 0; j < h * scale; ++j) {
		memset(p, 0, w * sizeof(uint32_t) * scale);
		p += dstPitch;
	}
}

void System_SDL2::updateScreen(bool drawWidescreen) {
	void *texturePtr = 0;
	int texturePitch = 0;
	if (SDL_LockTexture(_texture, 0, &texturePtr, &texturePitch) != 0) {
		return;
	}
	int w = _screenW;
	int h = _screenH;
	const uint8_t *src = _offscreenLut;
	uint32_t *dst = (uint32_t *)texturePtr;
	assert((texturePitch & 3) == 0);
	const int dstPitch = texturePitch / sizeof(uint32_t);
	const int srcPitch = _screenW;
	if (!_widescreenTexture) {
		if (_shakeDy > 0) {
			clearScreen(dst, dstPitch, 0, 0, w, _shakeDy, _texScale);
			h -= _shakeDy;
			dst += _shakeDy * dstPitch * _texScale;
		} else if (_shakeDy < 0) {
			h += _shakeDy;
			clearScreen(dst, dstPitch, 0, h, w, -_shakeDy, _texScale);
			src -= _shakeDy * srcPitch;
		}
		if (_shakeDx > 0) {
			clearScreen(dst, dstPitch, 0, 0, _shakeDx, h, _texScale);
			w -= _shakeDx;
			dst += _shakeDx * _texScale;
		} else if (_shakeDx < 0) {
			w += _shakeDx;
			clearScreen(dst, dstPitch, w, 0, -_shakeDx, h, _texScale);
			src -= _shakeDx;
		}
	}
	if (!_scalerProc) {
		for (int i = 0; i < w * h; ++i) {
			dst[i] = _pal[src[i]];
		}
	} else {
		_scalerProc(dst, dstPitch, src, srcPitch, w, h, _pal);
	}
	SDL_UnlockTexture(_texture);

	SDL_RenderClear(_renderer);

	if (_widescreenTexture) {
		if (drawWidescreen) {
			SDL_RenderCopy(_renderer, _widescreenTexture, 0, 0);
		}
		SDL_Rect r;
		r.x = _shakeDx * _scalerMultiplier;
		r.y = _shakeDy * _scalerMultiplier;
		SDL_RenderGetLogicalSize(_renderer, &r.w, &r.h);
		const int w = _screenW * _scalerMultiplier;
		const int h = _screenH * _scalerMultiplier;
		r.x += (r.w - w) / 2;
		r.w = w;
		r.y += (r.h - h) / 2;
		r.h = h;
		drawBackground(&r);
		if (drawWidescreen) {
			drawHdSprites(&r, 0, 0);
			drawHdShadow(&r, 0, 0);
		}
		SDL_RenderCopy(_renderer, _texture, 0, &r);
		drawHdHighlight(&r);
	} else {
		drawBackground(0);
		if (drawWidescreen) {
			drawHdSprites(0, _shakeDx, _shakeDy);
			drawHdShadow(0, _shakeDx, _shakeDy);
		}
		SDL_RenderCopy(_renderer, _texture, 0, 0);
		drawHdHighlight(0);
	}
	SDL_RenderPresent(_renderer);
	++_frameCounter;
	_shakeDx = _shakeDy = 0;
}

void System_SDL2::processEvents() {
	SDL_Event ev;
	pad.prevMask = pad.mask;
	while (SDL_PollEvent(&ev)) {
		switch (ev.type) {
		case SDL_KEYUP:
			if (ev.key.keysym.sym == SDLK_s) {
				inp.screenshot = true;
			}
			break;
		case SDL_JOYDEVICEADDED:
			if (!_joystick) {
				_joystick = SDL_JoystickOpen(ev.jdevice.which);
				if (_joystick) {
					fprintf(stdout, "Using joystick '%s'\n", SDL_JoystickName(_joystick));
				}
			}
			break;
		case SDL_JOYDEVICEREMOVED:
			if (_joystick == SDL_JoystickFromInstanceID(ev.jdevice.which)) {
				fprintf(stdout, "Removed joystick '%s'\n", SDL_JoystickName(_joystick));
				SDL_JoystickClose(_joystick);
				_joystick = 0;
			}
			break;
		case SDL_JOYHATMOTION:
			if (_joystick) {
				pad.mask &= ~(SYS_INP_UP | SYS_INP_DOWN | SYS_INP_LEFT | SYS_INP_RIGHT);
				if (ev.jhat.value & SDL_HAT_UP) {
					pad.mask |= SYS_INP_UP;
				}
				if (ev.jhat.value & SDL_HAT_DOWN) {
					pad.mask |= SYS_INP_DOWN;
				}
				if (ev.jhat.value & SDL_HAT_LEFT) {
					pad.mask |= SYS_INP_LEFT;
				}
				if (ev.jhat.value & SDL_HAT_RIGHT) {
					pad.mask |= SYS_INP_RIGHT;
				}
			}
			break;
		case SDL_JOYAXISMOTION:
			if (_joystick) {
				switch (ev.jaxis.axis) {
				case 0:
					pad.mask &= ~(SYS_INP_RIGHT | SYS_INP_LEFT);
					if (ev.jaxis.value > kJoystickCommitValue) {
						pad.mask |= SYS_INP_RIGHT;
					} else if (ev.jaxis.value < -kJoystickCommitValue) {
						pad.mask |= SYS_INP_LEFT;
					}
					break;
				case 1:
					pad.mask &= ~(SYS_INP_UP | SYS_INP_DOWN);
					if (ev.jaxis.value > kJoystickCommitValue) {
						pad.mask |= SYS_INP_DOWN;
					} else if (ev.jaxis.value < -kJoystickCommitValue) {
						pad.mask |= SYS_INP_UP;
					}
					break;
				}
			}
			break;
		case SDL_JOYBUTTONDOWN:
		case SDL_JOYBUTTONUP:
			if (_joystick) {
				const bool pressed = (ev.jbutton.state == SDL_PRESSED);
				switch (ev.jbutton.button) {
				case 0:
					if (pressed) {
						pad.mask |= SYS_INP_RUN;
					} else {
						pad.mask &= ~SYS_INP_RUN;
					}
					break;
				case 1:
					if (pressed) {
						pad.mask |= SYS_INP_JUMP;
					} else {
						pad.mask &= ~SYS_INP_JUMP;
					}
					break;
				case 2:
					if (pressed) {
						pad.mask |= SYS_INP_SHOOT;
					} else {
						pad.mask &= ~SYS_INP_SHOOT;
					}
					break;
				case 3:
					if (pressed) {
						pad.mask |= SYS_INP_SHOOT | SYS_INP_RUN;
					} else {
						pad.mask &= ~(SYS_INP_SHOOT | SYS_INP_RUN);
					}
					break;
				}
			}
			break;
		case SDL_CONTROLLERDEVICEADDED:
			if (!_controller) {
				_controller = SDL_GameControllerOpen(ev.cdevice.which);
				if (_controller) {
					fprintf(stdout, "Using controller '%s'\n", SDL_GameControllerName(_controller));
				}
			}
			break;
		case SDL_CONTROLLERDEVICEREMOVED:
			if (_controller == SDL_GameControllerFromInstanceID(ev.cdevice.which)) {
				fprintf(stdout, "Removed controller '%s'\n", SDL_GameControllerName(_controller));
				SDL_GameControllerClose(_controller);
				_controller = 0;
			}
			break;
		case SDL_CONTROLLERAXISMOTION:
			if (_controller) {
				switch (ev.caxis.axis) {
				case SDL_CONTROLLER_AXIS_LEFTX:
				case SDL_CONTROLLER_AXIS_RIGHTX:
					if (ev.caxis.value < -kJoystickCommitValue) {
						pad.mask |= SYS_INP_LEFT;
#ifdef __vita__
						axis[0] = true;
					} else if (axis[0]) {
						axis[0] = false;
#else
					} else {
#endif
						pad.mask &= ~SYS_INP_LEFT;
					}
					if (ev.caxis.value > kJoystickCommitValue) {
						pad.mask |= SYS_INP_RIGHT;
#ifdef __vita__
						axis[1] = true;
					} else if (axis[1]) {
						axis[1] = false;
#else
					} else {
#endif
						pad.mask &= ~SYS_INP_RIGHT;
					}
					break;
				case SDL_CONTROLLER_AXIS_LEFTY:
				case SDL_CONTROLLER_AXIS_RIGHTY:
					if (ev.caxis.value < -kJoystickCommitValue) {
						pad.mask |= SYS_INP_UP;
#ifdef __vita__
						axis[2] = true;
					} else if (axis[2]) {
						axis[2] = false;
#else
					} else {
#endif
						pad.mask &= ~SYS_INP_UP;
					}
					if (ev.caxis.value > kJoystickCommitValue) {
						pad.mask |= SYS_INP_DOWN;
#ifdef __vita__
						axis[3] = true;
					} else if (axis[3]) {
						axis[3] = false;
#else
					} else {
#endif
						pad.mask &= ~SYS_INP_DOWN;
					}
					break;
#ifdef __SWITCH__
				case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
					if (ev.caxis.value > 0) {
						pad.mask |= SYS_INP_RUN;
					} else {
						pad.mask &= ~SYS_INP_RUN;
					}
					break;
#endif
				}
			}
			break;
		case SDL_CONTROLLERBUTTONDOWN:
		case SDL_CONTROLLERBUTTONUP:
			if (_controller) {
				const bool pressed = (ev.cbutton.state == SDL_PRESSED);
				switch (ev.cbutton.button) {
				case SDL_CONTROLLER_BUTTON_A:
					if (pressed) {
						pad.mask |= SYS_INP_RUN;
					} else {
						pad.mask &= ~SYS_INP_RUN;
					}
					break;
				case SDL_CONTROLLER_BUTTON_B:
					if (pressed) {
						pad.mask |= SYS_INP_JUMP;
					} else {
						pad.mask &= ~SYS_INP_JUMP;
					}
					break;
				case SDL_CONTROLLER_BUTTON_X:
					if (pressed) {
						pad.mask |= SYS_INP_SHOOT;
					} else {
						pad.mask &= ~SYS_INP_SHOOT;
					}
					break;
				case SDL_CONTROLLER_BUTTON_Y:
					if (pressed) {
						pad.mask |= SYS_INP_SHOOT | SYS_INP_RUN;
					} else {
						pad.mask &= ~(SYS_INP_SHOOT | SYS_INP_RUN);
					}
					break;
				case SDL_CONTROLLER_BUTTON_BACK:
					inp.skip = pressed;
					break;
				case SDL_CONTROLLER_BUTTON_START:
					inp.exit = pressed;
					break;
				case SDL_CONTROLLER_BUTTON_DPAD_UP:
					if (pressed) {
						pad.mask |= SYS_INP_UP;
					} else {
						pad.mask &= ~SYS_INP_UP;
					}
					break;
				case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
					if (pressed) {
						pad.mask |= SYS_INP_DOWN;
					} else {
						pad.mask &= ~SYS_INP_DOWN;
					}
					break;
				case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
					if (pressed) {
						pad.mask |= SYS_INP_LEFT;
					} else {
						pad.mask &= ~SYS_INP_LEFT;
					}
					break;
				case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
					if (pressed) {
						pad.mask |= SYS_INP_RIGHT;
					} else {
						pad.mask &= ~SYS_INP_RIGHT;
					}
					break;
				}
			}
			break;
		case SDL_QUIT:
			inp.quit = true;
			break;
		}
	}
	updateKeys(&inp);
}

void System_SDL2::sleep(int duration) {
	SDL_Delay(duration);
}

uint32_t System_SDL2::getTimeStamp() {
	return SDL_GetTicks();
}

static void mixAudioS16(void *param, uint8_t *buf, int len) {
	memset(buf, 0, len);
	system_sdl2._audioCb.proc(system_sdl2._audioCb.userdata, (int16_t *)buf, len / 2);
}

void System_SDL2::startAudio(AudioCallback callback) {
	SDL_AudioSpec desired;
	memset(&desired, 0, sizeof(desired));
	desired.freq = kAudioHz;
	desired.format = AUDIO_S16SYS;
	desired.channels = 2;
	desired.samples = 4096;
	desired.callback = mixAudioS16;
	desired.userdata = this;
	if (SDL_OpenAudio(&desired, 0) == 0) {
		_audioCb = callback;
		SDL_PauseAudio(0);
	} else {
		error("System_SDL2::startAudio() Unable to open sound device");
	}
}

void System_SDL2::stopAudio() {
	SDL_CloseAudio();
}

void System_SDL2::lockAudio() {
	SDL_LockAudio();
}

void System_SDL2::unlockAudio() {
	SDL_UnlockAudio();
}

AudioCallback System_SDL2::setAudioCallback(AudioCallback callback) {
	SDL_LockAudio();
	AudioCallback cb = _audioCb;
	_audioCb = callback;
	SDL_UnlockAudio();
	return cb;
}

void System_SDL2::addKeyMapping(int key, uint8_t mask) {
	if (_keyMappingsCount < kKeyMappingsSize) {
		for (int i = 0; i < _keyMappingsCount; ++i) {
			if (_keyMappings[i].keyCode == key) {
				_keyMappings[i].mask = mask;
				return;
			}
		}
		if (_keyMappingsCount < kKeyMappingsSize) {
			_keyMappings[_keyMappingsCount].keyCode = key;
			_keyMappings[_keyMappingsCount].mask = mask;
			++_keyMappingsCount;
		}
	}
}

void System_SDL2::setupDefaultKeyMappings() {
	_keyMappingsCount = 0;
	memset(_keyMappings, 0, sizeof(_keyMappings));

	/* original key mappings of the PC version */

	addKeyMapping(SDL_SCANCODE_LEFT,     SYS_INP_LEFT);
	addKeyMapping(SDL_SCANCODE_UP,       SYS_INP_UP);
	addKeyMapping(SDL_SCANCODE_RIGHT,    SYS_INP_RIGHT);
	addKeyMapping(SDL_SCANCODE_DOWN,     SYS_INP_DOWN);
//	addKeyMapping(SDL_SCANCODE_PAGEUP,   SYS_INP_UP | SYS_INP_RIGHT);
//	addKeyMapping(SDL_SCANCODE_HOME,     SYS_INP_UP | SYS_INP_LEFT);
//	addKeyMapping(SDL_SCANCODE_END,      SYS_INP_DOWN | SYS_INP_LEFT);
//	addKeyMapping(SDL_SCANCODE_PAGEDOWN, SYS_INP_DOWN | SYS_INP_RIGHT);

	addKeyMapping(SDL_SCANCODE_RETURN,   SYS_INP_JUMP);
	addKeyMapping(SDL_SCANCODE_LCTRL,    SYS_INP_RUN);
	addKeyMapping(SDL_SCANCODE_F,        SYS_INP_RUN);
	addKeyMapping(SDL_SCANCODE_LALT,     SYS_INP_JUMP);
	addKeyMapping(SDL_SCANCODE_G,        SYS_INP_JUMP);
	addKeyMapping(SDL_SCANCODE_LSHIFT,   SYS_INP_SHOOT);
	addKeyMapping(SDL_SCANCODE_H,        SYS_INP_SHOOT);
	addKeyMapping(SDL_SCANCODE_D,        SYS_INP_SHOOT | SYS_INP_RUN);
	addKeyMapping(SDL_SCANCODE_SPACE,    SYS_INP_SHOOT | SYS_INP_RUN);
	addKeyMapping(SDL_SCANCODE_ESCAPE,   SYS_INP_ESC);
}

void System_SDL2::updateKeys(PlayerInput *inp) {
	inp->prevMask = inp->mask;
	inp->mask = 0;
	const uint8_t *keyState = SDL_GetKeyboardState(NULL);
	for (int i = 0; i < _keyMappingsCount; ++i) {
		const KeyMapping *keyMap = &_keyMappings[i];
		if (keyState[keyMap->keyCode]) {
			inp->mask |= keyMap->mask;
		}
	}
	inp->mask |= pad.mask;
}

void System_SDL2::prepareScaledGfx(const char *caption, bool fullscreen, bool widescreen, bool yuv) {
	const int w = _screenW * _scalerMultiplier;
	const int h = _screenH * _scalerMultiplier;
	if (_scalerMultiplier > 1) {
		if (_scalerMultiplier < _scaler->factorMin) {
			_scalerMultiplier = _scaler->factorMin;
		} else if (_scalerMultiplier > _scaler->factorMax) {
			_scalerMultiplier = _scaler->factorMax;
		}
		_scalerProc = _scaler->scale[_scalerMultiplier - 2];
	}
	if (_scalerProc) {
		_texW = w;
		_texH = h;
		_texScale = _scalerMultiplier;
	} else {
		_texW = _screenW;
		_texH = _screenH;
		_texScale = 1;
	}
	const int windowW = widescreen ? h * 16 / 9 : w;
	const int windowH = h;
	const int flags = SDL_WINDOW_ALLOW_HIGHDPI | (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE);
	_window = SDL_CreateWindow(caption, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, windowW, windowH, flags);
	SDL_Surface *icon = SDL_LoadBMP(kIconBmp);
	if (icon) {
		SDL_SetWindowIcon(_window, icon);
		SDL_FreeSurface(icon);
	}
	_renderer = SDL_CreateRenderer(_window, -1, SDL_RENDERER_ACCELERATED | (yuv ? SDL_RENDERER_TARGETTEXTURE : 0));
	SDL_RenderSetLogicalSize(_renderer, windowW, windowH);
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, (_scaler == &scaler_nearest) ? "0" : "1");

	const int pixelFormat = yuv ? SDL_PIXELFORMAT_RGBA8888 : SDL_PIXELFORMAT_RGB888;
	_texture = SDL_CreateTexture(_renderer, pixelFormat, SDL_TEXTUREACCESS_STREAMING, _texW, _texH);
	if (widescreen) {
		if (yuv) {
			_widescreenTexture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_TARGET, 16, 16);
		} else {
			_widescreenTexture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, _screenW, _screenH);
		}
		SDL_SetTextureScaleMode(_widescreenTexture, SDL_ScaleModeLinear);
	} else {
		_widescreenTexture = 0;
	}
	if (yuv) {
		_backgroundTexture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_YV12, SDL_TEXTUREACCESS_STREAMING, _screenW, _screenH);
		// the game texture is drawn on top
		SDL_SetTextureBlendMode(_texture, SDL_BLENDMODE_BLEND);
	} else {
		_backgroundTexture = 0;
	}
	_fmt = SDL_AllocFormat(pixelFormat);
}
