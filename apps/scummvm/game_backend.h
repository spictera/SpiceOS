#ifndef SPICEOS_SCUMMVM_GAME_BACKEND_H
#define SPICEOS_SCUMMVM_GAME_BACKEND_H
#include "backends/graphics/null/null-graphics.h"
#include "common/events.h"
#include "graphics/surface.h"

extern "C" uint32_t *lure_frame_begin(void);
extern "C" void lure_frame_ready(void);
extern "C" int lure_should_stop(void);
extern "C" uint32_t lure_next_key(void);
extern "C" int lure_pointer(int32_t *,int32_t *,int32_t *);

class LureGraphics final : public NullGraphicsManager {
	Graphics::Surface _screen;
	Graphics::Surface _overlay;
	uint32_t _palette[256] = {};
	uint32_t _cursorPalette[256] = {};
	byte _cursorPixels[64 * 64] = {};
	uint _cursorWidth = 0, _cursorHeight = 0;
	int _hotX = 0, _hotY = 0;
	uint32_t _keyColor = 0;
	int _x = 0, _y = 0, _down = 0;
	uint32_t _keyUp = 0;
	bool _cursor = true, _inside = false, _useCursorPalette = false;
public:
	bool hasFeature(OSystem::Feature f) const override { return f == OSystem::kFeatureCursorPalette; }
	void setFeatureState(OSystem::Feature f,bool enabled) override {
		if (f == OSystem::kFeatureCursorPalette) _useCursorPalette = enabled;
	}
	bool getFeatureState(OSystem::Feature f) const override {
		return f == OSystem::kFeatureCursorPalette && _useCursorPalette;
	}
	~LureGraphics() override { _overlay.free(); _screen.free(); }
	void initSize(uint w,uint h,const Graphics::PixelFormat *format) override {
		_screen.free();
		NullGraphicsManager::initSize(w,h,format);
		_screen.create(w,h,getScreenFormat());
		_overlay.free();
		_overlay.create(w,h,getOverlayFormat());
	}
	void setPalette(const byte *colors,uint start,uint num) override {
		for (uint i = 0; i < num && start + i < 256; ++i)
			_palette[start + i] = 0xff000000u | colors[i*3] << 16 | colors[i*3+1] << 8 | colors[i*3+2];
	}
	void grabPalette(byte *colors,uint start,uint num) const override {
		for (uint i = 0; i < num && start + i < 256; ++i) {
			uint32_t pixel = _palette[start + i];
			colors[i*3] = pixel >> 16;
			colors[i*3+1] = pixel >> 8;
			colors[i*3+2] = pixel;
		}
	}
	void copyRectToScreen(const void *buffer,int pitch,int x,int y,int w,int h) override {
		_screen.copyRectToSurface(buffer,pitch,x,y,w,h);
	}
	Graphics::Surface *lockScreen() override { return &_screen; }
	void clearOverlay() override { _overlay.fillRect(Common::Rect(_overlay.w,_overlay.h),0); }
	void grabOverlay(Graphics::Surface &surface) const override {
		surface.copyRectToSurface(_overlay,0,0,Common::Rect(_overlay.w,_overlay.h));
	}
	void copyRectToOverlay(const void *buffer,int pitch,int x,int y,int w,int h) override {
		_overlay.copyRectToSurface(buffer,pitch,x,y,w,h);
	}
	void fillScreen(uint32 color) override { fillScreen(Common::Rect(_screen.w,_screen.h),color); }
	void fillScreen(const Common::Rect &rect,uint32 color) override { _screen.fillRect(rect,color); }
	bool showMouse(bool visible) override {
		bool previous = _cursor;
		_cursor = visible;
		return previous;
	}
	void setMouseCursor(const void *pixels,uint w,uint h,int hotX,int hotY,uint32 key,
	                    bool, const Graphics::PixelFormat *format,const byte *mask) override {
		(void)mask;
		_cursorWidth = _cursorHeight = 0;
		if (!pixels || w > 64 || h > 64 || (format && format->bytesPerPixel != 1)) return;
		memcpy(_cursorPixels,pixels,w*h);
		_cursorWidth = w;
		_cursorHeight = h;
		_hotX = hotX;
		_hotY = hotY;
		_keyColor = key;
	}
	void setCursorPalette(const byte *colors,uint start,uint count) override {
		for (uint i = 0; i < count && start+i < 256; ++i)
			_cursorPalette[start+i] = 0xff000000u | colors[i*3] << 16 | colors[i*3+1] << 8 | colors[i*3+2];
	}
	void updateScreen() override {
		if (_screen.w != 320 || _screen.h != 200 || _screen.format.bytesPerPixel != 1) return;
		uint32_t *target = lure_frame_begin();
		if (!target) return;
		for (int y = 0; y < 200; ++y) {
			if (isOverlayVisible()) {
				const uint16 *row = static_cast<const uint16 *>(_overlay.getBasePtr(0,y));
				for (int x = 0; x < 320; ++x) {
					byte r,g,b;
					_overlay.format.colorToRGB(row[x],r,g,b);
					target[y*320+x] = 0xff000000u | r << 16 | g << 8 | b;
				}
			} else {
				const byte *row = static_cast<const byte *>(_screen.getBasePtr(0,y));
				for (int x = 0; x < 320; ++x) target[y*320+x] = _palette[row[x]];
			}
		}
		if (_cursor && _inside)
			for (uint y = 0; y < _cursorHeight; ++y)
				for (uint x = 0; x < _cursorWidth; ++x) {
					int px = _x - _hotX + (int)x, py = _y - _hotY + (int)y;
					byte index = _cursorPixels[y*_cursorWidth+x];
					if (index != _keyColor && (unsigned)px < 320 && (unsigned)py < 200)
						target[py*320+px] = _useCursorPalette ? _cursorPalette[index] : _palette[index];
				}
		lure_frame_ready();
	}
	bool poll(Common::Event &event) {
		if (lure_should_stop()) {
			event.type = Common::EVENT_QUIT;
			return true;
		}
		uint32_t key = _keyUp ? _keyUp : lure_next_key();
		if (key) {
			event.type = _keyUp ? Common::EVENT_KEYUP : Common::EVENT_KEYDOWN;
			_keyUp = _keyUp ? 0 : key;
			switch (key) {
				case 17: event.kbd.keycode = Common::KEYCODE_UP; break;
				case 18: event.kbd.keycode = Common::KEYCODE_DOWN; break;
				case 19: event.kbd.keycode = Common::KEYCODE_RIGHT; break;
				case 20: event.kbd.keycode = Common::KEYCODE_LEFT; break;
				default: event.kbd.keycode = static_cast<Common::KeyCode>(key); event.kbd.ascii = key; break;
			}
			return true;
		}
		int32_t x,y,down;
		bool inside = lure_pointer(&x,&y,&down);
		bool redraw = inside != _inside;
		_inside = inside;
		int changed = down ^ _down;
		if (changed & 1) {
			event.type = down & 1 ? Common::EVENT_LBUTTONDOWN : Common::EVENT_LBUTTONUP;
			_down ^= 1;
		} else if (changed & 2) {
			event.type = down & 2 ? Common::EVENT_RBUTTONDOWN : Common::EVENT_RBUTTONUP;
			_down ^= 2;
		} else if (x != _x || y != _y) event.type = Common::EVENT_MOUSEMOVE;
		else {
			if (redraw) updateScreen();
			return false;
		}
		event.mouse.x = _x = x;
		event.mouse.y = _y = y;
		updateScreen();
		return true;
	}
};
#endif
