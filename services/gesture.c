#include "gesture.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

static int Abs(int n) { return n < 0 ? -n : n; }

static GestureAction RecognizeCircle(const GestureService *s)
{
	unsigned last = s->count - 1;
	/* Try recent suffixes so moving into position cannot spoil a closed loop. */
	for (unsigned first = 0; first + 4 <= last; ++first)
	{
		int x0 = s->path[first].x, y0 = s->path[first].y;
		int min_x = x0, max_x = x0, min_y = y0, max_y = y0, area = 0;
		for (unsigned i = first + 1; i <= last; ++i)
		{
			int x = s->path[i].x, y = s->path[i].y;
			if (x < min_x) min_x = x;
			if (x > max_x) max_x = x;
			if (y < min_y) min_y = y;
			if (y > max_y) max_y = y;
			area += (s->path[i-1].x - x0) * (y - y0) -
				(x - x0) * (s->path[i-1].y - y0);
		}
		int w = max_x - min_x, h = max_y - min_y;
		if (w < 8 || h < 8 || w > 3*h || h > 3*w) continue;
		int dx = s->path[last].x - x0, dy = s->path[last].y - y0;
		if (Abs(dx)*2 > w || Abs(dy)*2 > h || Abs(area)*5 < 4*w*h) continue;
		return area > 0 ? GESTURE_LOUDER : GESTURE_QUIETER;
	}
	return GESTURE_NONE;
}

static GestureAction RecognizeMotion(const GestureService *s)
{
	if (s->count < 3) return GESTURE_NONE;
	GestureAction circle = RecognizeCircle(s);
	if (circle != GESTURE_NONE) return circle;

	unsigned last = s->count - 1;
	int dx = s->path[last].x - s->path[0].x;
	int dy = s->path[last].y - s->path[0].y;
	int travel_x = 0, travel_y = 0;
	for (unsigned i = 1; i <= last; ++i)
	{
		travel_x += Abs(s->path[i].x - s->path[i-1].x);
		travel_y += Abs(s->path[i].y - s->path[i-1].y);
	}
	if (Abs(dx) >= 12 && Abs(dx)*3 >= 2*travel_x && 2*Abs(dx) >= 3*travel_y)
		return dx > 0 ? GESTURE_NEXT : GESTURE_PREVIOUS;
	if (Abs(dy) >= 11 && Abs(dy)*3 >= 2*travel_y && 2*Abs(dy) >= 3*travel_x)
		return dy > 0 ? GESTURE_UNCAST : GESTURE_CAST;
	return GESTURE_NONE;
}

int GestureStart(GestureService *s)
{
	if (s->open) GestureStop(s);

	memset(s,0,sizeof(*s));
	if (OpenDevice(CAMERA_DEVICE_NAME,0,&s->camera,0)) return 0;
	s->open = 1;
	s->camera.command = IO_CMD_READ;
	s->camera.data = s->frame;
	s->camera.length = sizeof(s->frame);
	return 1;
}

int GestureMirror(GestureService *s, int enabled)
{
	if (!s->open) return 0;

	s->camera.command = CAMERA_CMD_MIRROR;
	s->camera.length = enabled != 0;
	int ok = DoIO(&s->camera) == 0;
	s->camera.command = IO_CMD_READ;
	s->camera.length = sizeof(s->frame);
	return ok;
}

void GestureStop(GestureService *s)
{
	if (s->open) CloseDevice(&s->camera);
	s->open = 0;
}

typedef struct {
	int x0, x1, y0, y1, x, y;
	unsigned pixels;
	uint8_t label;
} HandRegion;

static void AddPixel(GestureService *s, unsigned index, uint8_t label, unsigned *tail)
{
	if (s->mask[index] != 1) return;
	s->mask[index] = label;
	s->component[(*tail)++] = index;
}

