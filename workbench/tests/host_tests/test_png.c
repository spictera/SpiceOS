/* Host-side test of the Workbench PNG decoder + SVG rasterizer.
 * Compiled for the host x86-64 (CHERI intrinsics shimmed away).
 *
 *   gcc -std=c11 -I ../../src host_tests/test_png.c -o /tmp/test_png
 *   /tmp/test_png ../../../icons
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#define __builtin_cheri_address_get(x) ((uintptr_t)(x))
#define __builtin_cheri_address_set(x, a) ((void *)(uintptr_t)(a))
#define __builtin_cheri_bounds_set(x, l) (x)
#define __builtin_cheri_tag_get(x) 1
/* Host build: GCC has no __capability keyword. Fake it as a macro so the
 * include can parse; pointer qualification is then a no-op. */
#define __capability

#include "../../src/wb_png.c"

static int failures;
#define CHECK(cond)                                                    \
	do {                                                               \
		if (!(cond)) {                                                 \
			printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);      \
			failures++;                                                \
		}                                                              \
	} while (0)

static uint8_t *ReadFile(const char *path, uint32_t *length)
{
	FILE *file = fopen(path, "rb");
	if (!file) {
		return 0;
	}
	fseek(file, 0, SEEK_END);
	long size = ftell(file);
	fseek(file, 0, SEEK_SET);
	uint8_t *data = malloc((size_t)size);
	if (fread(data, 1, (size_t)size, file) != (size_t)size) {
		fclose(file);
		free(data);
		return 0;
	}
	fclose(file);
	*length = (uint32_t)size;
	return data;
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : ".";
	char path[512];
	uint32_t length = 0;

	/* PNG decode */
	snprintf(path, sizeof(path), "%s/def_disk.png", dir);
	uint8_t *png = ReadFile(path, &length);
	CHECK(png != 0);
	if (png) {
		WBImage_t *image = WB_DecodePNG(png, length);
		CHECK(image != 0);
		if (image) {
			printf("png %s -> %ux%u\n", path, image->width,
				image->height);
			CHECK(image->width == 32 && image->height == 32);
			uint32_t corner = image->pixels[0];
			uint32_t center = image->pixels[16 * image->width + 16];
			printf("corner alpha=%u center=0x%08x\n", corner >> 24,
				center);
			CHECK((corner >> 24) == 0 || (center >> 24) == 255);
			WB_FreeImage(image);
		}
		free(png);
	}

	/* SVG rasterize (source dir has def_disk.svg at the repo icons/svg) */
	snprintf(path, sizeof(path), "%s/../svg/def_disk.svg", dir);
	uint8_t *svg = ReadFile(path, &length);
	CHECK(svg != 0);
	if (svg) {
		for (uint32_t size = 24; size <= 48; size += 24) {
			WBImage_t *image = WB_RasterizeSVG(svg, length, size);
			CHECK(image != 0);
			if (image) {
				CHECK(image->width == size && image->height == size);
				int painted = 0;
				for (uint32_t i = 0; i < size * size; i++) {
					if (image->pixels[i]) {
						painted++;
					}
				}
				printf("svg %s -> %ux%u painted=%d\n", path,
					image->width, image->height, painted);
				CHECK(painted > 0);
				WB_FreeImage(image);
			}
		}
		free(svg);
	}

	/* cache round-trip */
	WBImage_t *cached = WB_ImageAlloc(8, 8);
	CHECK(cached != 0);
	uint32_t key = WB_ImageKey("test", 8);
	WB_InsertImage(key, cached);
	CHECK(WB_FindImage(key) == cached);
	CHECK(WB_FindImage(key ^ 1u) == 0);

	printf(failures ? "TESTS FAILED\n" : "ALL TESTS PASSED\n");
	return failures != 0;
}