static HandRegion FindHand(GestureService *s)
{
	int shift = 0;
	for (unsigned x = 0; x < CAMERA_WIDTH; ++x)
	{
		unsigned bottom = (CAMERA_HEIGHT - 1) * CAMERA_WIDTH + x;
		shift += s->frame[x] - s->background[x];
		shift += s->frame[bottom] - s->background[bottom];
	}
	shift /= 2 * CAMERA_WIDTH;
	for (unsigned i = 0; i < CAMERA_FRAME_BYTES; ++i)
		s->mask[i] = Abs(s->frame[i] - s->background[i] - shift) >= 27;

	HandRegion best = {0};
	uint8_t label = 2;
	for (unsigned i = 0; i < CAMERA_FRAME_BYTES && label < 255; ++i)
	{
		if (s->mask[i] != 1) continue;
		HandRegion region = {.x0 = CAMERA_WIDTH, .y0 = CAMERA_HEIGHT, .label = label};
		AddPixel(s,i,label,&region.pixels);
		for (unsigned head = 0; head < region.pixels; ++head)
		{
			unsigned index = s->component[head];
			int x = index % CAMERA_WIDTH, y = index / CAMERA_WIDTH;
			if (x < region.x0) region.x0 = x;
			if (x > region.x1) region.x1 = x;
			if (y < region.y0) region.y0 = y;
			if (y > region.y1) region.y1 = y;
			region.x += x;
			region.y += y;
			if (x > 0) AddPixel(s,index - 1,label,&region.pixels);
			if (x + 1 < CAMERA_WIDTH) AddPixel(s,index + 1,label,&region.pixels);
			if (y > 0) AddPixel(s,index - CAMERA_WIDTH,label,&region.pixels);
			if (y + 1 < CAMERA_HEIGHT) AddPixel(s,index + CAMERA_WIDTH,label,&region.pixels);
		}
		if (region.pixels >= 20 && region.pixels <= CAMERA_FRAME_BYTES / 3)
		{
			if (region.pixels > best.pixels) best = region;
			++label;
		}
		else
		{
			/* Reuse the label when rejecting isolated noise or a scene-wide change. */
			for (unsigned j = 0; j < region.pixels; ++j) s->mask[s->component[j]] = 0;
		}
	}
	return best;
}

static GestureAction RecognizePose(const GestureService *s, HandRegion hand)
{
	int width = hand.x1 - hand.x0 + 1, height = hand.y1 - hand.y0 + 1;
	if (hand.pixels < 60 || width < 7 || height < 8) return GESTURE_NONE;
	unsigned fingers = 0, palm = 0;
	for (int y = hand.y0; y <= hand.y1; ++y)
	{
		unsigned runs = 0, run = 0, longest = 0;
		for (int x = hand.x0; x <= hand.x1 + 1; ++x)
		{
			if (x <= hand.x1 && s->mask[y * CAMERA_WIDTH + x] == hand.label) ++run;
			else
			{
				if (run >= 2) ++runs;
				if (run > longest) longest = run;
				run = 0;
			}
		}
		if (y < hand.y0 + height * 2 / 3 && runs >= 3) ++fingers;
		if (y >= hand.y0 + height / 2 && longest * 2 >= (unsigned)width) ++palm;
	}
	if (height >= 11 && fingers >= 2 && palm >= 2) return GESTURE_PLAY_PAUSE;
	if (!fingers && width * 2 >= height && width <= height * 2 &&
		hand.pixels * 100 >= (unsigned)(width * height * 74)) return GESTURE_MUTE;
	return GESTURE_NONE;
}

GestureAction GesturePoll(GestureService *s)
{
	if (!s->open) return GESTURE_NONE;
	s->camera.command = CAMERA_CMD_GESTURE;
	int status = DoIO(&s->camera);
	unsigned host = !status && s->camera.length;
	unsigned event = host ? s->camera.actual : 0;
	s->camera.command = IO_CMD_READ;
	s->camera.length = sizeof(s->frame);
	if (host != s->host_recognition)
	{
		s->host_recognition = host;
		s->hand_status = CAMERA_HAND_UNKNOWN;
		s->calibrated = s->background_frames = s->count = s->stable = 0;
		s->latched = s->absent = s->pose_frames = 0;
		s->pose = GESTURE_NONE;
	}
	if (host)
	{
		s->camera.command = CAMERA_CMD_GESTURE_STATUS;
		if (!DoIO(&s->camera)) s->hand_status = s->camera.actual;
		s->camera.command = IO_CMD_READ;
		static const GestureAction actions[] = {
			[CAMERA_GESTURE_UP] = GESTURE_CAST,
			[CAMERA_GESTURE_DOWN] = GESTURE_UNCAST,
			[CAMERA_GESTURE_LEFT] = GESTURE_PREVIOUS,
			[CAMERA_GESTURE_RIGHT] = GESTURE_NEXT,
			[CAMERA_GESTURE_CLOCKWISE] = GESTURE_LOUDER,
			[CAMERA_GESTURE_ANTICLOCKWISE] = GESTURE_QUIETER,
			[CAMERA_GESTURE_FIST] = GESTURE_MUTE,
			[CAMERA_GESTURE_PALM] = GESTURE_PLAY_PAUSE
		};
		if (!s->calibrated && !DoIO(&s->camera) && s->camera.actual == CAMERA_FRAME_BYTES)
			s->calibrated = 1;
		return s->calibrated && event < sizeof(actions)/sizeof(actions[0]) ?
			actions[event] : GESTURE_NONE;
	}
	if (DoIO(&s->camera) || s->camera.actual != CAMERA_FRAME_BYTES)
		return GESTURE_NONE;
	if (!s->calibrated)
	{
		unsigned n = ++s->background_frames;
		for (unsigned i = 0; i < CAMERA_FRAME_BYTES; ++i)
			s->background[i] = (s->background[i] * (n - 1) + s->frame[i] + n / 2) / n;
		s->calibrated = n >= 5;
		return GESTURE_NONE;
	}

	HandRegion hand = FindHand(s);
	if (!hand.pixels)
	{
		if (++s->absent != 3) return GESTURE_NONE;
		GestureAction action = s->count && !s->latched ? RecognizeMotion(s) : GESTURE_NONE;
		s->count = s->stable = s->latched = s->pose_frames = 0;
		s->pose = GESTURE_NONE;
		return action;
	}
	s->absent = 0;
	if (s->latched) return GESTURE_NONE;

	int x = hand.x / (int)hand.pixels, y = hand.y / (int)hand.pixels;
	if (s->count)
	{
		unsigned last = s->count - 1;
		int dx = Abs(x - s->path[last].x), dy = Abs(y - s->path[last].y);
		if (dx > 25 || dy > 22) s->count = 0;
		s->stable = dx <= 1 && dy <= 1 ? s->stable + 1 : 0;
	}
	if (!s->stable || !s->count)
	{
		if (s->count == sizeof(s->path) / sizeof(s->path[0]))
		{
			memmove(s->path,s->path + 1,sizeof(s->path) - sizeof(s->path[0]));
			--s->count;
		}
		s->path[s->count].x = x;
		s->path[s->count++].y = y;
	}
	GestureAction action = s->count >= 3 ? RecognizeMotion(s) : GESTURE_NONE;
	if (s->stable < 2 && action != GESTURE_LOUDER && action != GESTURE_QUIETER)
		action = GESTURE_NONE;

	GestureAction pose = s->stable >= 2 ? RecognizePose(s,hand) : GESTURE_NONE;
	s->pose_frames = pose == s->pose ? s->pose_frames + 1 : 1;
	s->pose = pose;
	if (action == GESTURE_NONE && pose != GESTURE_NONE && s->pose_frames >= 7)
		action = pose;
	if (action != GESTURE_NONE) s->latched = 1;
	return action;
}
